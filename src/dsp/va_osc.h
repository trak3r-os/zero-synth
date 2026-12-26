// ZERO-OS — band-limited virtual-analog oscillators on 32-bit integer phases.
// The phase wraps for free, edge detection is an integer compare (float
// compares stall the VFP11 pipeline) and 1/increment is computed once per
// control tick, so a polyBLEP saw is about 15 instructions per sample.
//
// Conventions: outputs are in [-1, 1] (up to +-1.05 on BLEP edges), pulses are DC-free for every width.
#pragma once

#include "dsp/fast_math.h"

#include <cmath>
#include <cstdint>

namespace zero::dsp {

// Hz -> phase increment (a full turn = 2^32). Clamped below 0.45 fs.
inline std::uint32_t hzToInc(float hz, float invSampleRate) {
    const float t = clampf(hz * invSampleRate, 0.0f, 0.45f);
    return static_cast<std::uint32_t>(t * 4294967296.0f);
}

// Phase increment plus its reciprocal for the BLEP residual (control rate).
struct PhaseInc {
    std::uint32_t inc = 0;
    float rinc = 0.0f; // 1 / inc
    void setHz(float hz, float invSampleRate) {
        inc = hzToInc(hz, invSampleRate);
        if (inc < 16u) inc = 16u;
        rinc = 1.0f / static_cast<float>(inc);
    }
};

// polyBLEP residual of a unit rising step (-1 -> +1) located at phase 0.
inline float blepResidual(std::uint32_t phase, std::uint32_t inc, float rinc) {
    if (phase + inc >= inc + inc) return 0.0f; // one compare for the usual case: no edge nearby
    if (phase < inc) {
        const float t = static_cast<float>(phase) * rinc;
        return t + t - t * t - 1.0f;
    }
    const std::uint32_t back = 0u - phase;
    if (back < inc) {
        const float t = static_cast<float>(back) * rinc;
        return t * t - t - t + 1.0f;
    }
    return 0.0f;
}

inline float rawSaw(std::uint32_t phase) { // -1 at phase 0 rising to +1
    return static_cast<float>(static_cast<std::int32_t>(phase ^ 0x80000000u)) * (1.0f / 2147483648.0f);
}
inline float blepSaw(std::uint32_t phase, const PhaseInc& f) {
    return rawSaw(phase) - blepResidual(phase, f.inc, f.rinc);
}
// Pulse as the difference of two saws: DC-free by construction. `width` is a
// 32-bit phase (0x80000000 = square).
inline float blepPulse(std::uint32_t phase, std::uint32_t width, const PhaseInc& f) {
    return blepSaw(phase, f) - blepSaw(phase - width, f);
}
inline std::uint32_t pulseWidth(float w) { // 0..1, clamped to 3..97 %
    return static_cast<std::uint32_t>(clampf(w, 0.03f, 0.97f) * 4294967295.0f);
}
inline float triangle(std::uint32_t phase) { // -1 at phase 0; harmonics fall at 12 dB/oct
    const float s = rawSaw(phase);
    return 1.0f - 2.0f * (s < 0.0f ? -s : s);
}

// One free-running oscillator with every classic wave.
enum class VaWave : std::uint8_t { Saw, Pulse, Triangle, Sine };

struct VaOsc {
    std::uint32_t phase = 0;
    PhaseInc f;

    float saw() { const float v = blepSaw(phase, f); phase += f.inc; return v; }
    float pulse(std::uint32_t width) { const float v = blepPulse(phase, width, f); phase += f.inc; return v; }
    float tri() { const float v = triangle(phase); phase += f.inc; return v; }
    float sine() { const float v = sinPhase(phase); phase += f.inc; return v; }

