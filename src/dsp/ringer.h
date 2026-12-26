// ZERO-OS — two-pole resonator for fixed bodies: horn flares, bells, piezo
// discs, motor cases. Three multiplies per sample, coefficients at note or
// control rate. A unit impulse rings with a peak of about `amount`; as a filter
// the gain at resonance is about amount * ring60 * sampleRate / 14.
#pragma once

#include "dsp/fast_math.h"

namespace zero::dsp {

struct Ringer {
    float y1 = 0.0f, y2 = 0.0f, a1 = 0.0f, a2 = 0.0f, g = 0.0f;

    // ring60 = seconds to fall by 60 dB.
    void set(float hz, float ring60, float amount, float invSr) {
        const float w = clampf(hz * invSr, 0.0005f, 0.45f);
        const float r = exp2Fast(-9.965784f * invSr / (ring60 > 1.0e-4f ? ring60 : 1.0e-4f));
        a1 = 2.0f * r * sinTurnsBipolar(0.25f - w); // cosine
        a2 = r * r;
        g = amount * sinTurnsBipolar(w);
    }
    // Same, by bandwidth and with `peak` = gain at the resonance.
    void setBand(float hz, float bandwidthHz, float peak, float invSr) {
        const float ring60 = 2.2f / bandwidthHz;
        set(hz, ring60, 1.0f, invSr);
        g = peak * (1.0f - a2) * sinTurnsBipolar(clampf(hz * invSr, 0.0005f, 0.45f));
    }
    void reset() { y1 = y2 = 0.0f; }
    float process(float x) {
        const float y = g * x + a1 * y1 - a2 * y2;
        y2 = y1;
        y1 = y;
        return y;
    }
};

} // namespace zero::dsp
