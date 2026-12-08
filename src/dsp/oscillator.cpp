#include "dsp/oscillator.h"

#include <cmath>

namespace zero {

double noteToFrequency(int note) {
    return 440.0 * std::pow(2.0, (note - 69) / 12.0);
}

void Oscillator::setFrequency(double freq) {
    if (freq < 0.0) freq = 0.0;
    if (freq > sampleRate_ * 0.49) freq = sampleRate_ * 0.49;
    freq_ = static_cast<float>(freq);
}

float Oscillator::polyBlep(float t, float inc) const {
    // Standard polyBLEP residual for a discontinuity at t=0.
    if (t < inc) {
        float x = t / inc;
        return x + x - x * x - 1.0f;
    }
    if (t > 1.0f - inc) {
        float x = (t - 1.0f) / inc;
        return x * x + x + x + 1.0f;
    }
    return 0.0f;
}

float Oscillator::processSample() {
    const float inc = freq_ / static_cast<float>(sampleRate_);
    float v;
    switch (waveform_) {
    case OscWaveform::Sine:
        // Sine is already band-limited; no correction needed.
        v = std::sin(2.0f * 3.14159265358979f * phase_);
        break;
    case OscWaveform::Saw: {
        // Naive ramp minus BLEP residual at the wrap discontinuity
        // (standard polyBLEP saw; output stays within [-1, 1]).
        v = 2.0f * phase_ - 1.0f;
        v -= polyBlep(phase_, inc);
        break;
    }
    case OscWaveform::Square: {
        // Naive pulse + BLEP at both edges (rising at 0, falling at pulseWidth).
        v = phase_ < pulseWidth_ ? 1.0f : -1.0f;
        v += polyBlep(phase_, inc);
        float tFall = phase_ - pulseWidth_;
        if (tFall < 0.0f) tFall += 1.0f;
        v -= polyBlep(tFall, inc);
        break;
    }
    case OscWaveform::Triangle:
        // Naive triangle. Aliasing at high notes is accepted for now;
        // a band-limited triangle can replace this later (see docs).
        v = phase_ < 0.5f ? phase_ * 4.0f - 1.0f : 3.0f - phase_ * 4.0f;
        break;
    }
    phase_ += inc;
    if (phase_ >= 1.0f) phase_ -= 1.0f;
    return v;
}

void Oscillator::process(float* out, unsigned int frames) {
    for (unsigned int i = 0; i < frames; ++i) out[i] = processSample();
}

} // namespace zero
