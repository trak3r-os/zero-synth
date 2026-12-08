#include "dsp/filter.h"

#include <algorithm>
#include <cmath>

namespace zero {

void StateVariableFilter::setSampleRate(double sr) {
    sampleRate_ = sr;
    setCutoff(cutoff_);
    setResonance(resonance_);
}

void StateVariableFilter::setCutoff(float hz) {
    cutoff_ = std::clamp(hz, 10.0f, static_cast<float>(sampleRate_ * 0.45));
    // Zavalishin SVF: f = 2*sin(pi*fc/fs) approximated by 2*pi*fc/fs for low fc/fs
    f_ = 2.0f * static_cast<float>(M_PI) * cutoff_ / static_cast<float>(sampleRate_);
    if (f_ > 1.0f) f_ = 1.0f;
}

void StateVariableFilter::setResonance(float res) {
    resonance_ = std::clamp(res, 0.0f, 0.99f);
    q_ = 1.0f - resonance_; // damping; res=0 -> q=1 (no resonance), res->1 -> q->0 (self-osc)
}

void StateVariableFilter::reset() {
    low_ = band_ = 0.0f;
}

float StateVariableFilter::processLowpass(float in) {
    low_ += f_ * band_;
    float high = in - low_ - q_ * band_;
    band_ += f_ * high;
    low_ += f_ * band_;
    return low_;
}

float StateVariableFilter::processBandpass(float in) {
    low_ += f_ * band_;
    float high = in - low_ - q_ * band_;
    band_ += f_ * high;
    low_ += f_ * band_;
    return band_;
}

} // namespace zero
