// ZERO-OS — event-driven band-limited edges for oscillators whose edges are
// not known in advance: hard sync, audio-rate FM, stacked waves that share one
// phase. The naive wave is written two samples late into a short buffer, and
// every discontinuity adds a residual to the four samples around it (a step
// smoothed by a cubic B-spline; corners get its integral). The cost per sample
// is one integer compare per edge; the polynomials run only when an edge
// happens. Images fall as sinc^4, about 35 dB below the 2-point polyBLEP of
// va_osc.h an octave under Nyquist, for ~1.5 dB less level at 10 kHz.
//
// Use: EdgeLine keeps the three samples in flight between calls.
//   float b[kMax + 4]; line.begin(b);
//   for i: b[i + 3] = 0; advance phase; b[i + 2] += naive(i); on an edge
//          `t` samples ago (0 <= t < 1): addStep(b + i, t, height);
//   b[0..n) is the finished output; line.end(b, n);
#pragma once

#include "dsp/fast_math.h"

#include <cstdint>

namespace zero::dsp {

struct EdgeLine {
    static constexpr unsigned kDelay = 2;
    float tail[3] = {};
    void reset() { tail[0] = tail[1] = tail[2] = 0.0f; }
    void begin(float* b) const { b[0] = tail[0]; b[1] = tail[1]; b[2] = tail[2]; }
    void end(const float* b, unsigned n) { tail[0] = b[n]; tail[1] = b[n + 1]; tail[2] = b[n + 2]; }
};

// Step of `h` that happened `t` samples before the sample at o[2].
inline void addStep(float* o, float t, float h) {
    const float u = 1.0f - t, t2 = t * t, u2 = u * u;
    o[0] += h * t2 * t2 * (1.0f / 24.0f);
    o[1] += h * (0.5f + u * (u2 * (1.0f / 3.0f - 0.125f * u) - 2.0f / 3.0f));
    o[2] -= h * (0.5f + t * (t2 * (1.0f / 3.0f - 0.125f * t) - 2.0f / 3.0f));
    o[3] -= h * u2 * u2 * (1.0f / 24.0f);
}

// Change of slope of `s` per sample at the same place (triangle corners).
inline void addCorner(float* o, float t, float s) {
    const float u = 1.0f - t, t2 = t * t, u2 = u * u;
    o[0] += s * t2 * t2 * t * (1.0f / 120.0f);
    o[1] += s * (7.0f / 30.0f + u * (-0.5f + u * (1.0f / 3.0f + u2 * (0.025f * u - 1.0f / 12.0f))));
    o[2] += s * (7.0f / 30.0f + t * (-0.5f + t * (1.0f / 3.0f + t2 * (0.025f * t - 1.0f / 12.0f))));
    o[3] += s * u2 * u2 * u * (1.0f / 120.0f);
}

} // namespace zero::dsp
