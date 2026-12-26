// ZERO-OS — analog-style envelopes and LFO.
// AnalogEnv: RC-shaped ADSR (convex attack, exponential decay/release) that
// restarts from its current level, so retriggers and stolen voices never
// click. Rates are computed when a time changes, never per sample.
// Lfo: control-rate modulator with the usual shapes, S&H and fade-in.
#pragma once

#include "dsp/fast_math.h"

#include <cstdint>

namespace zero::dsp {

class AnalogEnv {
public:
    enum class Stage : std::uint8_t { Idle, Attack, Decay, Release };

    void setSampleRate(float sr) { sr_ = sr; setAdsr(a_, d_, s_, r_); }
    // Seconds / seconds / 0..1 / seconds. Cheap enough for control rate.
    void setAdsr(float a, float d, float s, float r) {
        a_ = a; d_ = d; s_ = clampf(s, 0.0f, 1.0f); r_ = r;
        ca_ = coef(a, 0.6f);  // aims above 1 for the convex analog attack
        cd_ = coef(d, 0.25f); // time constant such that `d` is ~ -35 dB
        cr_ = coef(r, 0.22f);
    }
    void noteOn() { stage_ = Stage::Attack; }           // from the current level
    void noteOff() { if (stage_ != Stage::Idle) stage_ = Stage::Release; }
    void reset() { stage_ = Stage::Idle; v_ = 0.0f; }
    bool active() const { return stage_ != Stage::Idle; }
    bool releasing() const { return stage_ == Stage::Release; }
    float value() const { return v_; }

    float next() {
        switch (stage_) {
        case Stage::Attack:
            v_ += (kAttackTarget - v_) * ca_;
            if (v_ >= 1.0f) { v_ = 1.0f; stage_ = Stage::Decay; }
            break;
        case Stage::Decay:
            v_ += (s_ - v_) * cd_;
            // A plucked sound that decayed to nothing frees its voice while the key is still down.
            if (s_ <= 0.0f && v_ < 1.0e-4f) { v_ = 0.0f; stage_ = Stage::Idle; }
            break;
        case Stage::Release:
            v_ += (-0.0005f - v_) * cr_;
            if (v_ <= 0.0f) { v_ = 0.0f; stage_ = Stage::Idle; }
            break;
        case Stage::Idle: break;
        }
        return v_;
    }

private:
    static constexpr float kAttackTarget = 1.25f;
    float coef(float seconds, float tcScale) const {
        const float n = seconds * tcScale * sr_;
        return n < 1.0f ? 1.0f : 1.0f - exp2Fast(-1.4426950f / n);
    }
    float sr_ = 44100.0f;
    float a_ = 0.005f, d_ = 0.3f, s_ = 0.7f, r_ = 0.2f;
    float ca_ = 1.0f, cd_ = 1.0f, cr_ = 1.0f;
    float v_ = 0.0f;
    Stage stage_ = Stage::Idle;
};

enum class LfoShape : std::uint8_t { Sine, Triangle, SawUp, SawDown, Square, SampleHold, SmoothRandom };

class Lfo { // call tick() once per control interval
public:
    void seed(std::uint32_t s) { rng_.seed(s); }
    void reset(std::uint32_t phase = 0) { phase_ = phase; hold_ = prev_ = 0.0f; fade_ = 1.0f; }
    void retrigger(std::uint32_t phase = 0) { phase_ = phase; hold_ = rng_.next(); }
    void startFade() { fade_ = 0.0f; }
    // `dt` = control interval in seconds; `fadeSec` = delay/fade-in time.
    float tick(float hz, float dt, LfoShape shape, float fadeSec = 0.0f) {
        const std::uint32_t before = phase_;
        phase_ += static_cast<std::uint32_t>(clampf(hz * dt, 0.0f, 0.49f) * 4294967296.0f);
        if (phase_ < before) { prev_ = hold_; hold_ = rng_.next(); }
        fade_ = fadeSec > 0.0f ? clampf(fade_ + dt / fadeSec, 0.0f, 1.0f) : 1.0f;
        const float s = static_cast<float>(static_cast<std::int32_t>(phase_ ^ 0x80000000u)) * (1.0f / 2147483648.0f);
        float v = 0.0f;
        switch (shape) {
        case LfoShape::Sine: v = sinPhase(phase_); break;
        case LfoShape::Triangle: v = triangleFrom(phase_ + 0x40000000u); break;
        case LfoShape::SawUp: v = s; break;
        case LfoShape::SawDown: v = -s; break;
        case LfoShape::Square: v = phase_ < 0x80000000u ? 1.0f : -1.0f; break;
        case LfoShape::SampleHold: v = hold_; break;
        case LfoShape::SmoothRandom: {
            const float t = 0.5f * (s + 1.0f);
            v = lerp(prev_, hold_, t * t * (3.0f - 2.0f * t));
            break;
        }
        }
        return v * fade_;
    }

private:
    static float triangleFrom(std::uint32_t p) {
        const float s = static_cast<float>(static_cast<std::int32_t>(p ^ 0x80000000u)) * (1.0f / 2147483648.0f);
        return 1.0f - 2.0f * (s < 0.0f ? -s : s);
    }
    std::uint32_t phase_ = 0;
    float hold_ = 0.0f, prev_ = 0.0f, fade_ = 1.0f;
    NoiseGen rng_;
};

} // namespace zero::dsp
