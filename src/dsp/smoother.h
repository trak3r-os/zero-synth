// ZERO-OS — OnePole parameter smoother. Per-sample, block-size independent;
// used to make macro/parameter automation click-free from the Tracker.
#pragma once

#include <cmath>

namespace zero {

class OnePoleSmoother {
public:
    void setSampleRate(double sr) { sampleRate_ = sr; }
    // timeConstant in seconds; smaller = faster.
    void setTimeConstant(float t) {
        tc_ = t < 1e-5f ? 1e-5f : t;
        coeff_ = 1.0f - std::exp(-1.0f / (tc_ * static_cast<float>(sampleRate_)));
    }
    // Reset both the current value and the target: after a patch load the
    // smoother must start settled, not slew from a stale target.
    void reset(float value) { value_ = value; target_ = value; }
    void setTarget(float t) { target_ = t; }
    float target() const { return target_; }
    // Advance one sample toward the target.
    float process() {
        value_ += (target_ - value_) * coeff_;
        return value_;
    }
    float value() const { return value_; }

private:
    double sampleRate_ = 48000.0;
    float tc_ = 0.01f;
    float coeff_ = 0.0f;
    float value_ = 0.0f;
    float target_ = 0.0f;
};

} // namespace zero
