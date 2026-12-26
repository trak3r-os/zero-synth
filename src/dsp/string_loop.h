// ZERO-OS — a vibrating string: one delay loop with loss, stiffness and an
// optional buzzing bridge. Used for plucked, hammered and bowed voices.
//   tuning     the delay is shortened by the phase delay of the loss filter
//              and of the dispersion all-passes at the fundamental, so notes
//              are in tune (within ~1 cent) whatever the damping or stiffness
//   position   excitation enters at two points with opposite sign, which is
//              the comb of a string plucked there and keeps the loop free of DC
//   bridge     a buzzing bridge: all-passes whose coefficient changes sign with
//              their state. They only switch when they store no energy, so the
//              buzz moves energy up the spectrum but can never make any.
// Everything per sample is a handful of float multiplies; coefficients are set
// at control rate.
#pragma once

#include "dsp/fast_math.h"

#include <cstdint>
#include <cstring>

namespace zero::dsp {

// atan(t) for t >= 0. Error < 2e-5 rad.
inline float atanPos(float t) {
    const bool flip = t > 1.0f;
    if (flip) t = 1.0f / t;
    const float t2 = t * t;
    const float a = t * (0.9998660f + t2 * (-0.3302995f + t2 * (0.1801410f + t2 * (-0.0851330f + t2 * 0.0208351f))));
    return flip ? 0.5f * kPi - a : a;
}

class StringLoop {
public:
    static constexpr unsigned kSize = 2048, kMask = kSize - 1; // 21.6 Hz at 44.1 kHz

    void reset() {
        std::memset(line_, 0, sizeof(line_));
        lp_ = bridge_[0] = bridge_[1] = dc_ = 0.0f;
        for (float& z : ap_) z = 0.0f;
        wp_ = 0;
        primed_ = false;
    }

    // f = cycles per sample; cut = loss filter corner in harmonics of f;
    // t60 = extra broadband decay in samples; stiff 0..1 (dispersion);
    // buzz 0..1 (curved bridge); pos 0..1 (0.5 = the middle of the string).
    void set(float f, float cut, float t60, float stiff, float buzz, float pos, float invSamples) {
        const float w = kTwoPi * f, period = 1.0f / f;
        const float sn = sinTurnsBipolar(f), cs = sinTurnsBipolar(f < 0.25f ? f + 0.25f : 0.25f);
        const float g = tanPi(clampf(f * cut, 0.0f, 0.44f));
        g_ = 2.0f * g / (1.0f + g);
        if (g_ > 1.0f) g_ = 1.0f;
        // Phase delay of y += G (x - y) at the fundamental.
        const float q = 1.0f - g_;
        float delay = period - atanPos(q * sn / (1.0f - q * cs)) / w;
        // Dispersion: all-passes that hold back the low partials. Short strings
        // have no room for much of it.
        stages_ = stiff > 0.001f ? kStages : 0u;
        if (stages_ > 0) {
            const float room = clampf((period - 8.0f) * (1.0f / 60.0f), 0.0f, 1.0f);
            a_ = -0.80f * stiff * room;
            const float turn = 1.0f + 2.0f * atanPos(-a_ * sn / (1.0f + a_ * cs)) / w;
            delay -= turn * static_cast<float>(kStages);
        }
        buzz_ = 0.40f * buzz * clampf(period * (1.0f / 400.0f), 0.0f, 1.0f); // acts once per period
        if (buzz_ > 0.0f) // mean of the two states, and the lead of the DC filter
            delay += atanPos(kDc / w) / w - 2.0f * (1.0f + buzz_ * buzz_) / (1.0f - buzz_ * buzz_);
        gain_ = exp2Fast(-9.965784f * period / t60);
        delay = clampf(delay, 2.0f, static_cast<float>(kSize - 8));
        const std::int32_t to = static_cast<std::int32_t>(delay * 65536.0f);
        if (!primed_) { delay_ = to; step_ = 0; primed_ = true; }
        else step_ = static_cast<std::int32_t>(static_cast<float>(to - delay_) * invSamples);
        int d = static_cast<int>(pos * 0.5f * period);
        comb_ = d < 1 ? 1u : static_cast<unsigned>(d);
        tap_ = static_cast<unsigned>(delay * 0.37f) + 1u;
    }

    // Adds nothing: writes the string to y[] and a second pickup to z[].
    // x may be null (free vibration).
    void process(const float* x, float* y, float* z, unsigned n) {
        std::uint32_t wp = wp_;
        float lp = lp_, bz[2] = {bridge_[0], bridge_[1]}, dc = dc_;
        const float g = g_, gain = gain_, a = a_, buzz = buzz_;
        for (unsigned k = 0; k < n; ++k) {
            const std::int32_t d = delay_;
            delay_ += step_;
            const std::uint32_t i = wp + static_cast<std::uint32_t>(d >> 16);
            const float f = static_cast<float>(d & 0xFFFF) * (1.0f / 65536.0f);
            const float xm1 = line_[(i - 1u) & kMask], x0 = line_[i & kMask], x1 = line_[(i + 1u) & kMask], x2 = line_[(i + 2u) & kMask];
            const float c = (x1 - xm1) * 0.5f, v = x0 - x1, w = c + v, h = w + v + (x2 - x0) * 0.5f;
            float s = (((h * f) - (w + h)) * f + c) * f + x0;
            if (buzz > 0.0f) {
                for (float& q : bz) {
                    const float e = q > 0.0f ? buzz : -buzz, o = e * s + q;
                    q = s - e * o;
                    s = o;
                }
                dc += (s - dc) * kDc; // the buzz is one-sided: keep its offset out of the loop
                s -= dc;
            }
            for (unsigned j = 0; j < stages_; ++j) {
                const float o = a * s + ap_[j];
                ap_[j] = s - a * o;
                s = o;
            }
            lp += (s - lp) * g;
            s = lp * gain;
            y[k] = s;
            z[k] = line_[(wp + tap_) & kMask];
            if (x) {
                s += x[k];
                line_[(wp + comb_) & kMask] -= x[k];
            }
            line_[wp & kMask] = s;
            --wp;
        }
        wp_ = wp;
        lp_ = lp;
        bridge_[0] = bz[0];
        bridge_[1] = bz[1];
        dc_ = dc;
    }

private:
    static constexpr unsigned kStages = 3;
    static constexpr float kDc = 0.0008f; // 5.6 Hz
    float line_[kSize] = {};
    std::uint32_t wp_ = 0;
    std::int32_t delay_ = 1 << 20, step_ = 0; // 16.16
    float g_ = 1.0f, gain_ = 0.0f, a_ = 0.0f, buzz_ = 0.0f, lp_ = 0.0f, bridge_[2] = {}, dc_ = 0.0f;
    float ap_[kStages] = {};
    unsigned stages_ = 0, comb_ = 1, tap_ = 1;
    bool primed_ = false;
};

} // namespace zero::dsp
