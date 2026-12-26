// ZERO-OS — one animal's sound-producing organ and vocal tract.
//
//   FOLDS    vocal folds: a glottal flow derivative (polynomial opening, abrupt
//            band-limited closure) with aspiration noise gated by the opening.
//            Each cycle is stretched and scaled by a logistic map, the
//            simplest system that takes the route real folds take when they
//            are pushed: regular, then period doubling (subharmonics), then
//            chaos. Its mean is removed, so a rough voice stays in tune.
//   SYRINX   a bird's or insect's tone source: a nearly pure tone that can
//            sweep octaves in milliseconds, plus a second, independent source
//            (songbirds have two) and a rasp.
//
// Either source passes a pulse gate (trills, bleats, purrs, frog and insect
// pulse trains) and a tract of four parallel resonances. A slow level
// follower evens out what the resonances do to the loudness, so gestures and
// velocity alone shape the dynamics.
//
// set() prepares ramps for `kFrame` samples, so call it at least that often;
// render() takes at most `kBlock` samples, is libm-free and adds into l/r.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/sin_quick.h"

#include <cmath>
#include <cstdint>

namespace zero::dsp {

enum class Organ : std::uint8_t { Syrinx, Folds };

class CreatureVoice {
public:
    static constexpr unsigned kFormants = 4;
    static constexpr unsigned kBlock = 16; // most samples per render()
    static constexpr unsigned kFrame = 32; // samples between two calls of set()

    struct Frame { // control-rate targets
        Organ organ = Organ::Folds;
        float hz = 200.0f;
        float open = 0.6f;       // folds: open quotient; syrinx: second harmonic
        float tiltHz = 6000.0f;  // brightness of the source
        float voice = 1.0f, breath = 0.0f; // tone and noise level
        float rough = 0.0f;      // 0 regular .. 0.35 subharmonics .. 1 chaos
        float jitter = 0.004f;   // natural cycle-to-cycle irregularity
        float twin = 0.0f, twinHz = 300.0f; // second source
        float pulseHz = 0.0f, pulseDepth = 0.0f, pulseDuty = 1.0f;
        float formantHz[kFormants] = {500.0f, 1500.0f, 2500.0f, 3500.0f};
        float formantQ[kFormants] = {6.0f, 8.0f, 9.0f, 9.0f};
        float formantGain[kFormants] = {1.0f, 0.6f, 0.4f, 0.2f};
        float direct = 0.0f;     // radiated without the tract
        float level = 0.0f;      // RMS of the result
        float panL = 0.7f, panR = 0.7f;
    };

    void seed(std::uint32_t s) { noise_.seed(s); }

    void reset() {
        const NoiseGen n = noise_;
        *this = CreatureVoice{};
        noise_ = n;
    }

    // A new call starts. `power` is the expected mean square of the tract
    // output for the very first one; later calls start from the last estimate.
    void begin(float power) {
        if (power_ <= 0.0f) power_ = power;
        if (level_[0].value > 1.0e-4f || level_[1].value > 1.0e-4f) return; // still sounding: keep the phase
        phase_ = 0xF0000000u;
        phase2_ = noise_.nextU32();
        pulsePhase_ = 0;
        pulseAmp_ = 1.0f;
        settle_ = 0;
        for (auto& f : f_) f.s1 = f.s2 = 0.0f;
        tilt_ = 0.0f;
    }

    bool silent() const { return level_[0].value < 1.0e-5f && level_[1].value < 1.0e-5f && level_[0].inc <= 0.0f && level_[1].inc <= 0.0f; }
    float power() const { return power_; }
    void mute() { level_[0].snap(0.0f); level_[1].snap(0.0f); }

