// ZERO-OS — ADSR envelope, per-voice, control-rate friendly.
// All times in seconds, levels normalized 0..1.
#pragma once

#include <cstdint>

namespace zero {

enum class EnvelopeStage : std::uint8_t { Idle, Attack, Decay, Sustain, Release };

class AdsrEnvelope {
public:
    void setSampleRate(double sr) { sampleRate_ = sr; }
    void setAttack(float seconds);
    void setDecay(float seconds);
    void setSustain(float level);   // 0..1
    void setRelease(float seconds);

    void noteOn();   // (re)start from zero
    void noteOff();  // enter release from current level
    void reset();

    // Advance one sample; returns current output 0..1.
    float process();

    EnvelopeStage stage() const { return stage_; }
    bool active() const { return stage_ != EnvelopeStage::Idle; }
    float level() const { return level_; }

private:
    double sampleRate_ = 48000.0;
    float attack_ = 0.01f, decay_ = 0.1f, sustain_ = 0.8f, release_ = 0.2f;
    EnvelopeStage stage_ = EnvelopeStage::Idle;
    float level_ = 0.0f;
    float incAttack_ = 0.0f, incDecay_ = 0.0f, incRelease_ = 0.0f;
    void recomputeRates();
};

} // namespace zero
