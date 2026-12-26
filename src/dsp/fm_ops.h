// ZERO-OS — phase-modulation operators shared by the sine, FM and complex
// oscillator engines. Phases are 32-bit integers (a full turn = 2^32), so they
// wrap for free and a modulation input is one float -> int conversion and one
// integer add. No tables, no libm.
#pragma once

#include "dsp/analog_env.h"
#include "dsp/fast_math.h"

#include <cstdint>

namespace zero::dsp {

// sin(2*pi*p/2^32). Same polynomial as sinPhase(), but the quarter-wave fold
// is integer arithmetic: float compares stall the VFP11 pipeline.
inline float sinTurn32(std::uint32_t p) {
    const std::uint32_t m = static_cast<std::uint32_t>(static_cast<std::int32_t>(p ^ (p << 1)) >> 31); // all ones in [1/4, 3/4)
    const float t = static_cast<float>(static_cast<std::int32_t>((p ^ m) + (m & 0x80000001u))) * (1.0f / 4294967296.0f);
    const float t2 = t * t;
    return t * (6.28316405f + t2 * (-41.33714338f + t2 * (81.34080683f - t2 * 70.9938293f)));
}
// Four at once, written stage by stage: one polynomial alone spends most of its
// time waiting for the 8-cycle VFP11 multiply-adds, four interleaved ones keep
// the pipeline busy.
inline void sinTurn32x4(const std::uint32_t* p, float* s) {
    const auto fold = [](std::uint32_t q) {
        const std::uint32_t m = static_cast<std::uint32_t>(static_cast<std::int32_t>(q ^ (q << 1)) >> 31);
        return static_cast<float>(static_cast<std::int32_t>((q ^ m) + (m & 0x80000001u)));
    };
    constexpr float k = 1.0f / 4294967296.0f;
    float a = fold(p[0]), b = fold(p[1]), c = fold(p[2]), d = fold(p[3]);
    a *= k; b *= k; c *= k; d *= k;
    const float a2 = a * a, b2 = b * b, c2 = c * c, d2 = d * d;
    float ya = 81.34080683f - a2 * 70.9938293f, yb = 81.34080683f - b2 * 70.9938293f;
    float yc = 81.34080683f - c2 * 70.9938293f, yd = 81.34080683f - d2 * 70.9938293f;
    ya = -41.33714338f + a2 * ya; yb = -41.33714338f + b2 * yb;
    yc = -41.33714338f + c2 * yc; yd = -41.33714338f + d2 * yd;
    ya = 6.28316405f + a2 * ya; yb = 6.28316405f + b2 * yb;
    yc = 6.28316405f + c2 * yc; yd = 6.28316405f + d2 * yd;
    s[0] = a * ya; s[1] = b * yb; s[2] = c * yc; s[3] = d * yd;
}
// Triangle with the phase of a sine: 0 at 0, +1 at a quarter turn.
inline float triTurn32(std::uint32_t p) {
    const std::uint32_t m = static_cast<std::uint32_t>(static_cast<std::int32_t>(p ^ (p << 1)) >> 31);
    return static_cast<float>(static_cast<std::int32_t>((p ^ m) + (m & 0x80000001u))) * (1.0f / 1073741824.0f);
}

// Turns (|t| < 128) -> phase offset.
inline std::uint32_t turnsToPhase(float t) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(t * 16777216.0f)) << 8;
}

// Operator waveforms. All are shapes of the sine value, so they cost one or
// two operations and keep its smooth zero crossings where possible.
enum class OpWave : std::uint8_t { Sine, Round, Half, Full, Square, Peak };

template <OpWave W>
inline float opShape(float s) {
    if constexpr (W == OpWave::Round) return s * (s < 0.0f ? -s : s);              // s|s|: odd harmonics, mellow
    else if constexpr (W == OpWave::Half) return s > 0.0f ? 1.6f * s - 0.5f : -0.5f;  // half wave: even harmonics
    else if constexpr (W == OpWave::Full) return 2.0f * (s < 0.0f ? -s : s) - 1.27f;  // rectified: octave up
    else if constexpr (W == OpWave::Square) return satCubic(4.0f * s);             // soft square
    else if constexpr (W == OpWave::Peak) { const float q = s * s; return s * q * q; } // s^5: narrow, nasal
    else return s;
}

// One operator over n samples: out[i] = amp * wave(phase + mod[i]). `mod` is in
// turns or null. Advances phase and the amplitude ramp.
template <OpWave W>
inline void opRunT(float* out, const float* mod, std::uint32_t& phase, std::uint32_t inc, Ramp& amp, unsigned n) {
    std::uint32_t p = phase;
    float a = amp.value;
    const float da = amp.inc;
    unsigned i = 0;
    for (; i + 4 <= n; i += 4) {
        std::uint32_t q[4] = {p, p + inc, p + 2u * inc, p + 3u * inc};
        if (mod) {
            q[0] += turnsToPhase(mod[i]);
            q[1] += turnsToPhase(mod[i + 1]);
            q[2] += turnsToPhase(mod[i + 2]);
            q[3] += turnsToPhase(mod[i + 3]);
        }
        float s[4];
        sinTurn32x4(q, s);
        out[i] = (a + da) * opShape<W>(s[0]);
        out[i + 1] = (a + 2.0f * da) * opShape<W>(s[1]);
        out[i + 2] = (a + 3.0f * da) * opShape<W>(s[2]);
        a += 4.0f * da;
        out[i + 3] = a * opShape<W>(s[3]);
        p += 4u * inc;
    }
    for (; i < n; ++i) {
        a += da;
        out[i] = a * opShape<W>(sinTurn32(mod ? p + turnsToPhase(mod[i]) : p));
        p += inc;
    }
    phase = p;
    amp.value = a;
}

