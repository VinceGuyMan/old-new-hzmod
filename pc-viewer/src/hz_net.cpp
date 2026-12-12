#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "hz_net.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

namespace hzpc {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidSock = INVALID_SOCKET;
inline void closeNativeSocket(NativeSocket s) {
    if (s != INVALID_SOCKET) {
        closesocket(s);
    }
}
struct WsaGuard {
    bool ok = false;
    WsaGuard() {
        WSADATA wsa{};
        ok = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    ~WsaGuard() {
        if (ok) {
            WSACleanup();
        }
    }
};
#else
using NativeSocket = int;
constexpr NativeSocket kInvalidSock = -1;
inline void closeNativeSocket(NativeSocket s) {
    if (s >= 0) {
        close(s);
    }
}
#endif

bool isTransientRecvError() {
#ifdef _WIN32
    const int err = WSAGetLastError();
    return err == WSAETIMEDOUT || err == WSAEWOULDBLOCK || err == WSAEINTR || err == WSAECONNRESET;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNREFUSED;
#endif
}

NativeSocket openAndBindUdpSocket(uint16_t &outLocalPort) {
    NativeSocket fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd == kInvalidSock) {
        return kInvalidSock;
    }

    int rcvBuf = 2 * 1024 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char *>(&rcvBuf), sizeof(rcvBuf));

#ifdef _WIN32
    DWORD timeoutMs = 40;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeoutMs), sizeof(timeoutMs));
#else
    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 40000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    bindAddr.sin_port = htons(HZ26_DATA_UDP_PORT);

    if (bind(fd, reinterpret_cast<const sockaddr *>(&bindAddr), sizeof(bindAddr)) != 0) {
        bindAddr.sin_port = htons(0);
        if (bind(fd, reinterpret_cast<const sockaddr *>(&bindAddr), sizeof(bindAddr)) != 0) {
            closeNativeSocket(fd);
            return kInvalidSock;
        }
    }

    sockaddr_in actualAddr{};
    socklen_t actualLen = static_cast<socklen_t>(sizeof(actualAddr));
    outLocalPort = HZ26_DATA_UDP_PORT;
    if (getsockname(fd, reinterpret_cast<sockaddr *>(&actualAddr), &actualLen) == 0) {
        outLocalPort = ntohs(actualAddr.sin_port);
    }
    return fd;
}

uint8_t bottomDivFor(HzBottomMode mode) {
    switch (mode) {
    case HzBottomMode::Smart: return HZ26_BOT_DIV_SMART;
    case HzBottomMode::Fast:  return 2;
    case HzBottomMode::Sync:  return 1;
    case HzBottomMode::Off:   return 4;
    }
    return HZ26_BOT_DIV_SMART;
}

bool resolveIPv4(const std::string &ip, uint16_t port, sockaddr_in &outAddr) {
    std::memset(&outAddr, 0, sizeof(outAddr));
    outAddr.sin_family = AF_INET;
    outAddr.sin_port = htons(port);
    return inet_pton(AF_INET, ip.c_str(), &outAddr.sin_addr) == 1;
}

} // namespace

HzNetClient::HzNetClient(HzDecoder &decoder, HzAudioEngine &audio)
    : decoder_(decoder), audio_(audio) {}

HzNetClient::~HzNetClient() {
    disconnect();
}

void HzNetClient::connect(const HzStreamConfig &cfg) {
    disconnect();

    decoder_.reset();
    audio_.reset();

    {
        std::lock_guard<std::mutex> lock(configMutex_);
        pendingConfig_ = cfg;
        configDirty_ = false;
        keyframeRequested_ = false;
    }
    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_ = HzLiveStats{};
        stats_.connected = true;
        stats_.statusText = "Connecting to " + cfg.hostIP + "...";
    }

    running_.store(true);
    worker_ = std::thread(&HzNetClient::workerLoop, this, cfg);
}

void HzNetClient::disconnect() {
    running_.store(false);
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock(statsMutex_);
    stats_.connected = false;
    stats_.receiving = false;
    stats_.fpsTop = 0.0;
    stats_.fpsBot = 0.0;
    stats_.kbps = 0.0;
    stats_.statusText = "Disconnected";
}

void HzNetClient::updateConfig(const HzStreamConfig &cfg) {
    std::lock_guard<std::mutex> lock(configMutex_);
    pendingConfig_ = cfg;
    configDirty_ = true;
}

void HzNetClient::requestKeyframe() {
    std::lock_guard<std::mutex> lock(configMutex_);
    keyframeRequested_ = true;
}

HzLiveStats HzNetClient::snapshotStats() const {
    HzLiveStats out;
    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        out = stats_;
    }
    out.audio = audio_.snapshotStats();
    return out;
}

