// ZERO-OS — audio-rate math without libm.
// On the Pi Zero (ARM1176, scalar VFP11) sin/pow/exp/tanh from libm cost
// hundreds of cycles each; calling them per voice and per sample is what used
// to exhaust the CPU. Everything here is a few multiplies, branch-light and
// has no tables, so it is also gentle with the 16 KB data cache.
// Accuracy is stated per function and checked in tests/test_va_dsp.cpp.
#pragma once

#include <cstdint>
#include <cstring>

namespace zero::dsp {

constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

// 2^x for x in [-126, 126] (clamped). Relative error < 1e-6 (0.002 cents).
inline float exp2Fast(float x) {
    x = clampf(x, -126.0f, 126.0f);
    std::int32_t i = static_cast<std::int32_t>(x);
    if (x < static_cast<float>(i)) --i; // floor
    const float f = x - static_cast<float>(i);
    const float p = 1.0f + f * (0.69315131f + f * (0.24016446f + f * (0.05579987f + f * (0.00901709f + f * 0.0018671f))));
    std::uint32_t bits;
    std::memcpy(&bits, &p, sizeof(bits));
    bits += static_cast<std::uint32_t>(i) << 23;
    float out;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

// Semitones -> frequency ratio.
inline float semisToRatio(float st) { return exp2Fast(st * (1.0f / 12.0f)); }
// MIDI note (fractional) -> Hz, A4 = 440.
inline float noteToHz(float note) { return 440.0f * exp2Fast((note - 69.0f) * (1.0f / 12.0f)); }
inline float dbToGain(float db) { return exp2Fast(db * 0.16609640474f); }

// sin(2*pi*t) for t in [-0.5, 0.5]. Error < 2e-6.
inline float sinTurnsBipolar(float t) {
    // Fold to a quarter wave (|t| <= 0.25), then an odd 7th-order polynomial.
    if (t > 0.25f) t = 0.5f - t;
    else if (t < -0.25f) t = -0.5f - t;
    const float t2 = t * t;
    return t * (6.28316405f + t2 * (-41.33714338f + t2 * (81.34080683f - t2 * 70.9938293f)));
}
// Same from a 32-bit phase accumulator (a full turn = 2^32).
inline float sinPhase(std::uint32_t phase) {
    return sinTurnsBipolar(static_cast<float>(static_cast<std::int32_t>(phase)) * (1.0f / 4294967296.0f));
}

// tan(pi*x) for x = fc/fs in [0, 0.45]. Error < 0.2 %. Control rate only
// (one division); used for the g coefficient of the TPT filters.
inline float tanPi(float x) {
    x = clampf(x, 0.0f, 0.45f);
    const float t2 = x * x;
    // sin/cos from polynomials on [0, 0.45] turns/2.
    const float s = x * (3.14159265f + t2 * (-5.16771278f + t2 * (2.55016404f + t2 * (-0.59926453f + t2 * 0.0821459f))));
    const float c = 1.0f + t2 * (-4.93480220f + t2 * (4.05871213f + t2 * (-1.33526277f + t2 * 0.23533063f)));
    return s / c;
}

// tanh-like saturator with a division: |error| < 0.03, exactly +-1 beyond +-3.
inline float tanhFast(float x) {
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
// Cheapest saturator (no division): unity slope at 0, flat +-1 at +-1.5.
inline float satCubic(float x) {
    if (x > 1.5f) return 1.0f;
    if (x < -1.5f) return -1.0f;
    return x - x * x * x * (4.0f / 27.0f);
}
// Output limiter: linear below 0.7, then a smooth knee that never passes 1.
inline float softLimit(float x) {
    const float a = x < 0.0f ? -x : x;
    if (a <= 0.7f) return x;
    const float o = (a - 0.7f) * (1.0f / 0.3f);
    const float y = 0.7f + 0.3f * (o / (1.0f + o));
    return x < 0.0f ? -y : y;
}

// 32-bit LCG noise: deterministic per instance (engines must not share state).
class NoiseGen {
public:
    void seed(std::uint32_t s) { state_ = s * 2654435761u + 12345u; }
    std::uint32_t nextU32() { return state_ = state_ * 1664525u + 1013904223u; }
    float next() { // white, [-1, 1)
        return static_cast<float>(static_cast<std::int32_t>(nextU32())) * (1.0f / 2147483648.0f);
    }

private:
    std::uint32_t state_ = 0x1234567u;
};

// Linear ramp towards a target set at control rate; click-free parameters at
// one addition per sample.
struct Ramp {
    float value = 0.0f, inc = 0.0f;
    void snap(float v) { value = v; inc = 0.0f; }
    void to(float target, float invSamples) { inc = (target - value) * invSamples; }
    float next() { return value += inc; }
};

} // namespace zero::dsp
