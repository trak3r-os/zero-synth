// ZERO-OS — stereo effects sized for the Pi Zero. All buffers are allocated in
// prepare(); process calls never allocate and never call libm. Parameters are
// set at control rate.
//
//   StereoChorus  bucket-brigade style: one mono/stereo line per side with a
//                 triangle LFO in antiphase (the wide 80s ensemble sound).
//   Phaser        six all-pass stages per side, feedback, quadrature LFO.
//   StereoDelay   ping-pong tape-style echo: damped, saturating feedback and
//                 a slewed, interpolated read head.
//   FdnReverb     eight-line feedback delay network + input diffusion.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_filter.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace zero::dsp {

// Power-of-two circular buffer with linear interpolation.
class DelayLine {
public:
    void prepare(unsigned minSamples) {
        unsigned n = 16;
        while (n < minSamples + 4u) n <<= 1u;
        buf_.assign(n, 0.0f);
        mask_ = n - 1u;
        pos_ = 0;
    }
    void clear() { std::fill(buf_.begin(), buf_.end(), 0.0f); }
    void write(float x) { pos_ = (pos_ + 1u) & mask_; buf_[pos_] = x; }
    float readInt(unsigned d) const { return buf_[(pos_ - d) & mask_]; }
    float read(float d) const { // d >= 0, d < size - 1
        const unsigned i = static_cast<unsigned>(d);
        const float f = d - static_cast<float>(i);
        const float a = buf_[(pos_ - i) & mask_], b = buf_[(pos_ - i - 1u) & mask_];
        return a + (b - a) * f;
    }

private:
    std::vector<float> buf_;
    unsigned mask_ = 0, pos_ = 0;
};

class StereoChorus {
public:
    void prepare(float sr) {
        sr_ = sr;
        line_[0].prepare(static_cast<unsigned>(sr * 0.03f) + 8u);
        line_[1].prepare(static_cast<unsigned>(sr * 0.03f) + 8u);
        for (auto& t : tone_) t.setHz(9000.0f, 1.0f / sr);
        reset();
    }
    void reset() { for (auto& l : line_) l.clear(); for (auto& t : tone_) t.reset(); phase_ = 0; }
    // rate in Hz, centre/depth in ms, wet 0..1.
    void set(float rateHz, float centreMs, float depthMs, float wet) {
        inc_ = static_cast<std::uint32_t>(clampf(rateHz / sr_, 0.0f, 0.01f) * 4294967296.0f);
        centre_ = clampf(centreMs, 0.5f, 25.0f) * 0.001f * sr_;
        depth_ = std::min(clampf(depthMs, 0.0f, 10.0f) * 0.001f * sr_, centre_ - 2.0f);
        if (depth_ < 0.0f) depth_ = 0.0f;
        wet_ = wet;
    }
    void process(float& l, float& r) {
        line_[0].write(l);
        line_[1].write(r);
        phase_ += inc_;
        const float s = static_cast<float>(static_cast<std::int32_t>(phase_)) * (1.0f / 2147483648.0f);
        const float tri = 2.0f * (s < 0.0f ? -s : s) - 1.0f;
        const float wl = tone_[0].lp(line_[0].read(centre_ + depth_ * tri));
        const float wr = tone_[1].lp(line_[1].read(centre_ - depth_ * tri));
        const float dry = 1.0f - 0.35f * wet_;
        l = l * dry + wl * wet_ * 0.8f;
        r = r * dry + wr * wet_ * 0.8f;
    }

private:
    DelayLine line_[2];
    OnePole tone_[2];
    float sr_ = 44100.0f, centre_ = 200.0f, depth_ = 60.0f, wet_ = 0.0f;
    std::uint32_t phase_ = 0, inc_ = 0;
};

class Phaser {
public:
    void prepare(float sr) { sr_ = sr; reset(); }
    void reset() { for (auto& s : z_) for (float& v : s) v = 0.0f; fb_[0] = fb_[1] = 0.0f; phase_ = 0; }
    void set(float rateHz, float depth, float feedback, float wet) {
        inc_ = static_cast<std::uint32_t>(clampf(rateHz * kEvery / sr_, 0.0f, 0.1f) * 4294967296.0f);
        depth_ = depth; feedback_ = feedback; wet_ = wet;
    }
    void process(float& l, float& r) {
        if (tickCount_-- == 0) {
            tickCount_ = kEvery - 1;
            phase_ += inc_;
            for (unsigned c = 0; c < 2; ++c) {
                const float m = sinPhase(phase_ + (c != 0 ? 0x40000000u : 0u));
                const float g = tanPi(clampf(620.0f * exp2Fast(2.1f * depth_ * m) / sr_, 0.0005f, 0.3f));
                a_[c] = (g - 1.0f) / (g + 1.0f);
            }
        }
        l = side(0, l);
        r = side(1, r);
    }

private:
    static constexpr unsigned kEvery = 16;
    float side(unsigned c, float x) {
        const float a = a_[c];
        float v = x + feedback_ * fb_[c];
        for (float& z : z_[c]) { const float y = a * v + z; z = v - a * y; v = y; }
        fb_[c] = satCubic(v);
        return x + (v - x) * 0.5f * wet_;
    }
    float z_[2][6] = {};
    float fb_[2] = {}, a_[2] = {-0.9f, -0.9f};
    float sr_ = 44100.0f, depth_ = 0.7f, feedback_ = 0.5f, wet_ = 0.0f;
    std::uint32_t phase_ = 0, inc_ = 0;
    unsigned tickCount_ = 0;
};

