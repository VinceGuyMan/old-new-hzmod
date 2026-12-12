#ifndef HZPC_AUDIO_HPP
#define HZPC_AUDIO_HPP

#include "hz26_protocol.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace hzpc {

struct HzAudioStats {
    uint64_t packetsReceived = 0;
    uint64_t seqDrops = 0;
    uint16_t tapDrops = 0;
    uint16_t dspOffset = 0;
    uint16_t inputSampleRate = 32728;
    uint64_t underruns = 0;
    double bufferMs = 0.0;
    float rmsLevel = 0.0f;
};

/// Headless stereo IMA-ADPCM decoder + Catmull-Rom cubic resampler + jitter ring buffer (48 kHz output).
class HzAudioEngine {
public:
    static constexpr double kOutputRate = 48000.0;
    static constexpr size_t kTargetCushionFrames = 4608; // ~96 ms @ 48 kHz
    static constexpr size_t kMaxRingFrames = 32768;

    HzAudioEngine();

    /// Resets jitter ring and resampler state without resetting lifetime output rate.
    void reset();

    /// Decodes a wireless Hz26AudioHeader (0x3642) packet and pushes resampled 48 kHz stereo float frames.
    bool ingestAudioPacket(const uint8_t *data, size_t len);

    /// Pulls `stereoFrames` interleaved stereo float samples for audio callback playback.
    void pullSamples(float *outInterleaved, size_t stereoFrames, float volume, bool muted);

    /// Returns a thread-safe snapshot of audio jitter & DSP tap telemetry.
    HzAudioStats snapshotStats() const;

private:
    mutable std::mutex mutex_;
    std::vector<float> ringInterleaved_; // power-of-two kMaxRingFrames * 2 floats
    size_t readIdx_ = 0;
    size_t writeIdx_ = 0;
    size_t bufferedFrames_ = 0;
    bool primed_ = false;
    float fadeGain_ = 0.0f;
    float holdL_ = 0.0f;
    float holdR_ = 0.0f;

    // Resampler & continuity state
    bool hasSeq_ = false;
    uint16_t lastSeq_ = 0;
    bool hasHistory_ = false;
    float prev2L_ = 0.0f, prev2R_ = 0.0f;
    float prev1L_ = 0.0f, prev1R_ = 0.0f;
    float prev0L_ = 0.0f, prev0R_ = 0.0f;
    double phase_ = 0.0;

    std::vector<int16_t> scratchPCM_;
    std::vector<float> resampledScratch_;
    HzAudioStats stats_{};
};

} // namespace hzpc

#endif // HZPC_AUDIO_HPP