// Steady sine over a few samples from the second-difference recurrence (one
// multiply and two adds per sample). Restarted from the exact phase on every
// tick, so rounding cannot accumulate; exact to ~1e-6 over 16 samples.
struct Partial {
    float g = 0.0f, dg = 0.0f, y = 0.0f, d = 0.0f, k = 0.0f;
    void start(std::uint32_t phase, std::uint32_t inc, float gain, float gainInc) {
        const float h = 2.0f * sinTurn32(inc >> 1);
        g = gain; dg = gainInc; k = h * h;
        y = sinTurn32(phase);
        d = h * sinTurn32(phase - (inc >> 1) + 0x40000000u); // y[0] - y[-1]
    }
};
// Adds two partials to out; interleaving the pair hides the VFP11 latencies.
inline void addPartials(float* out, Partial a, Partial b, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        a.g += a.dg;
        b.g += b.dg;
        a.d -= a.k * a.y;
        b.d -= b.k * b.y;
        out[i] += a.g * a.y + b.g * b.y;
        a.y += a.d;
        b.y += b.d;
    }
}
inline void addPartial(float* out, Partial a, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        a.g += a.dg;
        a.d -= a.k * a.y;
        out[i] += a.g * a.y;
        a.y += a.d;
    }
}

// Same with self-feedback: the mean of the last two outputs (which stops the
// period-2 hunting of a one-sample loop) times `fb` turns.
template <OpWave W>
inline void opFeedbackT(float* out, const float* mod, std::uint32_t& phase, std::uint32_t inc, Ramp& amp, Ramp& fb,
                        float (&hist)[2], unsigned n) {
    std::uint32_t p = phase;
    float a = amp.value, f = fb.value, y0 = hist[0], y1 = hist[1];
    for (unsigned i = 0; i < n; ++i) {
        a += amp.inc;
        f += fb.inc;
        const float m = f * (y0 + y1) + (mod ? mod[i] : 0.0f);
        const float y = opShape<W>(sinTurn32(p + turnsToPhase(m)));
        out[i] = a * y;
        y0 = y1;
        y1 = y;
        p += inc;
    }
    hist[0] = y0;
    hist[1] = y1;
    phase = p;
    amp.value = a;
    fb.value = f;
}

inline void opRun(OpWave w, float* out, const float* mod, std::uint32_t& phase, std::uint32_t inc, Ramp& amp, unsigned n) {
    switch (w) {
    case OpWave::Sine: opRunT<OpWave::Sine>(out, mod, phase, inc, amp, n); break;
    case OpWave::Round: opRunT<OpWave::Round>(out, mod, phase, inc, amp, n); break;
    case OpWave::Half: opRunT<OpWave::Half>(out, mod, phase, inc, amp, n); break;
    case OpWave::Full: opRunT<OpWave::Full>(out, mod, phase, inc, amp, n); break;
    case OpWave::Square: opRunT<OpWave::Square>(out, mod, phase, inc, amp, n); break;
    case OpWave::Peak: opRunT<OpWave::Peak>(out, mod, phase, inc, amp, n); break;
    }
}
inline void opFeedback(OpWave w, float* out, const float* mod, std::uint32_t& phase, std::uint32_t inc, Ramp& amp,
                       Ramp& fb, float (&hist)[2], unsigned n) {
    switch (w) {
    case OpWave::Sine: opFeedbackT<OpWave::Sine>(out, mod, phase, inc, amp, fb, hist, n); break;
    case OpWave::Round: opFeedbackT<OpWave::Round>(out, mod, phase, inc, amp, fb, hist, n); break;
    case OpWave::Half: opFeedbackT<OpWave::Half>(out, mod, phase, inc, amp, fb, hist, n); break;
    case OpWave::Full: opFeedbackT<OpWave::Full>(out, mod, phase, inc, amp, fb, hist, n); break;
    case OpWave::Square: opFeedbackT<OpWave::Square>(out, mod, phase, inc, amp, fb, hist, n); break;
    case OpWave::Peak: opFeedbackT<OpWave::Peak>(out, mod, phase, inc, amp, fb, hist, n); break;
    }
}

// Per-tick coefficients; compute them once per control tick, not per voice.
// glideCoef: `seconds` = time to cover ~92 % of the interval.
inline float glideCoef(float seconds, float dt) { return seconds < 0.002f ? 1.0f : 1.0f - exp2Fast(-3.6067f * dt / seconds); }
// decayCoef: `seconds` = time to fall to ~2 % (-35 dB).
inline float decayCoef(float seconds, float dt) { return exp2Fast(-5.8f * dt / (seconds > 0.0005f ? seconds : 0.0005f)); }

// Pitch with portamento, in semitones, advanced once per control tick.
struct GlidePitch {
    float now = 60.0f, goal = 60.0f;
    void jump(float note) { now = goal = note; }
    float tick(float coef) { return now += (goal - now) * coef; }
};

// Exponential one-shot decay at control rate (pitch drops, clicks, percussion).
struct DecayEnv {
    float v = 0.0f;
    void trigger() { v = 1.0f; }
    float tick(float coef) { // returns the level at the start of the tick
        const float now = v;
        v = v < 1.0e-4f ? 0.0f : v * coef;
        return now;
    }
};

} // namespace zero::dsp
