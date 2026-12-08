// ZERO-OS — resonant 2-pole lowpass (Chamberlin/Zavalishin-style state
// variable filter), cheap and stable on ARMv6. Cutoff in Hz, resonance 0..1.
#pragma once

namespace zero {

class StateVariableFilter {
public:
    void setSampleRate(double sr);
    void setCutoff(float hz);
    void setResonance(float res); // 0..1
    void reset();

    float processLowpass(float in);
    // Band-pass output of the same SVF core (one call per sample, same as
    // processLowpass; the two outputs share state, so call only one per sample).
    float processBandpass(float in);

private:
    double sampleRate_ = 48000.0;
    float cutoff_ = 1000.0f;
    float resonance_ = 0.0f;
    float low_ = 0.0f, band_ = 0.0f;
    float f_ = 0.0f;   // frequency coefficient
    float q_ = 1.0f;   // damping
};

} // namespace zero
