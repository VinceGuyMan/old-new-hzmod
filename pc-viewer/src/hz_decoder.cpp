#include "hz_decoder.hpp"

#include <algorithm>
#include <cstring>

namespace hzpc {

namespace {

inline uint16_t readU16LE(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readU32LE(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

HzDecoder::HzDecoder()
    : stagingTop_(kTopW * kHeight, 0xFF000000u),
      stagingBot_(kBotW * kHeight, 0xFF000000u),
      readyTop_(kTopW * kHeight, 0xFF000000u),
      readyBot_(kBotW * kHeight, 0xFF000000u) {
    for (uint32_t i = 0; i < 65536u; ++i) {
        lut565_[i] = rgb565ToRgba(static_cast<uint16_t>(i));
    }
}

void HzDecoder::reset() {
    std::lock_guard<std::mutex> lock(frameMutex_);
    std::fill(stagingTop_.begin(), stagingTop_.end(), 0xFF000000u);
    std::fill(stagingBot_.begin(), stagingBot_.end(), 0xFF000000u);
    std::fill(readyTop_.begin(), readyTop_.end(), 0xFF000000u);
    std::fill(readyBot_.begin(), readyBot_.end(), 0xFF000000u);
    topSerial_ = 0;
    botSerial_ = 0;
}

const char *HzDecoder::codecTag(uint8_t codec) {
    switch (codec) {
    case HZ26_TILE_RAW565:     return "RAW";
    case HZ26_TILE_QOI565:     return "QOI";
    case HZ26_TILE_SUB2X1_QOI: return "2x1";
    case HZ26_TILE_SUB2X2_QOI: return "2x2";
    case HZ26_TILE_BC1_4X4:    return "BC1";
    case HZ26_TILE_BTC3_4X4:   return "BTC3";
    case HZ26_TILE_BTC8_16X16: return "BTC8";
    case HZ26_TILE_HALF_BLOCK: return "H-BC";
    default:                   return "?";
    }
}

bool HzDecoder::applyUdpPacket(const uint8_t *data, size_t len, HzDecodedPacketInfo &outInfo) {
    if (!data || len < sizeof(Hz26UdpHeader)) {
        return false;
    }

    const uint16_t magic = readU16LE(data + 0);
    if (magic != HZ26_UDP_MAGIC) {
        return false;
    }

    const uint16_t frameId = readU16LE(data + 2);
    const uint8_t screenAndFmt = data[4];
    const bool isBottom = (screenAndFmt & 0x80u) != 0;
    const uint8_t gspFmt = screenAndFmt & 0x07u;
    const uint8_t pktIdx = data[5];
    const uint8_t flags = data[6];
    const uint8_t tileCount = data[7];
    const uint16_t payloadBytes = readU16LE(data + 8);
    const uint16_t dirtyTotal = readU16LE(data + 10);
    const uint16_t seqGlobal = readU16LE(data + 12);
    const uint16_t expectedCrc = readU16LE(data + 14);

    const bool hasTelem = (flags & HZ26_FLAG_HAS_TELEMETRY) != 0;
    const bool hasTelemV2 = hasTelem && ((flags & HZ26_FLAG_TELEM_V2) != 0);
    const size_t telemBytes = hasTelem ? (hasTelemV2 ? 32u : 16u) : 0u;
    const size_t expectedLen = 16u + static_cast<size_t>(payloadBytes) + telemBytes;
    if (len < expectedLen) {
        return false;
    }

    // CRC16-CCITT computed over the exact expectedLen bytes with header bytes 14..15 zeroed.
    uint8_t zeroedHdr[16];
    std::memcpy(zeroedHdr, data, 14);
    zeroedHdr[14] = 0;
    zeroedHdr[15] = 0;

    // Incremental update matching hz26_crc16 (init 0xFFFF)
    uint16_t crc = hz26_crc16(zeroedHdr, 16);
    if (expectedLen > 16) {
        // Feed remainder starting from running CRC using a tiny local table-less update?
        // Instead copy into a thread_local scratch buffer so we call canonical hz26_crc16 directly.
        static thread_local std::vector<uint8_t> crcScratch;
        crcScratch.resize(expectedLen);
        std::memcpy(crcScratch.data(), zeroedHdr, 16);
        std::memcpy(crcScratch.data() + 16, data + 16, expectedLen - 16);
        crc = hz26_crc16(crcScratch.data(), expectedLen);
    }
    if (crc != expectedCrc) {
        return false;
    }

    const int width = isBottom ? kBotW : kTopW;
    const uint16_t maxTiles = isBottom ? HZ26_BOT_TILES : HZ26_TOP_TILES;
    std::vector<uint32_t> &staging = isBottom ? stagingBot_ : stagingTop_;

    uint16_t tile256[256];
    size_t pos = 16;
    const size_t bodyEnd = 16u + static_cast<size_t>(payloadBytes);
    int applied = 0;
    uint8_t lastCodec = 0;

    for (int i = 0; i < static_cast<int>(tileCount); ++i) {
        if (pos + 4 > bodyEnd) {
            break;
        }
        const uint16_t tileIdx = readU16LE(data + pos);
        const uint16_t codecAndLen = readU16LE(data + pos + 2);
        pos += 4;

        const uint8_t codec = static_cast<uint8_t>((codecAndLen >> 13) & 0x7u);
        const uint16_t tlen = static_cast<uint16_t>(codecAndLen & 0x1FFFu);
        if (pos + tlen > bodyEnd || tileIdx >= maxTiles) {
            break;
        }

        if (hz26_decode_tile(data + pos, tlen, codec, tile256)) {
            const int strip = tileIdx / HZ26_TILES_Y;
            const int ty = tileIdx % HZ26_TILES_Y;
            const int x0 = strip * HZ26_TILE_DIM;
            const int y0 = ty * HZ26_TILE_DIM;

            // 3DS framebuffer tiles are column-major (col 0..15, y 0..15 with y=0 at screen bottom).
            // Landscape coordinates place (lx, ly = 239 - rawY) at staging[ly * width + lx].
            for (int c = 0; c < HZ26_TILE_DIM; ++c) {
                const int lx = x0 + c;
                const uint16_t *srcCol = tile256 + c * HZ26_TILE_DIM;
                for (int y = 0; y < HZ26_TILE_DIM; ++y) {
                    const int ly = (kHeight - 1) - (y0 + y);
                    staging[static_cast<size_t>(ly) * width + lx] = lut565_[srcCol[y]];
                }
            }
            ++applied;
            lastCodec = codec;
        }
        pos += tlen;
    }

    if ((flags & HZ26_FLAG_END_OF_FRAME) != 0) {
        std::lock_guard<std::mutex> lock(frameMutex_);
        if (isBottom) {
            std::copy(stagingBot_.begin(), stagingBot_.end(), readyBot_.begin());
            ++botSerial_;
        } else {
            std::copy(stagingTop_.begin(), stagingTop_.end(), readyTop_.begin());
            ++topSerial_;
        }
    }

    outInfo = HzDecodedPacketInfo{};
    outInfo.frameId = frameId;
    outInfo.isBottom = isBottom;
    outInfo.gspFormat = gspFmt;
    outInfo.pktIdx = pktIdx;
    outInfo.flags = flags;
    outInfo.dirtyTotal = dirtyTotal;
    outInfo.seqGlobal = seqGlobal;
    outInfo.tilesApplied = applied;
    outInfo.lastCodec = lastCodec;
    outInfo.hasTelemetry = hasTelem;

    if (hasTelem) {
        const size_t tOff = bodyEnd;
        outInfo.telemetry.dmaUs = readU32LE(data + tOff + 0);
        outInfo.telemetry.scanUs = readU32LE(data + tOff + 4);
        outInfo.telemetry.encodeUs = readU32LE(data + tOff + 8);
        outInfo.telemetry.netUs = readU32LE(data + tOff + 12);
        if (hasTelemV2) {
            outInfo.telemetry.hasExt = true;
            outInfo.telemetry.pktsSent = readU16LE(data + tOff + 16);
            outInfo.telemetry.eagainDrops = readU16LE(data + tOff + 18);
            outInfo.telemetry.loopUs = readU32LE(data + tOff + 20);
            outInfo.telemetry.sleepUs = readU32LE(data + tOff + 24);
            outInfo.telemetry.refineTiles = readU16LE(data + tOff + 28);
            outInfo.telemetry.core0Active = (data[tOff + 30] & 1u) != 0;
            outInfo.telemetry.govTier = static_cast<uint8_t>((data[tOff + 30] >> 1) & 0x3u);
            const uint8_t chunkSampler = data[tOff + 31];
            outInfo.telemetry.chunkKB = chunkSampler & 0x0Fu;
            outInfo.telemetry.samplerAck = static_cast<uint8_t>(chunkSampler >> 4);
        }
    }

    return true;
}

bool HzDecoder::copyTopIfUpdated(uint64_t &seenSerial, std::vector<uint32_t> &outRGBA) const {
    std::lock_guard<std::mutex> lock(frameMutex_);
    if (topSerial_ == seenSerial) {
        return false;
    }
    seenSerial = topSerial_;
    outRGBA = readyTop_;
    return true;
}

bool HzDecoder::copyBotIfUpdated(uint64_t &seenSerial, std::vector<uint32_t> &outRGBA) const {
    std::lock_guard<std::mutex> lock(frameMutex_);
    if (botSerial_ == seenSerial) {
        return false;
    }
    seenSerial = botSerial_;
    outRGBA = readyBot_;
    return true;
}

void HzDecoder::snapshotScreens(std::vector<uint32_t> &topOut, std::vector<uint32_t> &botOut) const {
    std::lock_guard<std::mutex> lock(frameMutex_);
    topOut = readyTop_;
    botOut = readyBot_;
}

} // namespace hzpc
