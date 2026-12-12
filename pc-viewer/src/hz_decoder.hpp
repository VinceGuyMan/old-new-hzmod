#ifndef HZPC_DECODER_HPP
#define HZPC_DECODER_HPP

#include "hz26_protocol.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace hzpc {

struct HzTelemetrySnapshot {
    uint32_t dmaUs = 0;
    uint32_t scanUs = 0;
    uint32_t encodeUs = 0;
    uint32_t netUs = 0;
    uint16_t pktsSent = 0;
    uint16_t eagainDrops = 0;
    uint32_t loopUs = 0;
    uint32_t sleepUs = 0;
    uint16_t refineTiles = 0;
    bool core0Active = false;
    uint8_t chunkKB = 0;
    uint8_t samplerAck = 0;
    bool hasExt = false;
    uint8_t govTier = 0;
};

struct HzDecodedPacketInfo {
    uint16_t frameId = 0;
    bool isBottom = false;
    uint8_t gspFormat = 0;
    uint8_t pktIdx = 0;
    uint8_t flags = 0;
    uint16_t dirtyTotal = 0;
    uint16_t seqGlobal = 0;
    int tilesApplied = 0;
    uint8_t lastCodec = 0;
    bool hasTelemetry = false;
    HzTelemetrySnapshot telemetry{};
};

/// Decodes HzMod 2026 UDP video datagrams into landscape ABGR8888 framebuffers
/// (400x240 top, 320x240 bottom) compatible with SDL_PIXELFORMAT_ABGR8888 and RGBA PNG export.
class HzDecoder {
public:
    static constexpr int kTopW = HZ26_TOP_W;
    static constexpr int kBotW = HZ26_BOT_W;
    static constexpr int kHeight = HZ26_SCREEN_H;

    HzDecoder();

    /// Resets framebuffers to black and clears frame serials.
    void reset();

    /// Parses and validates one Hz26 UDP video packet, applying its tiles to the staging
    /// buffer and publishing to the ready buffer on END_OF_FRAME (or zero-dirty keepalive).
    bool applyUdpPacket(const uint8_t *data, size_t len, HzDecodedPacketInfo &outInfo);

    /// Copies the ready top RGBA buffer if `seenSerial` is outdated, updating `seenSerial`.
    bool copyTopIfUpdated(uint64_t &seenSerial, std::vector<uint32_t> &outRGBA) const;

    /// Copies the ready bottom RGBA buffer if `seenSerial` is outdated, updating `seenSerial`.
    bool copyBotIfUpdated(uint64_t &seenSerial, std::vector<uint32_t> &outRGBA) const;

    /// Copies the most recent top and bottom ready RGBA buffers unconditionally (for screenshots).
    void snapshotScreens(std::vector<uint32_t> &topOut, std::vector<uint32_t> &botOut) const;

    /// Returns short display tag for a Hz26TileCodec value.
    static const char *codecTag(uint8_t codec);

    /// Converts a single RGB565 pixel into little-endian ABGR8888 (R,G,B,A in memory).
    static inline uint32_t rgb565ToRgba(uint16_t px) {
        const uint32_t r5 = (px >> 11) & 0x1Fu;
        const uint32_t g6 = (px >> 5) & 0x3Fu;
        const uint32_t b5 = px & 0x1Fu;
        const uint32_t r8 = (r5 << 3) | (r5 >> 2);
        const uint32_t g8 = (g6 << 2) | (g6 >> 4);
        const uint32_t b8 = (b5 << 3) | (b5 >> 2);
        return (0xFFu << 24) | (b8 << 16) | (g8 << 8) | r8;
    }

private:
    std::array<uint32_t, 65536> lut565_{};
    std::vector<uint32_t> stagingTop_;
    std::vector<uint32_t> stagingBot_;
    std::vector<uint32_t> readyTop_;
    std::vector<uint32_t> readyBot_;
    uint64_t topSerial_ = 0;
    uint64_t botSerial_ = 0;
    mutable std::mutex frameMutex_;
};

} // namespace hzpc

#endif // HZPC_DECODER_HPP
