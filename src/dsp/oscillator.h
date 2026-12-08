// ZERO-OS — DSP oscillators. PolyBLEP anti-aliasing keeps them usable on
// ARMv6 without excessive CPU. Phase is kept in [0,1).
#pragma once

#include <cstdint>

namespace zero {

enum class OscWaveform : std::uint8_t { Sine, Triangle, Saw, Square };

class Oscillator {
public:
    void setSampleRate(double sampleRate) { sampleRate_ = sampleRate; }
    void setFrequency(double freq);
    void setWaveform(OscWaveform w) { waveform_ = w; }
    void setPulseWidth(float pw) { pulseWidth_ = pw < 0.01f ? 0.01f : (pw > 0.99f ? 0.99f : pw); }
    void reset() { phase_ = 0.0f; }

    // Render `frames` samples into `out` (mono). Advances phase.
    void process(float* out, unsigned int frames);

    // Render a single sample (used when per-sample modulation is needed).
    float processSample();

    float phase() const { return phase_; }
    float frequency() const { return freq_; }

private:
    float value(float ph) const;
    float polyBlep(float ph, float inc) const;

    double sampleRate_ = 48000.0;
    OscWaveform waveform_ = OscWaveform::Sine;
    float phase_ = 0.0f;
    float freq_ = 440.0f;
    float pulseWidth_ = 0.5f;
};

// Note number (MIDI) to frequency, A4 = 440 Hz.
double noteToFrequency(int note);

} // namespace zero