void HzNetClient::sendControl(
    uint8_t cmd,
    const HzStreamConfig &cfg,
    uint16_t localPort,
    uintptr_t sockRaw
) {
    NativeSocket fd = static_cast<NativeSocket>(sockRaw);
    if (fd == kInvalidSock) {
        return;
    }

    sockaddr_in peer{};
    if (!resolveIPv4(cfg.hostIP, HZ26_DATA_UDP_PORT, peer)) {
        return;
    }

    Hz26ControlPacket pkt{};
    pkt.magic = HZ26_CTRL_MAGIC;
    pkt.cmd = cmd;
    pkt.udp_port = localPort;

    uint8_t screenMask = cfg.bottomOnlyFocus
        ? 0x02u
        : static_cast<uint8_t>(0x01u | ((cfg.bottomMode != HzBottomMode::Off) ? 0x02u : 0x00u));
    pkt.screen_mask = screenMask;
    pkt.quality_mode = static_cast<uint8_t>(cfg.qualityMode);
    pkt.bottom_div = bottomDivFor(cfg.bottomMode);
    pkt.cpu_limit = 0;
    pkt.udp_chunk_kb = static_cast<uint8_t>(cfg.packetChunkKB);

    uint8_t expFlags = HZ26_EXP_BIG_SNDBUF;
    if (cfg.refinement) expFlags |= HZ26_EXP_REFINEMENT;
    if (cfg.slicedBottom) expFlags |= HZ26_EXP_SLICED_BOT;
    if (cfg.wirelessAudio) expFlags |= HZ26_EXP_WIRELESS_AUDIO;
    pkt.exp_flags = expFlags;
    pkt.refine_budget = 24;
    pkt.top_sampler = cfg.topSampler;

    sendto(
        fd,
        reinterpret_cast<const char *>(&pkt),
        static_cast<int>(sizeof(pkt)),
        0,
        reinterpret_cast<const sockaddr *>(&peer),
        static_cast<int>(sizeof(peer))
    );
}

