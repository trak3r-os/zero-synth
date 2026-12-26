// ZERO-OS — zero-delay-feedback analog-style filters. Coefficients are set at
// control rate (one tan + one division) and interpolated per sample by the
// caller-visible `k*` ramps, so envelopes and LFOs sweep without zipper noise.
//
//   LadderFilter  4-pole transistor-ladder (24 dB/oct, self-oscillates),
//                 saturating input and feedback; LP24/LP12/BP12/HP24 taps.
//   DiodeLadder   acid-style coupled ladder: ~18 dB/oct, squelchy, bass kept.
//   SvfFilter     2-pole multimode (LP/BP/HP/notch), optionally driven.
//   OnePole       tone / HPF helper.
#pragma once

#include "dsp/fast_math.h"

#include <cstdint>

namespace zero::dsp {

enum class LadderMode : std::uint8_t { Lp24, Lp12, Bp12, Hp24 };

class LadderFilter {
public:
    void reset() { s_[0] = s_[1] = s_[2] = s_[3] = 0.0f; primed_ = false; }

    // Control rate. cutoff in Hz, resonance 0..1 (self-oscillation from ~0.9),
    // `samples` = distance to the next call (coefficients ramp over it).
    void set(float cutoffHz, float resonance, float invSr, float invSamples) {
        const float g = tanPi(clampf(cutoffHz, 16.0f, 20000.0f) * invSr);
        const float G = g / (1.0f + g);
        const float k = 4.5f * clampf(resonance, 0.0f, 1.0f);
        const float G2 = G * G;
        const float d = 1.0f / (1.0f + k * G2 * G2);
        if (!primed_) { G_.snap(G); k_.snap(k); d_.snap(d); primed_ = true; }
        else { G_.to(G, invSamples); k_.to(k, invSamples); d_.to(d, invSamples); }
    }

    float process(float in) { return tick(in), y4_; }

    float process(float in, LadderMode mode) {
        tick(in);
        return tap(mode);
    }

