// ZERO-OS — decimators for oversampled (nonlinear) engine sections.
// Linear-phase half-band FIRs: every second tap is zero, so a stage costs one
// multiply per four taps and input pair. Coefficients are original equiripple
// designs. Works on blocks of any length; the history lives in the object.
#pragma once

#include "dsp/fast_math.h"

namespace zero::dsp {

// 4 * kHalf - 1 taps; kMaxOut = most output samples per call.
template <unsigned kHalf, unsigned kMaxOut>
class HalfBand {
public:
    void reset() {
        for (float& v : even_) v = 0.0f;
        for (float& v : odd_) v = 0.0f;
    }
    // in[0..2n) -> out[0..n); in-place is allowed.
    void process(const float* c, const float* in, float* out, unsigned n) {
        float e[kEven + kMaxOut], o[kOdd + kMaxOut];
        for (unsigned i = 0; i < kEven; ++i) e[i] = even_[i];
        for (unsigned i = 0; i < kOdd; ++i) o[i] = odd_[i];
        for (unsigned i = 0; i < n; ++i) { e[kEven + i] = in[2 * i]; o[kOdd + i] = in[2 * i + 1]; }
        for (unsigned k = 0; k < n; ++k) {
            const float* hi = o + k + kHalf;      // taps right of the centre
            const float* lo = o + k + kHalf - 1u; // and left of it
            float s = 0.5f * e[k];
            for (unsigned i = 0; i < kHalf; ++i) s += c[i] * (hi[i] + *(lo - i));
            out[k] = s;
        }
        for (unsigned i = 0; i < kEven; ++i) even_[i] = e[n + i];
        for (unsigned i = 0; i < kOdd; ++i) odd_[i] = o[n + i];
    }

private:
    static constexpr unsigned kEven = kHalf - 1u, kOdd = 2u * kHalf - 1u;
    float even_[kEven] = {}, odd_[kOdd] = {};
};

namespace detail {
constexpr float kHalfBandFirst[4] = {0.30537047f, -0.07232190f, 0.02056989f, -0.00373766f};
constexpr float kHalfBandLast[11] = {0.31666752f, -0.10126044f, 0.05586367f, -0.03510196f, 0.02290878f, -0.01493307f,
                                     0.00949265f, -0.00576583f, 0.00326775f, -0.00166745f, 0.00081080f};
} // namespace detail

// 2x -> 1x: flat within 0.01 dB to 18 kHz (at 44.1 kHz), images below -64 dB.
template <unsigned kMaxOut>
class Decimator2 {
public:
    void reset() { a_.reset(); }
    void process(const float* in, float* out, unsigned n) { a_.process(detail::kHalfBandLast, in, out, n); }

private:
    HalfBand<11, kMaxOut> a_;
};

// 4x -> 1x with the same specification.
template <unsigned kMaxOut>
class Decimator4 {
public:
    void reset() { a_.reset(); b_.reset(); }
    void process(float* in, float* out, unsigned n) { // in[0..4n) is overwritten
        a_.process(detail::kHalfBandFirst, in, in, 2u * n);
        b_.process(detail::kHalfBandLast, in, out, n);
    }

private:
    HalfBand<4, 2u * kMaxOut> a_;
    HalfBand<11, kMaxOut> b_;
};

} // namespace zero::dsp
