// ZERO-OS — the two effects that make a 70s string machine: the triple
// bucket-brigade ensemble and a slow four-stage phaser. LFOs run at control
// rate (every 16 samples) and are ramped, so sweeps are free of zipper noise.
// Buffers are allocated in prepare(); process() never allocates or calls libm.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_filter.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace zero::dsp {

// One line, three taps per side. Every tap is swept by the sum of a slow and a
// fast LFO, 120 degrees apart, and the right side runs in the gaps of the left
// (60 degrees): at any moment some voices rise in pitch while others fall.
class BbdEnsemble {
public:
    static constexpr unsigned kTick = 16;

    void prepare(float sr) {
        sr_ = sr;
        unsigned n = 64;
        while (static_cast<float>(n) < 0.014f * sr) n <<= 1u;
        buf_.assign(n, 0.0f);
        mask_ = n - 1u;
        reset();
    }
    void reset() {
        std::fill(buf_.begin(), buf_.end(), 0.0f);
        pos_ = 0;
        slow_ = fast_ = 0;
        inZ_ = 0.0f;
        for (float& z : outZ_) z = 0.0f;
        primed_ = false;
    }
    // Control rate. Hz, Hz, ms, ms, tone = bandwidth of the line in Hz.
    void set(float slowHz, float fastHz, float slowMs, float fastMs, float toneHz) {
        const float dt = static_cast<float>(kTick) / sr_;
        slow_ += static_cast<std::uint32_t>(clampf(slowHz * dt, 0.0f, 0.2f) * 4294967296.0f);
        fast_ += static_cast<std::uint32_t>(clampf(fastHz * dt, 0.0f, 0.2f) * 4294967296.0f);
        const float ms = 0.001f * sr_;
        const float a = clampf(slowMs, 0.0f, 3.0f) * ms, b = clampf(fastMs, 0.0f, 1.0f) * ms;
        const float centre = 5.2f * ms;
        for (unsigned i = 0; i < 6; ++i) {
            const std::uint32_t offset = 715827883u * i; // sixths of a turn: even = left, odd = right
            const float d = std::max(3.0f, centre + a * sinPhase(slow_ + offset) + b * sinPhase(fast_ + offset));
            if (primed_) tap_[i].to(d, 1.0f / static_cast<float>(kTick));
            else tap_[i].snap(d);
        }
        primed_ = true;
        const float g = tanPi(toneHz / sr_);
        tone_ = std::min(1.0f, 2.0f * g / (1.0f + g));
    }
    // Mono in, wet stereo out.
    void process(float x, float& l, float& r) {
        inZ_ += (x - inZ_) * tone_;
        pos_ = (pos_ + 1u) & mask_;
        buf_[pos_] = satCubic(inZ_); // the line itself rounds loud peaks
        const float a = read(tap_[0].next()) + read(tap_[2].next()) + read(tap_[4].next());
        const float b = read(tap_[1].next()) + read(tap_[3].next()) + read(tap_[5].next());
        outZ_[0] += (a - outZ_[0]) * tone_;
        outZ_[1] += (b - outZ_[1]) * tone_;
        l = 0.62f * outZ_[0];
        r = 0.62f * outZ_[1];
    }

private:
    float read(float d) const { // four-point Hermite: a moving linear tap would dull the strings
        const unsigned i = static_cast<unsigned>(d);
        const float f = d - static_cast<float>(i);
        const float xm = buf_[(pos_ - i + 1u) & mask_], x0 = buf_[(pos_ - i) & mask_];
        const float x1 = buf_[(pos_ - i - 1u) & mask_], x2 = buf_[(pos_ - i - 2u) & mask_];
        const float c = 0.5f * (x1 - xm), v = x0 - x1, w = c + v, a = w + v + 0.5f * (x2 - x0);
        return ((a * f - (w + a)) * f + c) * f + x0;
    }
    std::vector<float> buf_;
    unsigned mask_ = 0, pos_ = 0;
    std::uint32_t slow_ = 0, fast_ = 0;
    Ramp tap_[6];
    float sr_ = 44100.0f, tone_ = 0.8f, inZ_ = 0.0f, outZ_[2] = {};
    bool primed_ = false;
};

// Four all-pass stages per side with a regenerating "colour" control and an
// exponential triangle sweep; the sides are an eighth of a turn apart.
class StringPhaser {
public:
    static constexpr unsigned kTick = 16;

    void prepare(float sr) { sr_ = sr; reset(); }
    void reset() {
        for (auto& side : z_) for (float& z : side) z = 0.0f;
        fb_[0] = fb_[1] = 0.0f;
        phase_ = 0;
        primed_ = false;
    }
    void set(float rateHz, float depth, float colour, float mix) {
        phase_ += static_cast<std::uint32_t>(clampf(rateHz * static_cast<float>(kTick) / sr_, 0.0f, 0.2f) * 4294967296.0f);
        feedback_ = 0.82f * colour;
        mix_ = mix;
        for (unsigned c = 0; c < 2; ++c) {
            const float t = triangle(phase_ + (c != 0 ? 0x20000000u : 0u));
            const float g = tanPi(clampf(780.0f * exp2Fast(2.3f * depth * t) / sr_, 0.0005f, 0.4f));
            const float a = (g - 1.0f) / (g + 1.0f);
            if (primed_) a_[c].to(a, 1.0f / static_cast<float>(kTick));
            else a_[c].snap(a);
        }
        primed_ = true;
    }
    void process(float& l, float& r) {
        l = side(0, l);
        r = side(1, r);
    }

private:
    static float triangle(std::uint32_t p) {
        const float s = static_cast<float>(static_cast<std::int32_t>(p)) * (1.0f / 2147483648.0f);
        return 2.0f * (s < 0.0f ? -s : s) - 1.0f;
    }
    float side(unsigned c, float x) {
        const float a = a_[c].next();
        // The regenerated input also feeds the dry leg, so the notches stay
        // complete whatever the colour, and the peaks between them grow.
        const float u = x + feedback_ * fb_[c];
        float v = u;
        for (float& z : z_[c]) { const float y = a * v + z; z = v - a * y; v = y; }
        fb_[c] = satCubic(v);
        return x + (0.6f * (1.0f - 0.55f * feedback_) * (u + v) - x) * mix_;
    }
    float z_[2][4] = {};
    float fb_[2] = {};
    Ramp a_[2];
    float sr_ = 44100.0f, feedback_ = 0.0f, mix_ = 0.0f;
    std::uint32_t phase_ = 0;
    bool primed_ = false;
};

} // namespace zero::dsp