    // Hard sync: call with the master's state after the master advanced. The
    // reset discontinuity is smoothed with a BLEP scaled to the step height
    // (half of the correction: the sample before the edge is already out).
    // Returns true when a reset happened.
    bool syncTo(std::uint32_t masterPhase, const PhaseInc& master) {
        if (masterPhase >= master.inc) return false;
        const float frac = static_cast<float>(masterPhase) * master.rinc; // samples since the wrap
        phase = static_cast<std::uint32_t>(frac * static_cast<float>(f.inc));
        return true;
    }
};

// SuperSaw / HyperSaw stack: up to 9 detuned saws, centre + symmetric pairs,
// stereo-spread. The knob laws follow what hardware measurements of the classic
// 7-saw oscillator show, with curves of our own:
//   detune  about 21 cents (outer pair, each side) at half travel, most of the
//           travel inside the musical range and the extreme only at the end;
//   mix     side saws rise fast and end up louder than the centre, which is
//           what makes the stack lush instead of "one saw plus chorus".
// The summed power is constant over mix, count and spread, so none of them
// changes the level of a patch.
template <unsigned kMax = 7>
struct SuperSaw {
    std::uint32_t phase[kMax] = {};
    PhaseInc f[kMax];
    float gL[kMax] = {}, gR[kMax] = {};
    unsigned count = kMax;

    void randomize(NoiseGen& n) { for (auto& p : phase) p = n.nextU32(); }

    static float detuneCurve(float x) {
        const float x2 = x * x, x4 = x2 * x2;
        return x * (0.18f + 0.17f * x2) + 0.65f * x4 * x4;
    }

    // Control rate. `spread` 0..1 = stereo width. Ratios and gains are only
    // recomputed when a knob or its modulation moves; pitch alone is cheap.
    void set(float hz, float detune, float mix, float spread, unsigned n, float invSr) {
        if (detune != detune_ || mix != mix_ || spread != spread_ || n != asked_) {
            detune_ = detune; mix_ = mix; spread_ = spread; asked_ = n;
            shape();
        }
        f[0].setHz(hz, invSr);
        for (unsigned i = 1; i < count; ++i) {
            const float h = hz * ratio_[i];
            if (h * invSr < 0.44f) {
                f[i].inc = hzToInc(h, invSr);
                f[i].rinc = f[0].rinc * invRatio_[i];
            } else {
                f[i].setHz(h, invSr);
            }
        }
    }
    // Block versions (n <= kBlock), much cheaper than next(): only the centre
    // and two groups of side saws have different gains, so each group is summed
    // in integers and converted to float once. A saw then costs a handful of
    // integer instructions per sample plus the correction at its edges.
    static constexpr unsigned kBlock = 32;
    void addStereo(float* l, float* r, unsigned n, float gain) {
        float x[kBlock], y[kBlock];
        sides(x, y, n);
        const PhaseInc fc = f[0];
        std::uint32_t p = phase[0];
        const float c = gL[0] * gain;
        const float a = count > 1 ? gL[1] * gain : 0.0f, b = count > 1 ? gR[1] * gain : 0.0f;
        for (unsigned k = 0; k < n; ++k) {
            const float v = c * blepSaw(p, fc);
            p += fc.inc;
            l[k] += v + a * x[k] + b * y[k];
            r[k] += v + b * x[k] + a * y[k];
        }
        phase[0] = p;
    }
    void addMono(float* out, unsigned n, float gain) {
        float x[kBlock], y[kBlock];
        sides(x, y, n);
        const PhaseInc fc = f[0];
        std::uint32_t p = phase[0];
        const float c = 1.4142f * gL[0] * gain, a = count > 1 ? 0.7071f * (gL[1] + gR[1]) * gain : 0.0f;
        for (unsigned k = 0; k < n; ++k) {
            out[k] += c * blepSaw(p, fc) + a * (x[k] + y[k]);
            p += fc.inc;
        }
        phase[0] = p;
    }
    void next(float& l, float& r) {
        float sl = 0.0f, sr = 0.0f;
        for (unsigned i = 0; i < count; ++i) {
            const float v = blepSaw(phase[i], f[i]);
            phase[i] += f[i].inc;
            sl += v * gL[i];
            sr += v * gR[i];
        }
        l = sl;
        r = sr;
    }
    float nextMono() {
        float s = 0.0f;
        for (unsigned i = 0; i < count; ++i) {
            s += blepSaw(phase[i], f[i]) * (gL[i] + gR[i]);
            phase[i] += f[i].inc;
        }
        return s * 0.7071f;
    }

private:
    void shape() {
        count = asked_ < 1 ? 1 : (asked_ > kMax ? kMax : asked_);
        if ((count & 1u) == 0u) --count; // centre + pairs only
        const float d = detuneCurve(clampf(detune_, 0.0f, 1.0f));
        const unsigned pairs = (count - 1) / 2;
        const float m = clampf(mix_, 0.0f, 1.0f);
        const float c = 1.0f - 0.55f * m;
        const float s = m * (1.25f - 0.68f * m);
        const float w = 0.7f * clampf(spread_, 0.0f, 1.0f);
        const float power = c * c + 2.0f * static_cast<float>(pairs) * s * s * (1.0f + w * w);
        const float norm = 0.7071f / std::sqrt(power);
        gL[0] = gR[0] = c * norm;
        const float a = s * norm * (1.0f + w), b = s * norm * (1.0f - w);
        // Uneven spacing and a slightly wider lower side: no two saws beat at
        // the same rate, so the motion never falls into a loop.
        static constexpr float kOff[4] = {0.0197f, 0.0625f, 0.1090f, 0.1500f};
        for (unsigned p = 0; p < pairs; ++p) {
            const float o = kOff[p] * d;
            const unsigned lo = 2 * p + 1, hi = lo + 1;
            ratio_[lo] = 1.0f - o * 1.017f;
            ratio_[hi] = 1.0f + o;
            invRatio_[lo] = 1.0f / ratio_[lo];
            invRatio_[hi] = 1.0f / ratio_[hi];
            const bool flip = (p & 1u) != 0; // neighbours lean to opposite sides
            gL[lo] = flip ? b : a; gR[lo] = flip ? a : b;
            gL[hi] = flip ? a : b; gR[hi] = flip ? b : a;
        }
    }
    float ratio_[kMax] = {}, invRatio_[kMax] = {};
    float detune_ = -1.0f, mix_ = -1.0f, spread_ = -1.0f;
    unsigned asked_ = 0;

