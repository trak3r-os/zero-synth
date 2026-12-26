// ZERO-OS — waveshaping stage with 2x oversampling.
// A hard curve on an open filter folds harmonics back as inharmonic grit; one
// octave of headroom around the curve removes the part of it that hurts. The
// up/down filters are a pair of all-pass chains (6 multiplies per sample in
// total, -48 dB above 0.58 fs), so the stage stays cheap enough per voice.
//
// Curves take a driven signal and stay inside about +-1. Diode and Rectify are
// asymmetric: they create even harmonics and DC, removed by the stage itself.
#pragma once

#include "dsp/fast_math.h"

#include <cstdint>

namespace zero::dsp {

enum class ShaperCurve : std::uint8_t { Soft, Hard, Diode, Fold, Rectify, Crush };

struct AllPass1 { // y = a * (x - y1) + x1, one per polyphase section
    float x1 = 0.0f, y1 = 0.0f;
    float process(float x, float a) {
        const float y = a * (x - y1) + x1;
        x1 = x;
        y1 = y;
        return y;
    }
    void reset() { x1 = y1 = 0.0f; }
};

// tanh without a division: |error| < 0.013, exactly +-1 with zero slope beyond
// +-2.6, so the clamp adds no corner.
inline float shapeSoft(float x) {
    x = clampf(x, -2.6f, 2.6f);
    const float x2 = x * x;
    return x * (1.0f + x2 * (-0.281483114f + x2 * (0.0588428246f + x2 * (-0.00627583661f + x2 * 0.000257232133f))));
}
inline float shapeHard(float x) { return clampf(x, -1.0f, 1.0f); }
// One side conducts early: a third of the swing on the negative half. The
// stage also biases its input, so the duty cycle stays lopsided (and the even
// harmonics stay) when both sides clip.
inline float shapeDiode(float x) {
    if (x > 0.0f) return satCubic(x * 0.9f);
    x *= -2.2f;
    return -0.38f * satCubic(x);
}
// Sine folder: unity slope below the first fold, then wraps on itself.
inline float shapeFold(float x) {
    float t = x * 0.25f; // one full fold per 4 units
    t -= static_cast<float>(static_cast<std::int32_t>(t + (t < 0.0f ? -0.5f : 0.5f)));
    return sinTurnsBipolar(t) * (1.0f / 1.2f);
}
// Full-wave rectifier after a soft clip, keeping some of the original pitch.
inline float shapeRectify(float x) {
    const float s = satCubic(x);
    return 1.5f * (s < 0.0f ? -s : s) - 0.45f * s - 0.55f;
}

class ShaperStage {
public:
    void reset() {
        for (auto& a : up_) a.reset();
        for (auto& a : down_) a.reset();
        dcX_ = dcY_ = held_ = 0.0f;
        count_ = 0.0f;
        primed_ = false;
    }

    // Control rate. heat 0..1; the output level stays roughly constant (a few
    // dB louder when hot) so the knob changes the tone, not the mix.
    void set(ShaperCurve curve, float heat, float invSr, float invSamples) {
        const float h = heat < 1.0e-4f ? 0.0f : clampf(heat, 0.0f, 1.0f); // a smoothed knob never quite reaches 0
        const float g = 1.0f + h * (3.0f + 21.0f * h * h);
        const float wet = clampf(h * 12.0f, 0.0f, 1.0f);
        float comp = 1.0f / (1.0f + 2.2f * h);
        float drive = g, bias = 0.0f;
        switch (curve) {
        case ShaperCurve::Soft: break;
        case ShaperCurve::Hard: comp *= 0.92f; break;
        case ShaperCurve::Diode: comp *= 1.35f; bias = 0.11f; break;
        case ShaperCurve::Fold: drive = 1.0f + 9.0f * h * (0.4f + 0.6f * h); comp = 0.85f / (1.0f + 0.5f * h); break; // stays in the musical fold range
        case ShaperCurve::Rectify: comp = 1.0f / (1.0f + 1.0f * h); break;
        case ShaperCurve::Crush:
            drive = 1.0f + 2.0f * h;
            comp = 1.0f / (1.0f + 1.4f * h);
            levels_ = exp2Fast(5.5f - 5.3f * h);             // 45 steps down to 1 (three values)
            invLevels_ = 1.0f / levels_;
            rate_ = exp2Fast(-5.0f * h * h);                 // sample-and-hold rate, 1 = every sample
            break;
        }
        dcR_ = 1.0f - kTwoPi * 14.0f * invSr;
        bias_ = bias;
        if (!primed_) dcX_ = bias > 0.0f ? shapeDiode(bias * drive) : 0.0f; // start settled: no thump
        if (!primed_ || curve != curve_) { drive_.snap(drive); comp_.snap(comp); wet_.snap(wet); primed_ = true; }
        else {
            drive_.to(drive, invSamples);
            comp_.to(comp, invSamples);
            if (wet == 0.0f && wet_.value < 1.0e-5f) wet_.snap(0.0f); // bypassed() from here on
            else wet_.to(wet, invSamples);
        }
        curve_ = curve;
    }
    bool bypassed() const { return wet_.value <= 0.0f && wet_.inc <= 0.0f; }

