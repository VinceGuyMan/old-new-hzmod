#ifndef HZPC_NET_HPP
#define HZPC_NET_HPP

#include "hz26_protocol.h"
#include "hz_audio.hpp"
#include "hz_decoder.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace hzpc {

enum class HzBottomMode : int {
    Smart = 0,
    Fast  = 1,
    Sync  = 2,
    Off   = 3,
};

struct HzStreamConfig {
    std::string hostIP = "192.168.1.100";
    int qualityMode = 0;         // 0=Auto Smart, 1=Lossless QOI, 2=3D Sharp (BC1), 3=Max-FPS
    HzBottomMode bottomMode = HzBottomMode::Smart;
    int packetChunkKB = 0;       // 0=1.4KB MTU, 2, 3, 6, 8
    bool refinement = true;
    bool slicedBottom = true;
    bool wirelessAudio = true;
    bool bottomOnlyFocus = false;
    uint8_t topSampler = HZ26_SAMPLER_DEFAULT;
};

struct HzLiveStats {
    bool connected = false;
    bool receiving = false;
    double fpsTop = 0.0;
    double fpsBot = 0.0;
    double kbps = 0.0;
    double packetLossPct = 0.0;
    double dirtyPct = 0.0;
    std::string codecTag = "QOI";
    bool himemMode = false;
    bool interlaced = false;
    HzTelemetrySnapshot telemetry{};
    HzAudioStats audio{};
    std::string statusText = "Idle — Enter 3DS IP & click Connect";
};

/// Cross-platform UDP streaming client for HzMod 2026 (video 0x365A + audio 0x3642).
class HzNetClient {
public:
    HzNetClient(HzDecoder &decoder, HzAudioEngine &audio);
    ~HzNetClient();

    HzNetClient(const HzNetClient &) = delete;
    HzNetClient &operator=(const HzNetClient &) = delete;

    /// Connects (starts worker thread, binds local UDP port, sends START_UDP control packet).
    void connect(const HzStreamConfig &cfg);

    /// Stops stream, sends STOP packet, and joins worker thread.
    void disconnect();

    /// Updates stream parameters and sends an updated START_UDP packet if connected.
    void updateConfig(const HzStreamConfig &cfg);

    /// Sends an immediate keyframe request (HZ26_CTRL_CMD_KEYFRAME).
    void requestKeyframe();

    /// Returns a thread-safe snapshot of live video, network, and audio statistics.
    HzLiveStats snapshotStats() const;

private:
    void workerLoop(HzStreamConfig initialCfg);
    void sendControl(uint8_t cmd, const HzStreamConfig &cfg, uint16_t localPort, uintptr_t sockRaw);

    HzDecoder &decoder_;
    HzAudioEngine &audio_;

    mutable std::mutex configMutex_;
    HzStreamConfig pendingConfig_{};
    bool configDirty_ = false;
    bool keyframeRequested_ = false;

    mutable std::mutex statsMutex_;
    HzLiveStats stats_{};

    std::atomic<bool> running_{false};
    std::thread worker_;
};

} // namespace hzpc

#endif // HZPC_NET_HPP
