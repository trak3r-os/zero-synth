// ZERO-OS — bucket-brigade ensemble of the classic 80s poly synths: one mono
// delay line, two read heads swept by the same triangle LFO in antiphase, dry
// and wet at equal level when fully on. Bandwidth-limited and gently
// saturating like the chips. Buffers are allocated in prepare(); set() runs at
// control rate and glides between modes.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_filter.h"

#include <cstdint>
#include <vector>

namespace zero::dsp {

enum class BbdMode : std::uint8_t { Off, One, Two, Both };

class BbdChorus {
public:
    void prepare(float sr) {
        sr_ = sr;
        unsigned n = 64;
        while (static_cast<float>(n) < 0.0075f * sr) n <<= 1u;
        buf_.assign(n, 0.0f);
        mask_ = n - 1u;
        in_.setHz(9000.0f, 1.0f / sr);
        lowCut_.setHz(70.0f, 1.0f / sr);
        for (auto& t : out_) t.setHz(10500.0f, 1.0f / sr);
        reset();
    }
    void reset() {
        for (float& v : buf_) v = 0.0f;
        in_.reset();
        lowCut_.reset();
        for (auto& t : out_) t.reset();
        primed_ = false; // the LFO keeps its phase: notes start anywhere in the sweep
    }
    // Control rate: mode and mix 0..1; `invSamples` = 1 / control interval.
    void set(BbdMode mode, float mix, float invSamples) {
        // Rate, centre and depth of the original's three switch positions:
        // two slow, wide sweeps and one fast, shallow, rotary-like one. The
        // last is almost mono on its own; a slow drift under it keeps it wide.
        static constexpr float kHz[4] = {0.5f, 0.513f, 0.863f, 9.75f};
        static constexpr float kCentreMs[4] = {3.345f, 3.345f, 3.345f, 3.39f};
        static constexpr float kDepthMs[4] = {1.8f, 1.8f, 1.8f, 0.2f};
        static constexpr float kDriftMs[4] = {0.0f, 0.0f, 0.0f, 1.1f};
        const unsigned m = static_cast<unsigned>(mode);
        const float ms = 0.001f * sr_;
        const float wet = mode == BbdMode::Off ? 0.0f : clampf(mix, 0.0f, 1.0f);
        inc_ = static_cast<std::uint32_t>(kHz[m] / sr_ * 4294967296.0f);
        driftInc_ = static_cast<std::uint32_t>(0.62f / sr_ * 4294967296.0f);
        if (!primed_) {
            centre_.snap(kCentreMs[m] * ms);
            depth_.snap(kDepthMs[m] * ms);
            drift_.snap(kDriftMs[m] * ms);
            wet_.snap(0.75f * wet);
            dry_.snap(1.0f - 0.25f * wet);
            primed_ = true;
            return;
        }
        const float slew = 0.02f; // ~20 ms: switching modes glides instead of clicking
        centre_.to(centre_.value + (kCentreMs[m] * ms - centre_.value) * slew, invSamples);
        depth_.to(depth_.value + (kDepthMs[m] * ms - depth_.value) * slew, invSamples);
        drift_.to(drift_.value + (kDriftMs[m] * ms - drift_.value) * slew, invSamples);
        wet_.to(wet_.value + (0.75f * wet - wet_.value) * 0.05f, invSamples);
        dry_.to(dry_.value + (1.0f - 0.25f * wet - dry_.value) * 0.05f, invSamples);
    }
    void process(float* l, float* r, unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            const float in = lowCut_.hp(in_.lp(0.5f * (l[i] + r[i])));
            pos_ = (pos_ + 1u) & mask_;
            buf_[pos_] = satCubic(in);
            phase_ += inc_;
            driftPhase_ += driftInc_;
            const float sweep = depth_.next() * tri(phase_) + drift_.next() * tri(driftPhase_);
            const float c = centre_.next(), w = wet_.next(), dry = dry_.next();
            l[i] = l[i] * dry + out_[0].lp(read(c + sweep)) * w;
            r[i] = r[i] * dry + out_[1].lp(read(c - sweep)) * w;
        }
    }

private:
    static float tri(std::uint32_t p) { // triangle with rounded tips
        const float s = static_cast<float>(static_cast<std::int32_t>(p)) * (1.0f / 2147483648.0f);
        const float t = 2.0f * (s < 0.0f ? -s : s) - 1.0f;
        return t * (1.17f - 0.17f * t * t);
    }
    // Four-point Hermite: a moving linear read would modulate the treble.
    float read(float d) const {
        const unsigned i = static_cast<unsigned>(d);
        const float f = d - static_cast<float>(i);
        const float a = buf_[(pos_ - i + 1u) & mask_], b = buf_[(pos_ - i) & mask_];
        const float c = buf_[(pos_ - i - 1u) & mask_], e = buf_[(pos_ - i - 2u) & mask_];
        const float c1 = 0.5f * (c - a), c2 = a - 2.5f * b + 2.0f * c - 0.5f * e, c3 = 0.5f * (e - a) + 1.5f * (b - c);
        return b + f * (c1 + f * (c2 + f * c3));
    }
    std::vector<float> buf_;
    unsigned mask_ = 0, pos_ = 0;
    OnePole in_, lowCut_, out_[2];
    Ramp centre_, depth_, drift_, wet_, dry_;
    float sr_ = 44100.0f;
    std::uint32_t phase_ = 0, inc_ = 0, driftPhase_ = 0, driftInc_ = 0;
    bool primed_ = false;
};

} // namespace zero::dsp
