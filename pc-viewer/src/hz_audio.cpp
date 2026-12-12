#include "hz_audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace hzpc {

namespace {

inline uint16_t readU16LE(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline int16_t readI16LE(const uint8_t *p) {
    return static_cast<int16_t>(readU16LE(p));
}

inline float catmullRom(float ym1, float y0, float y1, float y2, float t) {
    const float c0 = y0;
    const float c1 = 0.5f * (y1 - ym1);
    const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
    const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

} // namespace

HzAudioEngine::HzAudioEngine()
    : ringInterleaved_(kMaxRingFrames * 2u, 0.0f) {}

void HzAudioEngine::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    readIdx_ = 0;
    writeIdx_ = 0;
    bufferedFrames_ = 0;
    primed_ = false;
    fadeGain_ = 0.0f;
    holdL_ = 0.0f;
    holdR_ = 0.0f;
    hasSeq_ = false;
    lastSeq_ = 0;
    hasHistory_ = false;
    prev2L_ = prev2R_ = 0.0f;
    prev1L_ = prev1R_ = 0.0f;
    prev0L_ = prev0R_ = 0.0f;
    phase_ = 0.0;
    stats_ = HzAudioStats{};
}

bool HzAudioEngine::ingestAudioPacket(const uint8_t *data, size_t len) {
    if (!data || len < sizeof(Hz26AudioHeader)) {
        return false;
    }

    const uint16_t magic = readU16LE(data + 0);
    if (magic != HZ26_AUDIO_MAGIC) {
        return false;
    }

    const uint16_t seq = readU16LE(data + 2);
    const uint16_t sampleRate = readU16LE(data + 4);
    const uint8_t channels = data[6];
    const uint8_t flags = data[7];
    const int16_t predL = readI16LE(data + 8);
    const int16_t predR = readI16LE(data + 10);
    const uint8_t idxL = std::min<uint8_t>(data[12], 88);
    const uint8_t idxR = std::min<uint8_t>(data[13], 88);
    const uint16_t sampleFrames = readU16LE(data + 14);
    const uint16_t dspOffset = readU16LE(data + 16);
    const uint16_t tapDrops = readU16LE(data + 18);

    if (channels != 2 || (flags & HZ26_AUDIO_FLAG_IMA) == 0 || sampleFrames < 4) {
        return false;
    }
    const size_t expectedLen = sizeof(Hz26AudioHeader) + static_cast<size_t>(sampleFrames);
    if (len < expectedLen) {
        return false;
    }

    scratchPCM_.resize(static_cast<size_t>(sampleFrames) * 2u);
    Hz26ImaState stL{static_cast<int32_t>(predL), idxL};
    Hz26ImaState stR{static_cast<int32_t>(predR), idxR};
    const uint8_t *payload = data + sizeof(Hz26AudioHeader);
    for (size_t i = 0; i < sampleFrames; ++i) {
        const uint8_t packed = payload[i];
        scratchPCM_[i * 2u + 0u] = hz26_ima_decode_sample(packed & 0x0Fu, &stL);
        scratchPCM_[i * 2u + 1u] = hz26_ima_decode_sample((packed >> 4) & 0x0Fu, &stR);
    }

    std::lock_guard<std::mutex> lock(mutex_);

    bool continuous = true;
    if (hasSeq_) {
        const uint16_t delta = static_cast<uint16_t>(seq - lastSeq_);
        if (delta > 1 && delta < 1000) {
            stats_.seqDrops += static_cast<uint64_t>(delta - 1);
            continuous = false;
        } else if (delta == 0 || delta >= 1000) {
            continuous = false;
        }
    }
    hasSeq_ = true;
    lastSeq_ = seq;
    stats_.packetsReceived += 1;
    stats_.tapDrops = tapDrops;
    stats_.dspOffset = dspOffset;
    stats_.inputSampleRate = sampleRate;

    const float scale = 1.0f / 32768.0f;
    if (!hasHistory_ || !continuous) {
        const float s0L = static_cast<float>(scratchPCM_[0]) * scale;
        const float s0R = static_cast<float>(scratchPCM_[1]) * scale;
        prev2L_ = prev1L_ = prev0L_ = s0L;
        prev2R_ = prev1R_ = prev0R_ = s0R;
        phase_ = 0.0;
        hasHistory_ = true;
    }

    const double rawRate = (sampleRate >= 8000u && sampleRate <= 48000u) ? static_cast<double>(sampleRate) : 32728.0;
    const double exactInRate = (rawRate == 32728.0) ? (67027964.0 / 2048.0) : rawRate;
    double step = exactInRate / kOutputRate;
    if (bufferedFrames_ > kTargetCushionFrames + 2400) {
        step *= 1.0015;
    } else if (bufferedFrames_ > 0 && bufferedFrames_ < kTargetCushionFrames / 2) {
        step *= 0.9985;
    }

    resampledScratch_.clear();
    const int inFrames = static_cast<int>(sampleFrames);
    resampledScratch_.reserve(static_cast<size_t>(inFrames / step) * 2u + 32u);

    auto sampleAt = [&](int idx, float &outL, float &outR) {
        if (idx == -3) { outL = prev2L_; outR = prev2R_; return; }
        if (idx == -2) { outL = prev1L_; outR = prev1R_; return; }
        if (idx == -1) { outL = prev0L_; outR = prev0R_; return; }
        const int clamped = std::max(0, std::min(inFrames - 1, idx));
        outL = static_cast<float>(scratchPCM_[clamped * 2 + 0]) * scale;
        outR = static_cast<float>(scratchPCM_[clamped * 2 + 1]) * scale;
    };

    double pos = phase_;
    float sumSq = 0.0f;
    int rmsCount = 0;
    int sampCount = 0;

    while (true) {
        const int idx = static_cast<int>(std::floor(pos));
        if (idx + 2 >= inFrames) {
            break;
        }
        const float t = static_cast<float>(pos - static_cast<double>(idx));
        float m1L, m1R, p0L, p0R, p1L, p1R, p2L, p2R;
        sampleAt(idx - 1, m1L, m1R);
        sampleAt(idx,     p0L, p0R);
        sampleAt(idx + 1, p1L, p1R);
        sampleAt(idx + 2, p2L, p2R);

        const float l = std::max(-1.0f, std::min(1.0f, catmullRom(m1L, p0L, p1L, p2L, t)));
        const float r = std::max(-1.0f, std::min(1.0f, catmullRom(m1R, p0R, p1R, p2R, t)));
        resampledScratch_.push_back(l);
        resampledScratch_.push_back(r);
        if ((sampCount & 15) == 0) {
            sumSq += l * l + r * r;
            ++rmsCount;
        }
        ++sampCount;
        pos += step;
    }

    phase_ = pos - static_cast<double>(inFrames);
    prev2L_ = static_cast<float>(scratchPCM_[(inFrames - 3) * 2 + 0]) * scale;
    prev2R_ = static_cast<float>(scratchPCM_[(inFrames - 3) * 2 + 1]) * scale;
    prev1L_ = static_cast<float>(scratchPCM_[(inFrames - 2) * 2 + 0]) * scale;
    prev1R_ = static_cast<float>(scratchPCM_[(inFrames - 2) * 2 + 1]) * scale;
    prev0L_ = static_cast<float>(scratchPCM_[(inFrames - 1) * 2 + 0]) * scale;
    prev0R_ = static_cast<float>(scratchPCM_[(inFrames - 1) * 2 + 1]) * scale;

    if (rmsCount > 0) {
        stats_.rmsLevel = std::min(1.0f, std::sqrt(sumSq / static_cast<float>(rmsCount * 2)));
    }

    const size_t newFrames = resampledScratch_.size() / 2u;
    const size_t maxKeep = kTargetCushionFrames * 3u;
    for (size_t i = 0; i < newFrames; ++i) {
        if (bufferedFrames_ >= maxKeep) {
            readIdx_ = (readIdx_ + 1u) % kMaxRingFrames;
            --bufferedFrames_;
        }
        ringInterleaved_[writeIdx_ * 2u + 0u] = resampledScratch_[i * 2u + 0u];
        ringInterleaved_[writeIdx_ * 2u + 1u] = resampledScratch_[i * 2u + 1u];
        writeIdx_ = (writeIdx_ + 1u) % kMaxRingFrames;
        ++bufferedFrames_;
    }

    if (!primed_ && bufferedFrames_ >= kTargetCushionFrames) {
        primed_ = true;
    }
    stats_.bufferMs = (static_cast<double>(bufferedFrames_) * 1000.0) / kOutputRate;
    return true;
}

void HzAudioEngine::pullSamples(float *outInterleaved, size_t stereoFrames, float volume, bool muted) {
    if (!outInterleaved || stereoFrames == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!primed_) {
        std::fill_n(outInterleaved, stereoFrames * 2u, 0.0f);
        return;
    }

    const float gain = muted ? 0.0f : std::max(0.0f, std::min(2.0f, volume));
    bool hitUnderrun = false;

    for (size_t i = 0; i < stereoFrames; ++i) {
        if (bufferedFrames_ > 0) {
            holdL_ = ringInterleaved_[readIdx_ * 2u + 0u];
            holdR_ = ringInterleaved_[readIdx_ * 2u + 1u];
            readIdx_ = (readIdx_ + 1u) % kMaxRingFrames;
            --bufferedFrames_;
            fadeGain_ = std::min(1.0f, fadeGain_ + 0.02f);
        } else {
            hitUnderrun = true;
            fadeGain_ *= 0.992f;
        }
        outInterleaved[i * 2u + 0u] = holdL_ * fadeGain_ * gain;
        outInterleaved[i * 2u + 1u] = holdR_ * fadeGain_ * gain;
    }

    if (hitUnderrun) {
        stats_.underruns += 1;
        if (bufferedFrames_ == 0 && fadeGain_ < 0.01f) {
            primed_ = false;
        }
    }
    stats_.bufferMs = (static_cast<double>(bufferedFrames_) * 1000.0) / kOutputRate;
}

HzAudioStats HzAudioEngine::snapshotStats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}

} // namespace hzpc