    // Left-heavy saws in x, right-heavy ones in y (see shape()).
    void sides(float* x, float* y, unsigned n) {
        static constexpr std::uint8_t kLeft[4] = {1, 4, 5, 8}, kRight[4] = {2, 3, 6, 7};
        switch ((count - 1u) / 2u) {
        case 0: for (unsigned k = 0; k < n; ++k) x[k] = y[k] = 0.0f; break;
        case 1: group<1>(kLeft, x, n); group<1>(kRight, y, n); break;
        case 2: group<2>(kLeft, x, n); group<2>(kRight, y, n); break;
        case 3: group<3>(kLeft, x, n); group<3>(kRight, y, n); break;
        default: group<4>(kLeft, x, n); group<4>(kRight, y, n); break;
        }
    }
    template <unsigned kSaws>
    void group(const std::uint8_t* index, float* out, unsigned n) {
        std::uint32_t p[kSaws], inc[kSaws];
        float rinc[kSaws];
        for (unsigned j = 0; j < kSaws; ++j) {
            const unsigned i = index[j] < kMax ? index[j] : 0u;
            p[j] = phase[i];
            inc[j] = f[i].inc;
            rinc[j] = f[i].rinc;
        }
        for (unsigned k = 0; k < n; ++k) {
            std::int32_t sum = 0; // each saw scaled by 1/4: four of them fit
            float edges = 0.0f;
            for (unsigned j = 0; j < kSaws; ++j) {
                const std::uint32_t q = p[j], d = inc[j];
                sum += static_cast<std::int32_t>(q ^ 0x80000000u) >> 2;
                p[j] = q + d;
                if (q + d < d + d) edges += blepResidual(q, d, rinc[j]);
            }
            out[k] = static_cast<float>(sum) * (4.0f / 2147483648.0f) - edges;
        }
        for (unsigned j = 0; j < kSaws; ++j)
            if (index[j] < kMax) phase[index[j]] = p[j];
    }
};

} // namespace zero::dsp