void HzNetClient::workerLoop(HzStreamConfig cfg) {
#ifdef _WIN32
    WsaGuard wsaGuard;
    if (!wsaGuard.ok) {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_.connected = false;
        stats_.statusText = "Winsock2 initialization failed";
        return;
    }
#endif

    sockaddr_in targetCheck{};
    if (!resolveIPv4(cfg.hostIP, HZ26_DATA_UDP_PORT, targetCheck)) {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_.connected = false;
        stats_.statusText = "Invalid 3DS IP address: " + cfg.hostIP;
        running_.store(false);
        return;
    }

    uint16_t localPort = HZ26_DATA_UDP_PORT;
    NativeSocket fd = openAndBindUdpSocket(localPort);
    if (fd == kInvalidSock) {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_.connected = false;
        stats_.statusText = "Failed to bind local UDP port";
        running_.store(false);
        return;
    }

    sendControl(HZ26_CTRL_CMD_START_UDP, cfg, localPort, static_cast<uintptr_t>(fd));

    std::vector<uint8_t> recvBuf(9216);
    using Clock = std::chrono::steady_clock;
    auto lastKeepalive = Clock::now();
    auto lastWindow = Clock::now();
    auto lastPacketAt = Clock::time_point{};
    int recvErrStreak = 0;

    uint64_t bytesWindow = 0;
    int topFramesWindow = 0;
    int botFramesWindow = 0;
    bool hasLastSeq = false;
    uint16_t lastSeq = 0;
    uint64_t seqReceived = 0;
    uint64_t seqMissed = 0;
    double latestDirtyPct = 0.0;
    std::string latestCodecTag = "QOI";
    bool latestHimem = false;
    bool latestInterlaced = false;
    HzTelemetrySnapshot latestTelem{};

    while (running_.load()) {
        bool sendStart = false;
        bool sendKf = false;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            if (configDirty_) {
                cfg = pendingConfig_;
                configDirty_ = false;
                sendStart = true;
            }
            if (keyframeRequested_) {
                keyframeRequested_ = false;
                sendKf = true;
            }
        }
        if (sendStart) {
            sendControl(HZ26_CTRL_CMD_START_UDP, cfg, localPort, static_cast<uintptr_t>(fd));
            lastKeepalive = Clock::now();
        }
        if (sendKf) {
            sendControl(HZ26_CTRL_CMD_KEYFRAME, cfg, localPort, static_cast<uintptr_t>(fd));
        }

        const auto now = Clock::now();
        const bool activeStream = (lastPacketAt.time_since_epoch().count() != 0) &&
            (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastPacketAt).count() < 2000);
        const auto intervalMs = activeStream ? 2000 : 1500;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastKeepalive).count() >= intervalMs) {
            sendControl(activeStream ? HZ26_CTRL_CMD_PING : HZ26_CTRL_CMD_START_UDP, cfg, localPort, static_cast<uintptr_t>(fd));
            lastKeepalive = now;
        }

        sockaddr_in fromAddr{};
        socklen_t fromLen = static_cast<socklen_t>(sizeof(fromAddr));
        const int n = recvfrom(
            fd,
            reinterpret_cast<char *>(recvBuf.data()),
            static_cast<int>(recvBuf.size()),
            0,
            reinterpret_cast<sockaddr *>(&fromAddr),
            &fromLen
        );

        if (n < 0) {
            if (!isTransientRecvError() && ++recvErrStreak >= 5) {
                closeNativeSocket(fd);
                fd = kInvalidSock;
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                fd = openAndBindUdpSocket(localPort);
                recvErrStreak = 0;
                if (fd != kInvalidSock) {
                    sendControl(HZ26_CTRL_CMD_START_UDP, cfg, localPort, static_cast<uintptr_t>(fd));
                    lastKeepalive = Clock::now();
                }
            }
        } else if (n >= 2) {
            recvErrStreak = 0;
            lastPacketAt = Clock::now();
            bytesWindow += static_cast<uint64_t>(n);

            const uint16_t magic = static_cast<uint16_t>(recvBuf[0]) | (static_cast<uint16_t>(recvBuf[1]) << 8);
            if (magic == HZ26_AUDIO_MAGIC) {
                if (cfg.wirelessAudio) {
                    audio_.ingestAudioPacket(recvBuf.data(), static_cast<size_t>(n));
                }
            } else if (magic == HZ26_UDP_MAGIC) {
                HzDecodedPacketInfo info{};
                if (decoder_.applyUdpPacket(recvBuf.data(), static_cast<size_t>(n), info)) {
                    if (hasLastSeq) {
                        const uint16_t delta = static_cast<uint16_t>(info.seqGlobal - lastSeq);
                        if (delta > 1 && delta < 500) {
                            seqMissed += static_cast<uint64_t>(delta - 1);
                        }
                    }
                    hasLastSeq = true;
                    lastSeq = info.seqGlobal;
                    ++seqReceived;

                    if (info.tilesApplied > 0) {
                        latestCodecTag = HzDecoder::codecTag(info.lastCodec);
                    }
                    latestHimem = (info.flags & HZ26_FLAG_HIMEM_MODE) != 0;
                    latestInterlaced = (info.flags & HZ26_FLAG_INTERLACED) != 0;

                    if (!info.isBottom) {
                        latestDirtyPct = static_cast<double>(info.dirtyTotal) * 100.0 /
                                         static_cast<double>(HZ26_TOP_TILES);
                    }
                    if ((info.flags & HZ26_FLAG_END_OF_FRAME) != 0) {
                        if (info.isBottom) {
                            ++botFramesWindow;
                        } else {
                            ++topFramesWindow;
                        }
                    }
                    if (info.hasTelemetry) {
                        latestTelem = info.telemetry;
                    }
                }
            }
        }

        const auto winElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - lastWindow).count();
        if (winElapsedMs >= 500) {
            const double dtSec = static_cast<double>(winElapsedMs) / 1000.0;
            const bool receiving = (lastPacketAt.time_since_epoch().count() != 0) &&
                (std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - lastPacketAt).count() < 2000);
            const uint64_t totalSeq = seqReceived + seqMissed;
            const double lossPct = totalSeq > 0
                ? (static_cast<double>(seqMissed) * 100.0 / static_cast<double>(totalSeq))
                : 0.0;

            char statusBuf[160];
            if (receiving) {
                std::snprintf(statusBuf, sizeof(statusBuf),
                              "Streaming %s:%d (port %u)",
                              cfg.hostIP.c_str(), HZ26_DATA_UDP_PORT, static_cast<unsigned>(localPort));
            } else {
                std::snprintf(statusBuf, sizeof(statusBuf),
                              "Waiting for 3DS stream at %s:%d...",
                              cfg.hostIP.c_str(), HZ26_DATA_UDP_PORT);
            }

            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                stats_.connected = true;
                stats_.receiving = receiving;
                stats_.fpsTop = static_cast<double>(topFramesWindow) / dtSec;
                stats_.fpsBot = static_cast<double>(botFramesWindow) / dtSec;
                stats_.kbps = (static_cast<double>(bytesWindow) / 1024.0) / dtSec;
                stats_.packetLossPct = lossPct;
                stats_.dirtyPct = latestDirtyPct;
                stats_.codecTag = latestCodecTag;
                stats_.himemMode = latestHimem;
                stats_.interlaced = latestInterlaced;
                stats_.telemetry = latestTelem;
                stats_.statusText = statusBuf;
            }

            bytesWindow = 0;
            topFramesWindow = 0;
            botFramesWindow = 0;
            if (totalSeq > 400) {
                seqReceived = 0;
                seqMissed = 0;
            }
            lastWindow = Clock::now();
        }
    }

    sendControl(HZ26_CTRL_CMD_STOP, cfg, localPort, static_cast<uintptr_t>(fd));
    closeNativeSocket(fd);
}

} // namespace hzpc
