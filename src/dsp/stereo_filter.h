// ZERO-OS — stereo versions of the voice filters.
// Both channels share one set of coefficients and run in the same loop: half
// the control-rate work, and the two independent signals fill each other's
// wait states on the Pi Zero's long, in-order VFP pipeline.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_filter.h"

namespace zero::dsp {

// 4-pole zero-delay ladder with a saturating summing node (24 dB/oct).
class StereoLadderFilter {
public:
    void reset() { *this = StereoLadderFilter{}; }
    // Control rate. `drive` pushes the summing node; the caller compensates.
    void set(float cutoffHz, float resonance, float drive, float invSr, float invSamples) {
        const float g = tanPi(clampf(cutoffHz, 16.0f, 20000.0f) * invSr);
        const float G = g / (1.0f + g);
        const float k = 4.4f * clampf(resonance, 0.0f, 1.0f);
        const float G2 = G * G;
        const float d = 1.0f / (1.0f + k * G2 * G2);
        const float in = d * drive * (1.0f + 0.5f * k); // gives back the bass the feedback takes
        if (!primed_) { G_.snap(G); kd_.snap(k * d); in_.snap(in); primed_ = true; }
        else { G_.to(G, invSamples); kd_.to(k * d, invSamples); in_.to(in, invSamples); }
    }
    void process(float* l, float* r, unsigned n) {
        Ramp rG = G_, rk = kd_, ri = in_;
        float a0 = s_[0][0], a1 = s_[0][1], a2 = s_[0][2], a3 = s_[0][3];
        float b0 = s_[1][0], b1 = s_[1][1], b2 = s_[1][2], b3 = s_[1][3];
        for (unsigned i = 0; i < n; ++i) {
            const float G = rG.next(), k = rk.next(), in = ri.next();
            const float H = 1.0f - G;
            const float Sa = H * (G * (G * (G * a0 + a1) + a2) + a3), Sb = H * (G * (G * (G * b0 + b1) + b2) + b3);
            const float ua = satCubic(l[i] * in - k * Sa), ub = satCubic(r[i] * in - k * Sb);
            float va = (ua - a0) * G, vb = (ub - b0) * G;
            const float ya1 = va + a0, yb1 = vb + b0;
            a0 = ya1 + va; b0 = yb1 + vb;
            va = (ya1 - a1) * G; vb = (yb1 - b1) * G;
            const float ya2 = va + a1, yb2 = vb + b1;
            a1 = ya2 + va; b1 = yb2 + vb;
            va = (ya2 - a2) * G; vb = (yb2 - b2) * G;
            const float ya3 = va + a2, yb3 = vb + b2;
            a2 = ya3 + va; b2 = yb3 + vb;
            va = (ya3 - a3) * G; vb = (yb3 - b3) * G;
            const float ya4 = va + a3, yb4 = vb + b3;
            a3 = ya4 + va; b3 = yb4 + vb;
            l[i] = ya4;
            r[i] = yb4;
        }
        s_[0][0] = a0; s_[0][1] = a1; s_[0][2] = a2; s_[0][3] = a3;
        s_[1][0] = b0; s_[1][1] = b1; s_[1][2] = b2; s_[1][3] = b3;
        G_ = rG; kd_ = rk; in_ = ri;
    }

private:
    float s_[2][4] = {};
    Ramp G_, kd_, in_;
    bool primed_ = false;
};

// 2-pole state-variable filter; the band-pass state saturates softly.
class StereoSvf {
public:
    void reset() { *this = StereoSvf{}; }
    void set(float cutoffHz, float resonance, float invSr, float invSamples) {
        const float g = tanPi(clampf(cutoffHz, 16.0f, 20000.0f) * invSr);
        const float k = 2.0f - 1.94f * clampf(resonance, 0.0f, 1.0f);
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1, a3 = g * a2;
        if (!primed_) { a1_.snap(a1); a2_.snap(a2); a3_.snap(a3); k_.snap(k); primed_ = true; }
        else { a1_.to(a1, invSamples); a2_.to(a2, invSamples); a3_.to(a3, invSamples); k_.to(k, invSamples); }
    }
    template <SvfMode kMode>
    void process(float* l, float* r, unsigned n) {
        Ramp r1 = a1_, r2 = a2_, r3 = a3_, rk = k_;
        float p1 = s_[0][0], p2 = s_[0][1], q1 = s_[1][0], q2 = s_[1][1];
        for (unsigned i = 0; i < n; ++i) {
            const float a1 = r1.next(), a2 = r2.next(), a3 = r3.next(), k = rk.next();
            const float x = l[i], y = r[i];
            const float v = x - p2, w = y - q2;
            const float bl = a1 * p1 + a2 * v, br = a1 * q1 + a2 * w;
            const float ll = p2 + a2 * p1 + a3 * v, lr = q2 + a2 * q1 + a3 * w;
            p1 = ceiling(bl + bl - p1); q1 = ceiling(br + br - q1);
            p2 = ll + ll - p2; q2 = lr + lr - q2;
            switch (kMode) {
            case SvfMode::Lp: l[i] = ll; r[i] = lr; break;
            case SvfMode::Bp: l[i] = bl; r[i] = br; break;
            case SvfMode::Hp: l[i] = x - k * bl - ll; r[i] = y - k * br - lr; break;
            case SvfMode::Notch: l[i] = x - k * bl; r[i] = y - k * br; break;
            }
        }
        s_[0][0] = p1; s_[0][1] = p2; s_[1][0] = q1; s_[1][1] = q2;
        a1_ = r1; a2_ = r2; a3_ = r3; k_ = rk;
    }

private:
    static float ceiling(float v) { // transparent below 1.5: only a resonance build-up gets there
        if (v > 1.5f) { const float o = v - 1.5f; return 1.5f + o / (1.0f + 0.5f * o); }
        if (v < -1.5f) { const float o = -v - 1.5f; return -1.5f - o / (1.0f + 0.5f * o); }
        return v;
    }
    float s_[2][2] = {};
    Ramp a1_, a2_, a3_, k_;
    bool primed_ = false;
};

} // namespace zero::dsp
