#include "hz26_protocol.h"
#include "hz_audio.hpp"
#include "hz_config.hpp"
#include "hz_decoder.hpp"
#include "hz_png.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

#define HZ_CHECK(cond)                                                              \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

namespace {

void writeU16(std::vector<uint8_t> &buf, size_t off, uint16_t v) {
    buf[off] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>(v >> 8);
}

void writeU32(std::vector<uint8_t> &buf, size_t off, uint32_t v) {
    buf[off] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    buf[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    buf[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

std::vector<uint8_t> buildTestTilePacket(
    uint16_t frameId,
    uint16_t tileIdx,
    int encodeMode,
    const uint16_t tile256[256],
    bool withTelemV2
) {
    uint8_t encBuf[512];
    uint8_t outCodec = 0;
    const uint16_t encLen = hz26_encode_tile(tile256, encBuf, encodeMode, &outCodec);
    HZ_CHECK(encLen > 0 && encLen <= 512);

    const size_t payloadBytes = 4u + encLen;
    const size_t telemBytes = withTelemV2 ? 32u : 0u;
    std::vector<uint8_t> pkt(16u + payloadBytes + telemBytes, 0);

    writeU16(pkt, 0, HZ26_UDP_MAGIC);
    writeU16(pkt, 2, frameId);
    pkt[4] = HZ26_GSP_RGB565; // Top screen
    pkt[5] = 0;
    pkt[6] = HZ26_FLAG_END_OF_FRAME | (withTelemV2 ? (HZ26_FLAG_HAS_TELEMETRY | HZ26_FLAG_TELEM_V2) : 0);
    pkt[7] = 1; // tile_count
    writeU16(pkt, 8, static_cast<uint16_t>(payloadBytes));
    writeU16(pkt, 10, 1);
    writeU16(pkt, 12, frameId);
    writeU16(pkt, 14, 0);

    writeU16(pkt, 16, tileIdx);
    writeU16(pkt, 18, static_cast<uint16_t>((static_cast<uint16_t>(outCodec) << 13) | (encLen & 0x1FFFu)));
    std::memcpy(pkt.data() + 20, encBuf, encLen);

    if (withTelemV2) {
        const size_t tOff = 16u + payloadBytes;
        writeU32(pkt, tOff + 0, 1200);
        writeU32(pkt, tOff + 4, 800);
        writeU32(pkt, tOff + 8, 2500);
        writeU32(pkt, tOff + 12, 900);
        writeU16(pkt, tOff + 16, 4);
        writeU16(pkt, tOff + 18, 0);
        writeU32(pkt, tOff + 20, 16000);
        writeU32(pkt, tOff + 24, 1500);
        writeU16(pkt, tOff + 28, 3);
        pkt[tOff + 30] = 0x05u; // core0=1, govTier=2
        pkt[tOff + 31] = 0x24u; // sampler=2, chunk=4
    }

    const uint16_t crc = hz26_crc16(pkt.data(), pkt.size());
    writeU16(pkt, 14, crc);
    return pkt;
}

void testDecoderAllCodecsAndRotation() {
    hzpc::HzDecoder dec;
    uint16_t tile[256];
    for (int c = 0; c < 16; ++c) {
        for (int y = 0; y < 16; ++y) {
            const uint16_t r = static_cast<uint16_t>((c * 2) & 0x1Fu);
            const uint16_t g = static_cast<uint16_t>((y * 4) & 0x3Fu);
            const uint16_t b = 15u;
            tile[c * 16 + y] = static_cast<uint16_t>((r << 11) | (g << 5) | b);
        }
    }

    // Tile 14 = strip 0, ty 14 (top-left landscape corner); Tile 360 = strip 24, ty 0 (bottom-right landscape corner)
    const int modes[] = {0, 3, 4, 5}; // QOI565, BC1, BTC3, BTC8
    for (int m : modes) {
        auto pkt = buildTestTilePacket(1, 14, m, tile, m == 0);
        hzpc::HzDecodedPacketInfo info{};
        HZ_CHECK(dec.applyUdpPacket(pkt.data(), pkt.size(), info));
        HZ_CHECK(info.tilesApplied == 1);
        if (m == 0) {
            HZ_CHECK(info.hasTelemetry);
            HZ_CHECK(info.telemetry.hasExt);
            HZ_CHECK(info.telemetry.dmaUs == 1200);
            HZ_CHECK(info.telemetry.loopUs == 16000);
            HZ_CHECK(info.telemetry.core0Active);
            HZ_CHECK(info.telemetry.govTier == 2);
            HZ_CHECK(info.telemetry.samplerAck == 2);
            HZ_CHECK(info.telemetry.chunkKB == 4);
        }
    }

    // Verify lossless QOI565 pixel rotation mapping on top-left corner
    auto qoiPkt = buildTestTilePacket(2, 14, 0, tile, false);
    hzpc::HzDecodedPacketInfo info{};
    HZ_CHECK(dec.applyUdpPacket(qoiPkt.data(), qoiPkt.size(), info));

    uint64_t serial = 0;
    std::vector<uint32_t> top;
    HZ_CHECK(dec.copyTopIfUpdated(serial, top));
    HZ_CHECK(serial > 0);
    // In tile 14 (strip=0, ty=14), raw (c=0, y=15) -> landscape (lx=0, ly=239-(14*16+15)=0)
    HZ_CHECK(top[0] == hzpc::HzDecoder::rgb565ToRgba(tile[0 * 16 + 15]));
    // Raw (c=15, y=0) -> landscape (lx=15, ly=239-(14*16+0)=15)
    HZ_CHECK(top[15 * hzpc::HzDecoder::kTopW + 15] == hzpc::HzDecoder::rgb565ToRgba(tile[15 * 16 + 0]));

    // Verify CRC corruption rejection
    qoiPkt.back() ^= 0xFFu;
    HZ_CHECK(!dec.applyUdpPacket(qoiPkt.data(), qoiPkt.size(), info));
    std::printf("[PASS] testDecoderAllCodecsAndRotation\n");
}

void testAudioResamplerAndUnderrun() {
    hzpc::HzAudioEngine eng;
    constexpr uint16_t kFrames = 1280;

    for (uint16_t seq = 1; seq <= 8; ++seq) {
        std::vector<uint8_t> pkt(sizeof(Hz26AudioHeader) + kFrames, 0);
        Hz26ImaState stL{0, 0};
        Hz26ImaState stR{0, 0};

        writeU16(pkt, 0, HZ26_AUDIO_MAGIC);
        writeU16(pkt, 2, seq);
        writeU16(pkt, 4, 32728);
        pkt[6] = 2;
        pkt[7] = HZ26_AUDIO_FLAG_IMA;
        writeU16(pkt, 8, 0);
        writeU16(pkt, 10, 0);
        pkt[12] = 0;
        pkt[13] = 0;
        writeU16(pkt, 14, kFrames);
        writeU16(pkt, 16, 0x0A80);
        writeU16(pkt, 18, 0);

        for (uint16_t i = 0; i < kFrames; ++i) {
            const float phase = (static_cast<float>(seq * kFrames + i) * 440.0f * 6.2831853f) / 32728.0f;
            const int16_t sL = static_cast<int16_t>(std::sin(phase) * 12000.0f);
            const int16_t sR = static_cast<int16_t>(std::cos(phase) * 12000.0f);
            const uint8_t nL = hz26_ima_encode_sample(sL, &stL);
            const uint8_t nR = hz26_ima_encode_sample(sR, &stR);
            pkt[sizeof(Hz26AudioHeader) + i] = static_cast<uint8_t>((nL & 0x0Fu) | ((nR & 0x0Fu) << 4));
        }

        HZ_CHECK(eng.ingestAudioPacket(pkt.data(), pkt.size()));
    }

    const auto st = eng.snapshotStats();
    HZ_CHECK(st.packetsReceived == 8);
    HZ_CHECK(st.dspOffset == 0x0A80);
    HZ_CHECK(st.bufferMs > 50.0);
    HZ_CHECK(st.rmsLevel > 0.05f);

    std::vector<float> out(512 * 2, 0.0f);
    eng.pullSamples(out.data(), 512, 1.0f, false);
    float energy = 0.0f;
    for (float v : out) energy += std::abs(v);
    HZ_CHECK(energy > 1.0f);

    // Muted pull outputs exact zero
    eng.pullSamples(out.data(), 512, 1.0f, true);
    for (float v : out) HZ_CHECK(v == 0.0f);
    std::printf("[PASS] testAudioResamplerAndUnderrun\n");
}

void testPngAndConfigPersistence() {
    const fs::path tmpDir = fs::temp_directory_path() / "hzpc_test_tmp";
    fs::create_directories(tmpDir);

    const fs::path pngPath = tmpDir / "test_frame.png";
    std::vector<uint32_t> img(64 * 32, 0xFF336699u);
    HZ_CHECK(hzpc::writeRgbaPng(pngPath.string(), img.data(), 64, 32));
    {
        std::ifstream f(pngPath, std::ios::binary);
        uint8_t hdr[16]{};
        f.read(reinterpret_cast<char *>(hdr), 16);
        HZ_CHECK(f.gcount() == 16);
        HZ_CHECK(hdr[0] == 137 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G');
        HZ_CHECK(hdr[12] == 'I' && hdr[13] == 'H' && hdr[14] == 'D' && hdr[15] == 'R');
    }

    const fs::path iniPath = tmpDir / "settings.ini";
    hzpc::HzAppSettings s;
    s.hostIP = "192.168.50.42";
    s.qualityMode = 2;
    s.backdrop = 1;
    s.audioMuted = true;
    s.audioVolume = 0.75f;
    HZ_CHECK(hzpc::saveSettings(iniPath.string(), s));

    hzpc::HzAppSettings loaded;
    HZ_CHECK(hzpc::loadSettings(iniPath.string(), loaded));
    HZ_CHECK(loaded.hostIP == "192.168.50.42");
    HZ_CHECK(loaded.qualityMode == 2);
    HZ_CHECK(loaded.backdrop == 1);
    HZ_CHECK(loaded.audioMuted == true);
    HZ_CHECK(std::abs(loaded.audioVolume - 0.75f) < 0.001f);

    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    std::printf("[PASS] testPngAndConfigPersistence\n");
}

} // namespace

int main() {
    testDecoderAllCodecsAndRotation();
    testAudioResamplerAndUnderrun();
    testPngAndConfigPersistence();
    std::printf("All HorizonPC core tests passed!\n");
    return 0;
}
