// ZERO-OS — the transistor ladder of dsp/va_filter.h for a stereo pair, a
// block at a time. Same circuit, same sound, about half the price on the
// Pi Zero: the VFP11 needs 8 cycles for every result, and a ladder is one long
// chain of dependent operations, so a single channel mostly waits. Two
// channels side by side with their state in registers fill those gaps, and
// they share the coefficient ramps.
#pragma once

#include "dsp/va_filter.h"

namespace zero::dsp {

class StereoLadder {
public:
    void reset() {
        for (Channel& c : ch_) c = Channel{};
        primed_ = false;
    }
    // Control rate, exactly as LadderFilter::set().
    void set(float cutoffHz, float resonance, float invSr, float invSamples) {
        const float g = tanPi(clampf(cutoffHz, 16.0f, 20000.0f) * invSr);
        const float G = g / (1.0f + g);
        const float k = 4.5f * clampf(resonance, 0.0f, 1.0f);
        const float G2 = G * G;
        const float d = 1.0f / (1.0f + k * G2 * G2);
        if (!primed_) { G_.snap(G); k_.snap(k); d_.snap(d); primed_ = true; }
        else { G_.to(G, invSamples); k_.to(k, invSamples); d_.to(d, invSamples); }
    }
    // In place. r == nullptr: one channel only.
    void process(float* l, float* r, unsigned n, LadderMode mode) {
        switch (mode) {
        case LadderMode::Lp24: r ? run<LadderMode::Lp24>(l, r, n) : run<LadderMode::Lp24>(l, n); break;
        case LadderMode::Lp12: r ? run<LadderMode::Lp12>(l, r, n) : run<LadderMode::Lp12>(l, n); break;
        case LadderMode::Bp12: r ? run<LadderMode::Bp12>(l, r, n) : run<LadderMode::Bp12>(l, n); break;
        case LadderMode::Hp24: r ? run<LadderMode::Hp24>(l, r, n) : run<LadderMode::Hp24>(l, n); break;
        }
    }

private:
    struct Channel { float a = 0.0f, b = 0.0f, c = 0.0f, d = 0.0f; }; // the four integrators

    template <LadderMode M>
    static float tap(float u, float y1, float y2, float y3, float y4) {
        if (M == LadderMode::Lp24) return y4;
        if (M == LadderMode::Lp12) return y2;
        if (M == LadderMode::Bp12) return 2.0f * (y1 - 2.0f * y2 + y3) + 2.0f * (y2 - y3);
        return u - 4.0f * y1 + 6.0f * y2 - 4.0f * y3 + y4;
    }

    template <LadderMode M>
    void run(float* x, unsigned n) {
        Channel s = ch_[0];
        float G = G_.value, k = k_.value, d = d_.value;
        const float dG = G_.inc, dk = k_.inc, dd = d_.inc;
        for (unsigned i = 0; i < n; ++i) {
            G += dG; k += dk; d += dd;
            const float comp = 1.0f + 0.55f * k; // gives back most of the bass the feedback takes
            const float S = (1.0f - G) * (G * (G * (G * s.a + s.b) + s.c) + s.d);
            const float u = satCubic((x[i] * comp - k * S) * d);
            float v = (u - s.a) * G;        const float y1 = v + s.a; s.a = y1 + v;
            v = (y1 - s.b) * G;             const float y2 = v + s.b; s.b = y2 + v;
            v = (y2 - s.c) * G;             const float y3 = v + s.c; s.c = y3 + v;
            v = (y3 - s.d) * G;             const float y4 = v + s.d; s.d = y4 + v;
            x[i] = tap<M>(u, y1, y2, y3, y4);
        }
        G_.value = G; k_.value = k; d_.value = d;
        ch_[0] = s;
    }

    template <LadderMode M>
    void run(float* l, float* r, unsigned n) {
        Channel s = ch_[0], t = ch_[1];
        float G = G_.value, k = k_.value, d = d_.value;
        const float dG = G_.inc, dk = k_.inc, dd = d_.inc;
        for (unsigned i = 0; i < n; ++i) {
            G += dG; k += dk; d += dd;
            const float H = 1.0f - G, comp = 1.0f + 0.55f * k;
            const float S = H * (G * (G * (G * s.a + s.b) + s.c) + s.d);
            const float T = H * (G * (G * (G * t.a + t.b) + t.c) + t.d);
            const float u = satCubic((l[i] * comp - k * S) * d);
            const float w = satCubic((r[i] * comp - k * T) * d);
            const float v1 = (u - s.a) * G,  q1 = (w - t.a) * G;
            const float y1 = v1 + s.a,       z1 = q1 + t.a;
            s.a = y1 + v1;                   t.a = z1 + q1;
            const float v2 = (y1 - s.b) * G, q2 = (z1 - t.b) * G;
            const float y2 = v2 + s.b,       z2 = q2 + t.b;
            s.b = y2 + v2;                   t.b = z2 + q2;
            const float v3 = (y2 - s.c) * G, q3 = (z2 - t.c) * G;
            const float y3 = v3 + s.c,       z3 = q3 + t.c;
            s.c = y3 + v3;                   t.c = z3 + q3;
            const float v4 = (y3 - s.d) * G, q4 = (z3 - t.d) * G;
            const float y4 = v4 + s.d,       z4 = q4 + t.d;
            s.d = y4 + v4;                   t.d = z4 + q4;
            l[i] = tap<M>(u, y1, y2, y3, y4);
            r[i] = tap<M>(w, z1, z2, z3, z4);
        }
        G_.value = G; k_.value = k; d_.value = d;
        ch_[0] = s;
        ch_[1] = t;
    }

    Channel ch_[2];
    Ramp G_, k_, d_;
    bool primed_ = false;
};

} // namespace zero::dsp