    void set(const Frame& f, float invSr) {
        const float inv = 1.0f / static_cast<float>(kFrame);
        organ_ = f.organ;
        const float hz = clampf(f.hz, 4.0f, 0.42f / invSr);
        const std::int32_t inc = static_cast<std::int32_t>(hz * invSr * 4294967296.0f);
        if (settle_ == 0) base_ = inc;
        baseStep_ = (inc - base_) / static_cast<std::int32_t>(kFrame);
        rough_ = clampf(f.rough, 0.0f, 1.0f);
        // Logistic parameter: 3 is where the cycle first splits in two, 3.57
        // the onset of chaos, 4 the end of the road.
        mapR_ = 2.85f + 1.14f * rough_;
        jitter_ = f.jitter;
        if (organ_ == Organ::Folds) {
            // The closing phase needs a few samples or it is no longer a pulse.
            const float dt = hz * invSr;
            open_ = clampf(f.open, 5.0f * dt < 0.9f ? 5.0f * dt : 0.9f, 0.92f);
            invOpen_ = 1.0f / open_;
            invDt_ = 1.0f / dt;
            dt_ = dt;
        } else {
            harm_ = f.open;
            // At most 1.5 samples of a cycle: keep the rasp away from Nyquist.
            rasp_ = rough_ * rough_ * 0.35f * static_cast<float>(inc);
        }
        voice_.to(f.voice, inv);
        breath_.to(f.breath, inv);
        twin_ = f.twin;
        twinInc_ = static_cast<std::uint32_t>(clampf(f.twinHz, 4.0f, 0.42f / invSr) * invSr * 4294967296.0f);
        const float w = kTwoPi * clampf(f.tiltHz, 60.0f, 14000.0f) * invSr;
        tiltA_ = w / (1.0f + w);
        pulseInc_ = static_cast<std::uint32_t>(clampf(f.pulseHz, 0.0f, 2000.0f) * invSr * 4294967296.0f);
        pulseDepth_.to(f.pulseHz > 0.0f ? clampf(f.pulseDepth, 0.0f, 1.0f) : 0.0f, inv);
        const float duty = clampf(f.pulseDuty, 0.02f, 1.0f);
        pulseRise_ = 0.22f * duty;
        invRise_ = 1.0f / pulseRise_;
        invFall_ = 1.0f / (duty - pulseRise_);
        for (unsigned i = 0; i < kFormants; ++i) {
            Formant& b = f_[i];
            const float limit = 0.4f / invSr;
            float gain = f.formantGain[i];
            const float fc = f.formantHz[i];
            if (fc > limit) gain = 0.0f; // outside the band at this rate
            const float g = tanPi(clampf(fc, 30.0f, limit) * invSr);
            const float k = 1.0f / f.formantQ[i];
            const float a = 1.0f / (1.0f + g * (g + k));
            if (settle_ == 0) { b.a.snap(a); b.g.snap(g); b.gain.snap(gain * k); }
            else { b.a.to(a, inv); b.g.to(g, inv); b.gain.to(gain * k, inv); }
        }
        direct_.to(f.direct, inv);

        // Level follower, ~45 ms; a burst far above the estimate counts at once.
        const float ms = energy_ * inv;
        energy_ = 0.0f;
        if (settle_ > 1) power_ += (ms - power_) * static_cast<float>(kFrame) * invSr * (1.0f / 0.045f);
        if (ms > 10.0f * power_) power_ = ms * 0.1f;
        if (settle_ < 2) ++settle_;
        const float want = f.level / std::sqrt(power_ + 1.0e-5f);
        level_[0].to(want * f.panL, inv);
        level_[1].to(want * f.panR, inv);
    }

    void render(float* l, float* r, unsigned n) {
        float x[kBlock], y[kBlock];
        if (organ_ == Organ::Folds) folds(x, n);
        else syrinx(x, n);
        gate(x, n);
        if (direct_.value != 0.0f || direct_.inc != 0.0f) {
            for (unsigned i = 0; i < n; ++i) y[i] = x[i] * direct_.next();
        } else {
            for (unsigned i = 0; i < n; ++i) y[i] = 0.0f;
        }
        // Alternating polarity: no notches between resonances.
        pair(f_[0], f_[1], x, y, n);
        pair(f_[2], f_[3], x, y, n);
        Ramp gl = level_[0], gr = level_[1];
        float e = energy_;
        for (unsigned i = 0; i < n; ++i) {
            const float v = y[i];
            e += v * v;
            l[i] += v * gl.next();
            r[i] += v * gr.next();
        }
        energy_ = e;
        level_[0] = gl;
        level_[1] = gr;
    }

private:
    struct Formant {
        Ramp a, g, gain;
        float s1 = 0.0f, s2 = 0.0f;
    };