    // Audio-rate cutoff modulation: `ratio` multiplies the cutoff of the last
    // set() for this sample (two divisions; use only while modulated).
    float processFm(float in, float ratio, LadderMode mode = LadderMode::Lp24) {
        float G = G_.next();
        const float k = k_.next();
        d_.next();
        G *= ratio;
        G /= 1.0f - G_.value + G;
        const float G2 = G * G;
        core(in, G, k, 1.0f / (1.0f + k * G2 * G2));
        return tap(mode);
    }

private:
    float tap(LadderMode mode) const {
        switch (mode) {
        case LadderMode::Lp24: return y4_;
        case LadderMode::Lp12: return y2_;
        case LadderMode::Bp12: return 2.0f * (y1_ - 2.0f * y2_ + y3_) + 2.0f * (y2_ - y3_);
        case LadderMode::Hp24: return u_ - 4.0f * y1_ + 6.0f * y2_ - 4.0f * y3_ + y4_;
        }
        return y4_;
    }
    void tick(float in) {
        const float G = G_.next(), k = k_.next();
        core(in, G, k, d_.next());
    }
    void core(float in, float G, float k, float d) {
        const float H = 1.0f - G;
        // The feedback takes 1/(1+k) of the bass; most of it is given back here.
        const float comp = 1.0f + 0.55f * k;
        // Zero-delay feedback solved for the linear ladder, then the summing
        // node saturates: bounded for any input, resonance and modulation.
        const float S = H * (G * (G * (G * s_[0] + s_[1]) + s_[2]) + s_[3]);
        u_ = satCubic((in * comp - k * S) * d);
        float v = (u_ - s_[0]) * G;  y1_ = v + s_[0]; s_[0] = y1_ + v;
        v = (y1_ - s_[1]) * G;       y2_ = v + s_[1]; s_[1] = y2_ + v;
        v = (y2_ - s_[2]) * G;       y3_ = v + s_[2]; s_[2] = y3_ + v;
        v = (y3_ - s_[3]) * G;       y4_ = v + s_[3]; s_[3] = y4_ + v;
    }
    float s_[4] = {};
    float u_ = 0.0f, y1_ = 0.0f, y2_ = 0.0f, y3_ = 0.0f, y4_ = 0.0f;
    Ramp G_, k_, d_;
    bool primed_ = false;
};

// Acid filter: the diode ladder of the classic bass machines, solved without a
// feedback delay. Each stage also loads the previous one, which spreads the
// poles: a soft ~18 dB/oct slope near cutoff, a dull body and a resonance that
// needs a loop gain of 17 to oscillate and then squelches instead of booming.
// The feedback path is high-passed, so resonance never eats the bass. The
// summing node saturates (`kHead` above the signal, so the peak can grow and
// still stays bounded). Cutoff = resonant peak. Meant to run oversampled.
class DiodeLadder {
public:
    void reset() { s_[0] = s_[1] = s_[2] = s_[3] = lp_ = 0.0f; primed_ = false; }
    // Control rate; resonance 0..1, whistles on its own from about 0.95.
    void set(float cutoffHz, float resonance, float invSr, float invSamples) {
        // The loop turns 180 degrees at sqrt(2) times the pole frequency. The
        // feedback high-pass adds phase lead and loss at low cutoffs: retune
        // the poles and the loop gain so the peak stays on the cutoff.
        const float fc = clampf(cutoffHz, 20.0f, 18000.0f);
        const float x0 = clampf(kFeedbackHz / fc, 0.0f, 0.7f);
        const float fp = fc / (1.0f + 0.72f * x0 / (1.0f + 0.55f * x0));
        const float x = clampf(kFeedbackHz / fp, 0.0f, 0.8f);
        const float g = tanPi(fp * invSr * 0.70710678f);
        const float d = 1.0f + 2.0f * g;
        // Tridiagonal system, eliminated from the last stage back.
        const float a4 = 1.0f / d;
        const float a3 = 1.0f / (d - g * g * a4);
        const float a2 = 1.0f / (d - g * g * a3);
        const float a1 = 1.0f / (d - 2.0f * g * g * a2);
        const float r = clampf(resonance, 0.0f, 1.0f);
        const float shaped = r * (1.55f - 0.55f * r); // most of the travel is audible
        const float k = 18.2f * shaped * (1.0f + x * (1.35f + 0.55f * x));
        const float c1 = g * a1, c2 = g * a2, c3 = g * a3, c4 = g * a4;
        // Ramping the products (always below 1/2, one per stage) keeps every
        // point in between a passive network: safe for any cutoff jump.
        const float c[kCoefs] = {c1, c2, c3, c4, k, 1.0f / (1.0f + 2.0f * k * c1 * c2 * c3 * c4), 1.0f + 2.9f * shaped};
        hp_ = clampf(kTwoPi * kFeedbackHz * invSr, 0.0f, 0.5f);
        for (unsigned i = 0; i < kCoefs; ++i) {
            if (primed_) c_[i].to(c[i], invSamples);
            else c_[i].snap(c[i]);
        }
        primed_ = true;
    }
    float process(float in) {
        const float c1 = c_[0].next(), c2 = c_[1].next(), c3 = c_[2].next(), c4 = c_[3].next();
        const float k = c_[4].next(), d = c_[5].next();
        // Stage outputs as (known part) + (gain) * (previous stage).
        const float e4 = s_[3] * (1.0f - 2.0f * c4);
        const float e3 = s_[2] * (1.0f - c3 * (2.0f - c4)) + c3 * e4;
        const float e2 = s_[1] * (1.0f - c2 * (2.0f - c3)) + c2 * e3;
        const float e1 = s_[0] * (1.0f - 2.0f * c1 * (1.0f - c2)) + 2.0f * c1 * e2;
        const float known = e4 + c4 * (e3 + c3 * (e2 + c2 * e1));
        const float u = kHead * satCubic((in - k * (known - lp_)) * d * (1.0f / kHead));
        const float y1 = e1 + 2.0f * c1 * u;
        const float y2 = e2 + c2 * y1;
        const float y3 = e3 + c3 * y2;
        const float y4 = e4 + c4 * y3;
        s_[0] = y1 + y1 - s_[0];
        s_[1] = y2 + y2 - s_[1];
        s_[2] = y3 + y3 - s_[2];
        s_[3] = y4 + y4 - s_[3];
        lp_ += (y4 - lp_) * hp_;
        return y4 * c_[6].next();
    }

private:
    static constexpr unsigned kCoefs = 7;
    static constexpr float kHead = 6.5f;
    static constexpr float kFeedbackHz = 130.0f;
    float s_[4] = {};
    float lp_ = 0.0f, hp_ = 0.017f;
    Ramp c_[kCoefs];
    bool primed_ = false;
};

enum class SvfMode : std::uint8_t { Lp, Bp, Hp, Notch };

class SvfFilter {
public:
    void reset() { ic1_ = ic2_ = 0.0f; primed_ = false; }
    // resonance 0..1 (1 = very close to self-oscillation, still bounded).
    void set(float cutoffHz, float resonance, float invSr, float invSamples) {
        const float g = tanPi(clampf(cutoffHz, 16.0f, 20000.0f) * invSr);
        const float k = 2.0f - 1.96f * clampf(resonance, 0.0f, 1.0f);
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;
        if (!primed_) { a1_.snap(a1); a2_.snap(a2); a3_.snap(a3); k_.snap(k); primed_ = true; }
        else { a1_.to(a1, invSamples); a2_.to(a2, invSamples); a3_.to(a3, invSamples); k_.to(k, invSamples); }
    }
    void tick(float in) {
        const float a1 = a1_.next(), a2 = a2_.next(), a3 = a3_.next();
        k = k_.next();
        core(in, a1, a2, a3);
    }
    // Audio-rate cutoff modulation: `ratio` multiplies the cutoff of the last
    // set() for this sample (two divisions; use only while modulated).
    void tickFm(float in, float ratio) {
        const float b1 = a1_.next(), b2 = a2_.next();
        a3_.next();
        k = k_.next();
        const float g = clampf(b2 / b1 * ratio, 0.0f, 12.0f);
        const float a1 = 1.0f / (1.0f + g * (g + k));
        core(in, a1, g * a1, g * g * a1);
    }
    float process(float in, SvfMode mode) {
        tick(in);
        switch (mode) {
        case SvfMode::Lp: return lp;
        case SvfMode::Bp: return bp;
        case SvfMode::Hp: return x - k * bp - lp;
        case SvfMode::Notch: return x - k * bp;
        }
        return lp;
    }
    float lp = 0.0f, bp = 0.0f, x = 0.0f, k = 2.0f; // outputs of the last tick()

private:
    void core(float in, float a1, float a2, float a3) {
        const float v3 = in - ic2_;
        bp = a1 * ic1_ + a2 * v3;
        lp = ic2_ + a2 * ic1_ + a3 * v3;
        ic1_ = satState(2.0f * bp - ic1_);
        ic2_ = 2.0f * lp - ic2_;
        x = in;
    }
    // Resonance build-up saturates in the band-pass integrator, like an OTA:
    // transparent below 1, a soft ceiling above, so high Q cannot run away.
    static float satState(float v) {
        if (v > 1.0f) { const float o = v - 1.0f; return 1.0f + o / (1.0f + 0.5f * o); }
        if (v < -1.0f) { const float o = -v - 1.0f; return -1.0f - o / (1.0f + 0.5f * o); }
        return v;
    }
    float ic1_ = 0.0f, ic2_ = 0.0f;
    Ramp a1_, a2_, a3_, k_;
    bool primed_ = false;
};

struct OnePole {
    float z = 0.0f, a = 1.0f;
    void setHz(float hz, float invSr) { const float g = tanPi(clampf(hz, 1.0f, 20000.0f) * invSr); a = 2.0f * g / (1.0f + g); if (a > 1.0f) a = 1.0f; }
    void reset() { z = 0.0f; }
    float lp(float x) { return z += (x - z) * a; }
    float hp(float x) { z += (x - z) * a; return x - z; }
};

struct DcBlocker {
    float x1 = 0.0f, y1 = 0.0f, r = 0.9985f; // ~10 Hz at 44.1 kHz
    void setSampleRate(float sr) { r = 1.0f - kTwoPi * 10.0f / sr; }
    void reset() { x1 = y1 = 0.0f; }
    float process(float x) { y1 = x - x1 + r * y1; x1 = x; return y1; }
};

} // namespace zero::dsp
