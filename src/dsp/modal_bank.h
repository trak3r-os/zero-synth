// ZERO-OS — bank of decaying resonators (struck bars, membranes, bodies).
// Every mode is a rotating, shrinking 2-D vector: exact pitch down to the
// lowest notes in float32, no divisions, no energy jump when a coefficient
// changes, and only 4 multiplies per sample while it rings. Modes that have
// died away are skipped, so a decaying chord gets cheaper by itself.
// Modes are processed in pairs over a block, which keeps the VFP11 pipeline
// (8-cycle latency) busy.
#pragma once

#include "dsp/fast_math.h"

#include <cstdint>

namespace zero::dsp {

template <unsigned kModes>
class ModalBank {
public:
    static_assert(kModes % 2 == 0, "modes run in pairs");

    void reset() {
        for (unsigned i = 0; i < kModes; ++i) x_[i] = y_[i] = 0.0f;
        live_ = 0;
    }
    // Control rate. f = cycles per sample (< 0.5), t60 in samples, `gain` =
    // response to the input. Pan alternates over the pair outputs.
    void setMode(unsigned i, float f, float t60, float gain) {
        const float r = t60 > 1.0f ? exp2Fast(-9.965784f / t60) : 0.0f; // 2^(-log2(1000)/t60)
        const std::uint32_t ph = static_cast<std::uint32_t>(clampf(f, 0.0f, 0.4999f) * 4294967296.0f);
        c_[i] = r * sinPhase(ph + 0x40000000u);
        s_[i] = r * sinPhase(ph);
        g_[i] = gain;
    }
    void setCount(unsigned n) {
        n = (n + 1u) & ~1u;
        if (n > kModes) n = kModes;
        for (unsigned i = n; i < kModes; ++i) x_[i] = y_[i] = 0.0f;
        count_ = n;
        live_ &= mask(n);
    }
    bool ringing() const { return live_ != 0; }

    // Adds the even modes to a[] and the odd ones to b[]. in == nullptr: free
    // ringing. `floor` = level below which a mode counts as silent.
    void process(const float* in, float* a, float* b, unsigned n, float floor = 2.0e-5f) {
        if (in) live_ = mask(count_);
        for (unsigned i = 0; i < count_; i += 2) {
            if (!((live_ >> i) & 3u)) continue;
            float x0 = x_[i], y0 = y_[i], x1 = x_[i + 1], y1 = y_[i + 1];
            const float c0 = c_[i], s0 = s_[i], c1 = c_[i + 1], s1 = s_[i + 1];
            if (in) {
                const float g0 = g_[i], g1 = g_[i + 1];
                for (unsigned k = 0; k < n; ++k) {
                    const float v = in[k];
                    const float nx0 = c0 * x0 - s0 * y0 + g0 * v, nx1 = c1 * x1 - s1 * y1 + g1 * v;
                    y0 = s0 * x0 + c0 * y0; y1 = s1 * x1 + c1 * y1;
                    x0 = nx0; x1 = nx1;
                    a[k] += y0; b[k] += y1;
                }
            } else {
                for (unsigned k = 0; k < n; ++k) {
                    const float nx0 = c0 * x0 - s0 * y0, nx1 = c1 * x1 - s1 * y1;
                    y0 = s0 * x0 + c0 * y0; y1 = s1 * x1 + c1 * y1;
                    x0 = nx0; x1 = nx1;
                    a[k] += y0; b[k] += y1;
                }
                const float f2 = floor * floor;
                if (x0 * x0 + y0 * y0 < f2 && x1 * x1 + y1 * y1 < f2) {
                    x0 = y0 = x1 = y1 = 0.0f;
                    live_ &= ~(3u << i);
                }
            }
            x_[i] = x0; y_[i] = y0; x_[i + 1] = x1; y_[i + 1] = y1;
        }
    }

private:
    static std::uint32_t mask(unsigned n) { return n >= 32 ? 0xFFFFFFFFu : (1u << n) - 1u; }
    float x_[kModes] = {}, y_[kModes] = {}, c_[kModes] = {}, s_[kModes] = {}, g_[kModes] = {};
    unsigned count_ = kModes;
    std::uint32_t live_ = 0;
};

} // namespace zero::dsp
