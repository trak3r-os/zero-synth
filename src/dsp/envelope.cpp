#include "dsp/envelope.h"

#include <algorithm>

namespace zero {

void AdsrEnvelope::recomputeRates() {
    incAttack_ = attack_ > 0.0f ? 1.0f / (attack_ * static_cast<float>(sampleRate_)) : 1.0f;
    incDecay_ = decay_ > 0.0f ? (1.0f - sustain_) / (decay_ * static_cast<float>(sampleRate_)) : 1.0f;
    incRelease_ = release_ > 0.0f ? 1.0f / (release_ * static_cast<float>(sampleRate_)) : 1.0f;
}

void AdsrEnvelope::setAttack(float s) { attack_ = std::max(0.0f, s); recomputeRates(); }
void AdsrEnvelope::setDecay(float s) { decay_ = std::max(0.0f, s); recomputeRates(); }
void AdsrEnvelope::setSustain(float l) { sustain_ = std::clamp(l, 0.0f, 1.0f); recomputeRates(); }
void AdsrEnvelope::setRelease(float s) { release_ = std::max(0.0f, s); recomputeRates(); }

void AdsrEnvelope::noteOn() {
    stage_ = EnvelopeStage::Attack;
    level_ = 0.0f;
}

void AdsrEnvelope::noteOff() {
    if (stage_ != EnvelopeStage::Idle) stage_ = EnvelopeStage::Release;
}

void AdsrEnvelope::reset() {
    stage_ = EnvelopeStage::Idle;
    level_ = 0.0f;
}

float AdsrEnvelope::process() {
    switch (stage_) {
    case EnvelopeStage::Idle:
        level_ = 0.0f;
        break;
    case EnvelopeStage::Attack:
        level_ += incAttack_;
        if (level_ >= 1.0f) {
            level_ = 1.0f;
            stage_ = EnvelopeStage::Decay;
        }
        break;
    case EnvelopeStage::Decay:
        level_ -= incDecay_;
        if (level_ <= sustain_) {
            level_ = sustain_;
            stage_ = EnvelopeStage::Sustain;
        }
        break;
    case EnvelopeStage::Sustain:
        level_ = sustain_;
        break;
    case EnvelopeStage::Release:
        level_ -= incRelease_;
        if (level_ <= 0.0f) {
            level_ = 0.0f;
            stage_ = EnvelopeStage::Idle;
        }
        break;
    }
    return level_;
}

} // namespace zero
