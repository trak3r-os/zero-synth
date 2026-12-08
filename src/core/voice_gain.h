// ZERO-OS — adaptive per-voice gain for polyphonic engines.
// Engines normalise the voice sum by the number of sounding voices so a full
// chord stays below full scale (peak <= kPeak at any polyphony). A plain
// 0.9 / count changes instantly whenever a voice ends, which makes the
// surviving voices step louder (a level jump on every release). This keeps the
// bound by falling instantly (more voices => lower gain, never above 0.9/count)
// but rises with a ~200 ms one-pole, so the remaining voices swell smoothly.
// Per-sample and deterministic, hence independent of the host block size.
#pragma once

#include <cmath>

namespace zero {

class AdaptiveVoiceGain {
public:
    static constexpr float kPeak = 0.9f;

    void setSampleRate(double sampleRate) {
        upCoef_ = 1.0f - std::exp(-1.0f / (0.2f * static_cast<float>(sampleRate)));
    }
    void reset() { gain_ = kPeak; }

    // Call once per sample with the number of sounding voices.
    float next(unsigned int active) {
        const float target = kPeak / (active > 0 ? static_cast<float>(active) : 1.0f);
        if (target < gain_) gain_ = target;
        else gain_ += (target - gain_) * upCoef_;
        return gain_;
    }

private:
    float gain_ = kPeak;
    float upCoef_ = 1.0f - 0.99989f; // ~200 ms at 44.1 kHz until setSampleRate()
};

} // namespace zero