    void process(float* x, unsigned n) {
        if (bypassed()) return;
        switch (curve_) {
        case ShaperCurve::Soft: run(x, n, [](float v) { return shapeSoft(v); }); break;
        case ShaperCurve::Hard: run(x, n, [](float v) { return shapeHard(v); }); break;
        case ShaperCurve::Diode: run(x, n, [](float v) { return shapeDiode(v); }); break;
        case ShaperCurve::Fold: run(x, n, [](float v) { return shapeFold(v); }); break;
        case ShaperCurve::Rectify: run(x, n, [](float v) { return shapeRectify(v); }); break;
        case ShaperCurve::Crush: crush(x, n); break;
        }
    }

private:
    // Two-path half-band: even samples through sections 0 and 2, odd ones
    // through section 1. Coefficients from our own minimax fit.
    static constexpr float kA0 = 0.146204f, kA1 = 0.467822f, kA2 = 0.814203f;

    template <typename Curve>
    void run(float* x, unsigned n, Curve curve) {
        // Local copies: the compiler cannot keep members in registers across
        // the writes to x[].
        AllPass1 u0 = up_[0], u1 = up_[1], u2 = up_[2], d0 = down_[0], d1 = down_[1], d2 = down_[2];
        Ramp drive = drive_, comp = comp_, wet = wet_;
        const float r = dcR_, bias = bias_;
        float dx = dcX_, dy = dcY_;
        for (unsigned i = 0; i < n; ++i) {
            const float in = x[i];
            const float v = (in + bias) * drive.next();
            const float a = curve(u1.process(u0.process(v, kA0), kA2));
            const float b = curve(u2.process(v, kA1));
            const float y = 0.5f * (d2.process(a, kA1) + d1.process(d0.process(b, kA0), kA2));
            dy = y - dx + r * dy; // every curve passes the DC blocker: same phase on all of them
            dx = y;
            x[i] = in + (dy * comp.next() - in) * wet.next();
        }
        up_[0] = u0; up_[1] = u1; up_[2] = u2;
        down_[0] = d0; down_[1] = d1; down_[2] = d2;
        drive_ = drive; comp_ = comp; wet_ = wet;
        dcX_ = dx;
        dcY_ = dy;
    }

    // Bit and rate reduction: its aliasing is the effect, so no oversampling.
    void crush(float* x, unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            const float in = x[i];
            const float d = drive_.next(), c = comp_.next(), w = wet_.next();
            count_ += rate_;
            if (count_ >= 1.0f) {
                count_ -= 1.0f;
                const float v = clampf(in * d, -1.0f, 1.0f) * levels_;
                held_ = static_cast<float>(static_cast<std::int32_t>(v + (v < 0.0f ? -0.5f : 0.5f))) * invLevels_;
            }
            x[i] = in + (held_ * c - in) * w;
        }
    }

    AllPass1 up_[3], down_[3];
    Ramp drive_, comp_, wet_;
    float dcX_ = 0.0f, dcY_ = 0.0f, dcR_ = 0.998f, bias_ = 0.0f;
    float held_ = 0.0f, count_ = 0.0f, levels_ = 64.0f, invLevels_ = 1.0f / 64.0f, rate_ = 1.0f;
    ShaperCurve curve_ = ShaperCurve::Soft;
    bool primed_ = false;
};

} // namespace zero::dsp