class StereoDelay {
public:
    static constexpr float kMaxSeconds = 1.0f;
    void prepare(float sr) {
        sr_ = sr;
        for (auto& l : line_) l.prepare(static_cast<unsigned>(sr * kMaxSeconds) + 64u);
        slew_ = 1.0f - exp2Fast(-1.4427f / (0.12f * sr));
        for (auto& t : lp_) t.setHz(4800.0f, 1.0f / sr);
        for (auto& t : hp_) t.setHz(130.0f, 1.0f / sr);
        reset();
    }
    void reset() {
        for (auto& l : line_) l.clear();
        for (auto& t : lp_) t.reset();
        for (auto& t : hp_) t.reset();
        cur_ = target_;
    }
    void set(float seconds, float feedback, float wet) {
        target_ = clampf(seconds, 0.005f, kMaxSeconds) * sr_;
        feedback_ = clampf(feedback, 0.0f, 0.95f);
        wet_ = wet;
    }
    float seconds() const { return target_ / sr_; }
    float feedback() const { return feedback_; }
    void process(float& l, float& r) {
        cur_ += (target_ - cur_) * slew_;
        const float a = line_[0].read(cur_), b = line_[1].read(cur_);
        const float fa = hp_[0].hp(lp_[0].lp(a)), fb = hp_[1].hp(lp_[1].lp(b));
        // Ping-pong: the input enters on the left line, the lines feed each other.
        line_[0].write(satCubic(0.5f * (l + r) + fb * feedback_));
        line_[1].write(satCubic(fa * (0.25f + 0.75f * feedback_) * 1.0f));
        l += a * wet_;
        r += b * wet_;
    }

private:
    DelayLine line_[2];
    OnePole lp_[2], hp_[2];
    float sr_ = 44100.0f, cur_ = 8000.0f, target_ = 8000.0f, slew_ = 0.001f, feedback_ = 0.3f, wet_ = 0.0f;
};

class FdnReverb {
public:
    static constexpr unsigned kLines = 8;
    void prepare(float sr) {
        sr_ = sr;
        static constexpr float kMs[kLines] = {29.7f, 34.3f, 39.1f, 43.7f, 50.3f, 56.9f, 63.1f, 71.9f};
        for (unsigned i = 0; i < kLines; ++i) {
            len_[i] = static_cast<unsigned>(kMs[i] * 0.001f * sr) | 1u;
            line_[i].prepare(len_[i] + 32u);
        }
        static constexpr float kApMs[4] = {4.77f, 7.11f, 5.23f, 8.37f};
        for (unsigned i = 0; i < 4; ++i) {
            apLen_[i] = static_cast<unsigned>(kApMs[i] * 0.001f * sr) | 1u;
            ap_[i].prepare(apLen_[i] + 2u);
        }
        inHp_.setHz(140.0f, 1.0f / sr);
        reset();
    }
    void reset() {
        for (auto& l : line_) l.clear();
        for (auto& a : ap_) a.clear();
        for (float& z : z_) z = 0.0f;
        inHp_.reset();
        lfo_ = 0;
    }
    // size 0..1 -> RT60 about 0.5..9 s; damp 0..1.
    void set(float size, float damp, float wet) {
        rt60_ = 0.5f * exp2Fast(4.17f * clampf(size, 0.0f, 1.0f));
        for (unsigned i = 0; i < kLines; ++i)
            g_[i] = exp2Fast(-9.965784f * static_cast<float>(len_[i]) / (rt60_ * sr_)); // -60 dB at rt60
        damp_ = 0.75f - 0.6f * clampf(damp, 0.0f, 1.0f);
        wet_ = wet;
    }
    float rt60() const { return rt60_; }
    void process(float& l, float& r) {
        float in = 0.35f * inHp_.hp(l + r);
        in = allpass(0, in);
        in = allpass(1, in);
        const float inL = allpass(2, in), inR = allpass(3, in);
        lfo_ += 58000u; // ~0.6 Hz: slow chorusing of two lines kills metallic ringing
        const float m = 6.0f + 5.0f * sinPhase(lfo_);
        float x[kLines];
        x[0] = line_[0].read(static_cast<float>(len_[0]) + m);
        x[5] = line_[5].read(static_cast<float>(len_[5]) + 12.0f - m);
        for (unsigned i : {1u, 2u, 3u, 4u, 6u, 7u}) x[i] = line_[i].readInt(len_[i]);
        float sum = 0.0f;
        for (unsigned i = 0; i < kLines; ++i) {
            z_[i] += (x[i] * g_[i] - z_[i]) * damp_;
            x[i] = z_[i];
            sum += x[i];
        }
        sum *= 2.0f / static_cast<float>(kLines); // Householder reflection
        for (unsigned i = 0; i < kLines; ++i) line_[i].write(x[i] - sum + ((i & 1u) ? inR : inL));
        l += wet_ * (x[0] - x[2] + x[4] - x[6]);
        r += wet_ * (x[1] - x[3] + x[5] - x[7]);
    }

private:
    float allpass(unsigned i, float x) {
        const float d = ap_[i].readInt(apLen_[i] - 1u);
        const float v = x - 0.6f * d;
        ap_[i].write(v);
        return d + 0.6f * v;
    }
    DelayLine line_[kLines], ap_[4];
    unsigned len_[kLines] = {}, apLen_[4] = {};
    float z_[kLines] = {}, g_[kLines] = {};
    OnePole inHp_;
    float sr_ = 44100.0f, damp_ = 0.4f, wet_ = 0.0f, rt60_ = 2.0f;
    std::uint32_t lfo_ = 0;
};

} // namespace zero::dsp