    // Two zero-delay band-passes in one loop: each fills the other's wait
    // states in the Pi's long, in-order float pipeline.
    static void pair(Formant& p, Formant& q, const float* x, float* y, unsigned n) {
        Ramp pa = p.a, pg = p.g, pk = p.gain, qa = q.a, qg = q.g, qk = q.gain;
        float p1 = p.s1, p2 = p.s2, q1 = q.s1, q2 = q.s2;
        for (unsigned i = 0; i < n; ++i) {
            const float in = x[i], gp = pg.next(), gq = qg.next();
            const float bp = pa.next() * (p1 + gp * (in - p2));
            const float bq = qa.next() * (q1 + gq * (in - q2));
            const float dp = gp * bp, dq = gq * bq;
            p1 = bp + bp - p1;
            q1 = bq + bq - q1;
            p2 += dp + dp;
            q2 += dq + dq;
            y[i] += pk.next() * bp - qk.next() * bq;
        }
        p.a = pa; p.g = pg; p.gain = pk; p.s1 = p1; p.s2 = p2;
        q.a = qa; q.g = qg; q.gain = qk; q.s1 = q1; q.s2 = q2;
    }

    void newCycle() {
        map_ = mapR_ * map_ * (1.0f - map_) + 0.0005f * noise_.next();
        map_ = clampf(map_, 0.02f, 0.98f);
        mapMean_ += (map_ - mapMean_) * 0.06f;
        const float d = map_ - mapMean_;
        const float j = jitter_ * noise_.next();
        const float stretch = 1.0f + d * (0.25f + 0.6f * rough_) + j;
        cycle_ = 1.0f / clampf(stretch, 0.4f, 2.0f);
        cycleAmp_ = clampf(1.0f + d * 2.4f + 4.0f * j, 0.1f, 2.2f);
    }

    void folds(float* x, unsigned n) {
        const float open = open_, invOpen = invOpen_, a = tiltA_, tw = twin_;
        float t = tilt_, amp = cycleAmp_, invDt = invDt_ / cycle_, dt = dt_ * cycle_;
        std::uint32_t phase = phase_;
        std::int32_t inc = static_cast<std::int32_t>(static_cast<float>(base_) * cycle_);
        std::int32_t step = static_cast<std::int32_t>(static_cast<float>(baseStep_) * cycle_);
        std::uint32_t twinInc = static_cast<std::uint32_t>(static_cast<float>(twinInc_) * cycle_); // shares the irregularity
        const bool airy = breath_.value > 1.0e-4f || breath_.inc > 0.0f;
        for (unsigned i = 0; i < n; ++i) {
            const std::uint32_t before = phase;
            phase += static_cast<std::uint32_t>(inc);
            inc += step;
            if (phase < before) {
                newCycle();
                amp = cycleAmp_;
                const float base = static_cast<float>(base_ + baseStep_ * static_cast<std::int32_t>(i + 1));
                inc = static_cast<std::int32_t>(base * cycle_);
                step = static_cast<std::int32_t>(static_cast<float>(baseStep_) * cycle_);
                twinInc = static_cast<std::uint32_t>(static_cast<float>(twinInc_) * cycle_);
                invDt = invDt_ / cycle_;
                dt = dt_ * cycle_;
            }
            const float ph = static_cast<float>(static_cast<std::int32_t>(phase >> 1)) * (1.0f / 2147483648.0f);
            float d = 0.0f, flow = 0.0f;
            if (ph < open) {
                const float p = ph * invOpen;
                d = p * (2.0f - 3.0f * p);
                if (airy) flow = p * p * (1.0f - p) * 6.75f;
                const float to = open - ph;
                if (to < dt) { const float u = 1.0f - to * invDt; d += 0.5f * u * u; }
            } else {
                const float past = ph - open;
                if (past < dt) { const float u = 1.0f - past * invDt; d = -0.5f * u * u; }
            }
            float v = d * amp;
            if (tw != 0.0f) { // a second vibration mode modulates the first
                phase2_ += twinInc;
                const float q = sinQuick(phase2_) * tw;
                v += v * q * 1.2f + q * 0.35f;
            }
            v *= voice_.next();
            if (airy) v += noise_.next() * breath_.next() * (0.35f + flow);
            t += (v - t) * a;
            x[i] = t;
        }
        base_ += baseStep_ * static_cast<std::int32_t>(n);
        phase_ = phase;
        tilt_ = t;
    }

