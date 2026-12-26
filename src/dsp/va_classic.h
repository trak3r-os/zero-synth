// ZERO-OS — building blocks of the classic American analog voices
// (ladder_mono, oracle, gfunk). Header-only, no libm per sample, no tables.
//
//   ClassicOsc        saw / pulse / triangle / sine mix from one phase, with
//                     band-limited hard sync and optional audio-rate FM.
//   PinkNoise         -3 dB/oct noise from three one-poles.
//   HalfbandDecimator 2x -> 1x, polyphase all-pass, four multiplies.
//   TransistorLadder  24 dB ladder with a saturating pair in every stage; made
//                     for 2x oversampled mono voices. Poly voices use the
//                     cheaper dsp::LadderFilter.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_osc.h"

#include <cstdint>
#include <cstring>

namespace zero::dsp {

// 2^x for audio-rate modulation, |x| < 100: cubic, error 1e-4 (0.2 cents).
inline float exp2Mod(float x) {
    const std::int32_t i = static_cast<std::int32_t>(x + 128.0f) - 128; // floor
    const float f = x - static_cast<float>(i);
    const float p = 1.0f + f * (0.6954244f + f * (0.2263077f + f * 0.0782679f));
    std::uint32_t bits;
    std::memcpy(&bits, &p, sizeof(bits));
    bits += static_cast<std::uint32_t>(i) << 23;
    float out;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

struct ClassicOsc {
    std::uint32_t phase = 0;
    std::uint32_t width = 0x80000000u;
    PhaseInc f;

    void setWaves(float s, float p, float t, float sn = 0.0f) {
        ramp_ = s + p; // a pulse is the difference of two saws
        pulse_ = p; tri_ = t; sine_ = sn;
        // Integer flags: a float compare per wave and sample stalls the VFP11.
        use_ = (ramp_ != 0.0f ? kRamp : 0u) | (p != 0.0f ? kPulse : 0u) | (t != 0.0f ? kTri : 0u) | (sn != 0.0f ? kSine : 0u);
    }

    // One sample at the control-rate pitch; advances the phase.
    float next() { return step(f); }
    // Audio-rate pitch modulation: `ratio` multiplies the frequency.
    float nextFm(float ratio) { return step(scaled(ratio)); }

    // Hard sync to a master that has not advanced yet in this sample. When the
    // master wraps before the next sample, both sides of the reset step get a
    // polyBLEP scaled to the real step height, so sync sweeps stay clean.
    float nextSync(std::uint32_t masterPhase, const PhaseInc& master) { return stepSync(f, masterPhase, master); }
    float nextSyncFm(float ratio, std::uint32_t masterPhase, const PhaseInc& master) {
        return stepSync(scaled(ratio), masterPhase, master);
    }

    // Mean of 2^(octaves * this wave) over one cycle. Exponential FM raises the
    // average frequency by exactly this factor (4 semitones and more at high
    // depths); divide by it and the modulated oscillator stays in tune.
    // Two pieces split at the pulse edge; 16 evaluations, control rate only.
    float meanRatio(float octaves) const {
        const float w = static_cast<float>(width) * (1.0f / 4294967296.0f);
        float sum = 0.0f;
        for (int i = 0; i < 8; ++i) {
            const float at = (static_cast<float>(i) + 0.5f) * 0.125f;
            const auto phaseOf = [](float x) { return static_cast<std::uint32_t>(x * 4294967040.0f); };
            sum += w * exp2Mod(octaves * naive(phaseOf(w * at))) + (1.0f - w) * exp2Mod(octaves * naive(phaseOf(w + (1.0f - w) * at)));
        }
        return 0.125f * sum;
    }

    PhaseInc scaled(float ratio) const {
        PhaseInc m;
        const float i = clampf(static_cast<float>(f.inc) * ratio, 16.0f, 1.9e9f); // below 0.45 fs
        m.inc = static_cast<std::uint32_t>(i);
        m.rinc = 1.0f / i;
        return m;
    }

private:
    static constexpr unsigned kRamp = 1u, kPulse = 2u, kTri = 4u, kSine = 8u;

    float naive(std::uint32_t p) const {
        float v = 0.0f;
        if (use_ & kRamp) v = ramp_ * rawSaw(p);
        if (use_ & kPulse) v -= pulse_ * rawSaw(p - width);
        if (use_ & kTri) v += tri_ * triangle(p);
        if (use_ & kSine) v += sine_ * sinPhase(p);
        return v;
    }
    float corr(std::uint32_t p, const PhaseInc& m) const {
        float v = 0.0f;
        if (use_ & kRamp) v = -ramp_ * blepResidual(p, m.inc, m.rinc);
        if (use_ & kPulse) v += pulse_ * blepResidual(p - width, m.inc, m.rinc);
        return v;
    }
    float step(const PhaseInc& m) {
        float v = naive(phase);
        if (use_ & (kRamp | kPulse)) v += corr(phase, m);
        phase += m.inc;
        return v;
    }
    float stepSync(const PhaseInc& m, std::uint32_t masterPhase, const PhaseInc& master) {
        float v = naive(phase);
        if (fresh_) { v += carry_; fresh_ = false; } // the reset edge replaces the natural one
        else v += corr(phase, m);
        const std::uint32_t toWrap = 0u - masterPhase;
        if (toWrap != 0u && toWrap <= master.inc) {
            const float d = static_cast<float>(toWrap) * master.rinc; // samples until the reset, 0..1
            const std::uint32_t atEdge = phase + static_cast<std::uint32_t>(d * static_cast<float>(m.inc));
            const float h = 0.5f * (naive(0u) - naive(atEdge));
            const float e = 1.0f - d;
            v += h * e * e;
            carry_ = -h * d * d;
            phase = static_cast<std::uint32_t>(e * static_cast<float>(m.inc));
            fresh_ = true;
        } else {
            phase += m.inc;
        }
        return v;
    }
    float ramp_ = 1.0f, pulse_ = 0.0f, tri_ = 0.0f, sine_ = 0.0f; // wave gains
    unsigned use_ = kRamp;
    float carry_ = 0.0f;
    bool fresh_ = false;
};

class PinkNoise {
public:
    float process(float white) {
        a_ = 0.99765f * a_ + white * 0.0990460f;
        b_ = 0.96300f * b_ + white * 0.2965164f;
        c_ = 0.57000f * c_ + white * 1.0526913f;
        return (a_ + b_ + c_ + white * 0.1848f) * 0.22f;
    }
    void reset() { a_ = b_ = c_ = 0.0f; }

private:
    float a_ = 0.0f, b_ = 0.0f, c_ = 0.0f;
};

// Stop band -69 dB from 0.30 of the doubled rate (26.5 kHz at 44.1 kHz out),
// flat below 17 kHz. Two all-pass sections per phase, all at the output rate.
class HalfbandDecimator {
public:
    void reset() { for (float& v : x_) v = 0.0f; for (float& v : y_) v = 0.0f; }
    // Two consecutive samples of the doubled rate, oldest first.
    float process(float first, float second) {
        const float a = section(1, 0.5439851f, section(0, 0.0793665f, second));
        const float b = section(3, 0.8337877f, section(2, 0.2825606f, first));
        return 0.5f * (a + b);
    }

private:
    float section(unsigned i, float c, float in) {
        const float out = c * (in - y_[i]) + x_[i];
        x_[i] = in;
        y_[i] = out;
        return out;
    }
    float x_[4] = {}, y_[4] = {};
};

// Four one-pole stages, each driven by a saturating differential pair:
//   dy/dt = wc * (T(x) - T(y)),  T(v) ~ tanh(v)
// integrated with the trapezoidal rule. The pairs are linearised around the
// previous state (T(v) ~ gain(v0) * v), which makes the zero-delay feedback
// loop a linear chain with one closed-form solution per sample: no iteration,
// no unit delay in the loop, and the resonance compresses stage by stage as it
// grows, so it sings instead of clipping.
class TransistorLadder {
public:
    void reset() { s_[0] = s_[1] = s_[2] = s_[3] = 0.0f; y_[0] = y_[1] = y_[2] = y_[3] = 0.0f; }

    // Thermal noise starts the oscillation of a real ladder; after a reset this
    // small offset does it at once (inaudible: it decays when not oscillating).
    void excite() { s_[0] = 0.03f; s_[2] = -0.03f; }

    // One sample at the oversampled rate. f = tanPi(cutoff / rate),
    // k = feedback (oscillates from 4).
    void tick(float in, float f, float k) {
        // T(v) ~ v * n / d with d = 27 + 9 v^2, n = 27 + v^2 (rational tanh). For
        // stage i, r = 1 / (d + f n) gives both 1/(1 + f gain) and gain/(1 + f gain):
        // one division per stage.
        const float u0 = in - k * y_[3], a0 = u0 * u0;
        const float t0 = (27.0f + a0) / (27.0f + 9.0f * a0);
        float g[4], h[4];
        for (unsigned i = 0; i < 4; ++i) {
            const float a = s_[i] * s_[i];
            const float n = 27.0f + a, d = 27.0f + 9.0f * a;
            const float r = 1.0f / (d + f * n);
            g[i] = d * r;
            h[i] = f * n * r;
        }
        // y4 = a + b * (in - k * y4), then forward through the chain. e = f T(y).
        const float a = g[3] * (s_[3] + h[2] * (s_[2] + h[1] * (s_[1] + h[0] * s_[0])));
        const float ft = f * t0;
        const float b = g[3] * h[2] * h[1] * h[0] * ft;
        float e = ft * (in - k * (a + b * in) / (1.0f + b * k));
        for (unsigned i = 0; i < 4; ++i) {
            const float x = s_[i] + e;
            y_[i] = g[i] * x;
            e = h[i] * x;
            s_[i] = y_[i] + y_[i] - s_[i];
        }
    }
    float pole(unsigned n) const { return y_[n]; } // 0..3 = 6, 12, 18, 24 dB/oct

private:
    float s_[4] = {}, y_[4] = {};
};

} // namespace zero::dsp