    void syrinx(float* x, unsigned n) {
        const float a = tiltA_, tw = twin_, h = harm_, rasp = rasp_, rg = rough_ * 0.9f;
        float t = tilt_, rn = raspNoise_;
        for (unsigned i = 0; i < n; ++i) {
            base_ += baseStep_;
            const float w = noise_.next();
            rn += (w - rn) * 0.12f;
            phase_ += static_cast<std::uint32_t>(base_ + static_cast<std::int32_t>(rn * rasp));
            const float s = sinQuick(phase_);
            float v = s + h * (s * s - 0.5f);
            if (tw != 0.0f) {
                phase2_ += twinInc_;
                v += tw * sinQuick(phase2_);
            }
            v *= 1.0f + rg * 2.0f * rn;
            t += (w - t) * a;
            x[i] = v * voice_.next() + t * breath_.next();
        }
        tilt_ = t;
        raspNoise_ = rn;
    }

    void gate(float* x, unsigned n) {
        if (pulseDepth_.value < 1.0e-4f && pulseDepth_.inc <= 0.0f) return;
        for (unsigned i = 0; i < n; ++i) {
            const std::uint32_t before = pulsePhase_;
            pulsePhase_ += pulseInc_;
            if (pulsePhase_ < before) pulseAmp_ = 1.0f + 0.18f * noise_.next(); // no two strokes are alike
            const float w = static_cast<float>(pulsePhase_ >> 8) * (1.0f / 16777216.0f);
            float e = w < pulseRise_ ? w * invRise_ : 1.0f - (w - pulseRise_) * invFall_;
            e = e > 0.0f ? e * e * (3.0f - 2.0f * e) : 0.0f;
            const float d = pulseDepth_.next();
            x[i] *= 1.0f + d * (e * pulseAmp_ - 1.0f);
        }
    }

    Organ organ_ = Organ::Folds;
    std::uint32_t phase_ = 0, phase2_ = 0, pulsePhase_ = 0, twinInc_ = 0, pulseInc_ = 0;
    std::int32_t base_ = 0, baseStep_ = 0;
    float open_ = 0.6f, invOpen_ = 1.6f, invDt_ = 200.0f, dt_ = 0.005f, harm_ = 0.0f, rasp_ = 0.0f, raspNoise_ = 0.0f;
    float rough_ = 0.0f, mapR_ = 2.9f, map_ = 0.65f, mapMean_ = 0.65f, jitter_ = 0.0f, cycle_ = 1.0f, cycleAmp_ = 1.0f;
    float tilt_ = 0.0f, tiltA_ = 0.5f, twin_ = 0.0f;
    float pulseRise_ = 0.2f, invRise_ = 5.0f, invFall_ = 1.25f, pulseAmp_ = 1.0f;
    Ramp voice_, breath_, pulseDepth_, direct_, level_[2];
    Formant f_[kFormants];
    float energy_ = 0.0f, power_ = 0.0f;
    unsigned settle_ = 0;
    NoiseGen noise_;
};

} // namespace zero::dsp
