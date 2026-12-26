// ZERO-OS — the two machines behind a dub mix: a worn tape echo and a spring
// tank. Buffers are allocated in prepare(); processing is block based (16
// samples or less), without libm, and mostly integer: the ARM11 multiplies
// integers faster than it moves floats around.
//
//   DubEcho     a loop of tape with a fixed number of cells. The TIME knob is
//               the motor: turning it changes the speed of the tape under the
//               heads, so everything already recorded changes pitch and stays
//               there, as on the real thing (a digital delay with a moving read
//               pointer only bends while the knob turns). Every pass goes
//               through the same band-limiting and saturating record amplifier:
//               repeats get darker, and above 100 % feedback the loop sings by
//               itself at a level set by the tape, for ever and never louder.
//   SpringTank  two springs. A spring is dispersive: treble needs several times
//               longer than bass to cross it. A long chain of all-pass sections
//               inside the loop gives each bounce that rising "drip" chirp.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_filter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace zero::dsp {

class DubEcho {
public:
    static constexpr float kMinSeconds = 0.04f, kMaxSeconds = 1.2f;
    static constexpr float kLoopCells = 30000.0f; // record head to last play head

    enum class Heads : std::uint8_t { Single, Dotted, Triplet, Four };

    struct Settings {
        float seconds = 0.375f;
        float feedback = 0.5f; // 1 = every repeat as loud as the last one
        float toneHz = 3000.0f, lowCutHz = 150.0f;
        float wow = 0.2f;
        float width = 0.5f;    // 0 = mono
        Heads heads = Heads::Single;
    };

    void prepare(float sampleRate) {
        sr_ = sampleRate;
        invSr_ = 1.0f / sampleRate;
        tape_.assign(kCells, 0);
        dirty_ = false;
        reset();
    }
    void reset() {
        if (dirty_) std::fill(tape_.begin(), tape_.end(), std::int16_t{0});
        dirty_ = false;
        pos_ = 0;
        lp_.reset();
        hp_.reset();
        last_ = 0.0f;
        speed_ = -1.0f;
        level_ = 0.0f;
        quiet_ = 0;
        wowPhase_ = flutterPhase_ = 0;
        drift_ = 0.0f;
        rng_.seed(77);
    }

    // Control rate; `n` samples until the next call.
    void control(const Settings& s, unsigned n) {
        const float inv = 1.0f / static_cast<float>(n);
        const float dt = static_cast<float>(n) * invSr_;
        const float seconds = clampf(s.seconds, kMinSeconds, kMaxSeconds);
        // The motor needs about 90 ms to change speed.
        const float want = kLoopCells * invSr_ / seconds;
        const bool first = speed_ < 0.0f;
        if (first) speed_ = want;
        else speed_ += (want - speed_) * clampf(dt * (1.0f / 0.09f), 0.0f, 1.0f);
        // Wow of the capstan, flutter of the rollers, and tape creep.
        wowPhase_ += static_cast<std::uint32_t>(0.71f * dt * 4294967296.0f);
        flutterPhase_ += static_cast<std::uint32_t>(6.3f * dt * 4294967296.0f);
        drift_ += (rng_.next() - drift_) * dt * 2.0f;
        const float w = s.wow * (0.0075f * sinPhase(wowPhase_) + 0.0022f * sinPhase(flutterPhase_) + 0.05f * drift_);
        const float cells = speed_ * (1.0f + w);
        inc_ = static_cast<std::uint32_t>(cells * kOne);
        if (inc_ < 1024u) inc_ = 1024u;
        invInc_ = 1.0f / static_cast<float>(inc_);

        const float lo = clampf(s.lowCutHz, 20.0f, 1500.0f), hi = clampf(s.toneHz, 300.0f, 0.4f * sr_);
        constexpr float kReso = 0.45f;
        lp_.set(hi, kReso, invSr_, inv);
        hp_.setHz(lo, invSr_);
        // Make-up for the loss of the filters at their loudest frequency, so
        // that 100 % feedback really is the border of self-oscillation.
        const float r2 = std::min(1.0f, lo / hi); // (centre / hi)^2
        const float k = 2.0f - 1.96f * kReso;
        const float a = 1.0f - r2;
        const float loss2 = (a * a + k * k * r2) * (1.0f + r2);
        const float feedback = s.feedback * std::sqrt(loss2);
        if (first) feedback_.snap(feedback);
        feedback_.to(feedback, inv);

        const float spread = clampf(0.011f * s.width / seconds, 0.0f, 0.2f);
        tapL_ = distance(1.0f);
        tapR_ = distance(1.0f - spread);
        heads_ = s.heads;
        switch (heads_) {
        case Heads::Single: break;
        case Heads::Dotted: extra_[0] = distance(0.75f); break;
        case Heads::Triplet: extra_[0] = distance(1.0f / 3.0f); extra_[1] = distance(2.0f / 3.0f); break;
        case Heads::Four: extra_[0] = distance(0.25f); extra_[1] = distance(0.5f); extra_[2] = distance(0.75f); break;
        }
        side_ = clampf(s.width, 0.0f, 1.0f);
    }

    // in: what is sent to the tape. The repeats are ADDED to l/r scaled by gain.
    void process(const float* in, float* l, float* r, unsigned n) {
        float peak = 0.0f;
        const float a = 0.5f + 0.5f * side_, b = 1.0f - a;
        for (unsigned i = 0; i < n; ++i) {
            const float main = read(tapL_);
            float x = main, y = read(tapR_);
            switch (heads_) {
            case Heads::Single: break;
            case Heads::Dotted: { const float e = 0.7f * read(extra_[0]); x += a * e; y += b * e; break; }
            case Heads::Triplet: {
                const float e = 0.6f * read(extra_[0]), f = 0.75f * read(extra_[1]);
                x += b * e + a * f;
                y += a * e + b * f;
                break;
            }
            case Heads::Four: {
                const float e = 0.45f * read(extra_[0]), f = 0.6f * read(extra_[1]), g = 0.75f * read(extra_[2]);
                x += a * e + 0.7f * f + b * g;
                y += b * e + 0.7f * f + a * g;
                break;
            }
            }
            lp_.tick(in[i] + feedback_.next() * main);
            const float rec = satCubic(hp_.hp(lp_.lp));
            record(rec);
            l[i] += x;
            r[i] += y;
            const float m = std::fabs(rec) + std::fabs(x);
            if (m > peak) peak = m;
        }
        level_ = peak > level_ ? peak : level_ * 0.98f;
        if (peak > 1.5e-4f) { quiet_ = 0; dirty_ = true; }
        else if (quiet_ < 0x7fffffffu - n) quiet_ += n;
    }
    // Nothing audible left anywhere on the tape.
    bool silent() const { return !dirty_ || static_cast<float>(quiet_) > 1.3f * sr_ * loopSeconds() + 64.0f; }
    float level() const { return level_; }
    float loopSeconds() const { return speed_ > 0.0f ? kLoopCells * invSr_ / speed_ : kMaxSeconds; }

private:
    static constexpr unsigned kCells = 32768; // 15 bits of cell + 17 bits of fraction = one uint32 turn
    static constexpr float kOne = 131072.0f;
    static std::uint32_t distance(float fraction) { return static_cast<std::uint32_t>(fraction * kLoopCells) << 17; }

    float read(std::uint32_t tap) const {
        const std::uint32_t p = pos_ - tap;
        const std::uint32_t c = p >> 17;
        const std::int32_t a = tape_[c], b = tape_[(c + 1u) & (kCells - 1u)];
        const std::int32_t f = static_cast<std::int32_t>((p >> 2) & 0x7fffu);
        return static_cast<float>(a * 32768 + (b - a) * f) * (1.0f / 1073741824.0f);
    }
    void record(float x) {
        const std::uint32_t from = pos_;
        pos_ += inc_;
        std::uint32_t cell = from >> 17;
        const std::uint32_t end = pos_ >> 17;
        if (cell != end) {
            // Every cell that passed under the head gets the interpolated input.
            const float slope = (x - last_) * invInc_ * 268435456.0f;
            const float first = kOne - static_cast<float>(from & 0x1ffffu);
            std::int32_t v = static_cast<std::int32_t>(last_ * 268435456.0f + slope * first);
            const std::int32_t step = static_cast<std::int32_t>(slope * kOne);
            do {
                cell = (cell + 1u) & (kCells - 1u);
                // Towards zero: a fading tail really reaches silence.
                tape_[cell] = static_cast<std::int16_t>((v + ((v >> 31) & 0x1fff)) >> 13);
                v += step;
            } while (cell != end);
        }
        last_ = x;
    }

    std::vector<std::int16_t> tape_;
    float sr_ = 44100.0f, invSr_ = 1.0f / 44100.0f;
    std::uint32_t pos_ = 0, inc_ = 131072u;
    float invInc_ = 1.0f / 131072.0f, speed_ = -1.0f, last_ = 0.0f;
    std::uint32_t tapL_ = 0, tapR_ = 0, extra_[3] = {};
    Heads heads_ = Heads::Single;
    float side_ = 0.5f;
    Ramp feedback_;
    SvfFilter lp_;
    OnePole hp_;
    std::uint32_t wowPhase_ = 0, flutterPhase_ = 0;
    float drift_ = 0.0f;
    NoiseGen rng_;
    float level_ = 0.0f;
    unsigned quiet_ = 0;
    bool dirty_ = false;
};

class SpringTank {
public:
    static constexpr unsigned kBlock = 16; // process() takes exactly this many samples

    void prepare(float sampleRate) {
        // The springs carry nothing above 4 kHz: run them near 11 kHz.
        hop_ = sampleRate > 70000.0f ? 8u : (sampleRate > 40000.0f ? 4u : 2u);
        rate_ = sampleRate / static_cast<float>(hop_);
        for (Spring& s : spring_) s.line.assign(kLine, 0);
        for (OnePole& f : in_) f.setHz(3300.0f, 1.0f / sampleRate);
        for (OnePole& f : out_) f.setHz(3600.0f, 1.0f / sampleRate);
        thumpLp_.setHz(900.0f, 1.0f / sampleRate);
        inHp_.setHz(110.0f, 1.0f / sampleRate);
        invSr_ = 1.0f / sampleRate;
        dirty_ = true;
        reset();
    }
    void reset() {
        if (dirty_)
            for (Spring& s : spring_) {
                std::fill(s.line.begin(), s.line.end(), 0);
                std::fill(&s.history[0][0], &s.history[0][0] + (kStages + 1) * kStretch, 0);
                s.damp = 0;
                s.offset = s.toward = 0;
                s.lastOut = 0.0f;
            }
        dirty_ = false;
        pos_ = 0;
        for (OnePole& f : in_) f.reset();
        for (OnePole& f : out_) f.reset();
        thumpLp_.reset();
        inHp_.reset();
        kick_ = 0.0f;
        quiet_ = 0;
        rng_.seed(31);
        wander_ = 0;
    }
    // size 0..1 = 24..58 ms from end to end; drip 0..1 = dispersion;
    // decay 0..1 = 0.5..6 s.
    void set(float size, float drip, float decay) {
        const float a = 0.30f + 0.5f * clampf(drip, 0.0f, 1.0f);
        spring_[0].a = static_cast<std::int32_t>(a * 2147483647.0f);
        spring_[1].a = static_cast<std::int32_t>(a * 0.94f * 2147483647.0f);
        const float t = 0.024f + 0.034f * clampf(size, 0.0f, 1.0f);
        const float rt = 0.5f * exp2Fast(3.6f * clampf(decay, 0.0f, 1.0f));
        for (unsigned i = 0; i < 2; ++i) {
            const float seconds = i == 0 ? t : t * 0.837f;
            spring_[i].transit = std::max(kBlock + 2u, static_cast<unsigned>(seconds * rate_));
            const float g = std::min(0.93f, exp2Fast(-9.965784f * 2.0f * seconds / rt)); // -60 dB at rt
            spring_[i].gain = -static_cast<std::int32_t>(g * 2147483647.0f);
        }
    }
    // A fist on the lid: the springs clash.
    void kick(float amount) { kick_ = std::max(kick_, amount); }

    void process(const float* in, float* l, float* r) {
        std::int32_t x[kBlock];
        const unsigned m = kBlock / hop_;
        float peak = 0.0f, sum = 0.0f;
        for (unsigned i = 0, k = 0; i < kBlock; ++i) {
            float v = inHp_.hp(in[i]);
            if (kick_ > 1.0e-4f) {
                kick_ *= kickCoef();
                v += thumpLp_.lp(rng_.next()) * kick_ * 14.0f;
            }
            v = in_[2].lp(in_[1].lp(in_[0].lp(satCubic(v))));
            const float a = std::fabs(v);
            if (a > peak) peak = a;
            sum += v;
            if (((i + 1u) & (hop_ - 1u)) == 0u) {
                x[k++] = static_cast<std::int32_t>(sum * (kScale / static_cast<float>(hop_)));
                sum = 0.0f;
            }
        }
        // Tiny wandering of the transit time, one sample at most: no two
        // springs hang still. It glides, a jump inside the loop would tick.
        if (++wander_ >= 400u) {
            wander_ = 0;
            for (Spring& s : spring_) s.toward = static_cast<std::int32_t>(rng_.nextU32() >> 1);
        }
        float* out[2] = {l, r};
        for (unsigned c = 0; c < 2; ++c) {
            Spring& s = spring_[c];
            s.offset += (s.toward - s.offset) >> 6;
            std::int32_t y[kBlock], w[kBlock];
            for (unsigned k = 0; k < m; ++k) {
                y[k] = s.line[(pos_ + k - s.transit) & (kLine - 1u)];
                const unsigned far = pos_ + k - 2u * s.transit;
                const std::int32_t near = s.line[far & (kLine - 1u)];
                const std::int32_t back = near + mul(s.line[(far - 1u) & (kLine - 1u)] - near, s.offset);
                s.damp += mul(back - s.damp, 1500000000);
                w[k] = x[k] + mul(s.damp, s.gain);
            }
            chain(s, w, m);
            for (unsigned k = 0; k < m; ++k) s.line[(pos_ + k) & (kLine - 1u)] = w[k];
            // Back to full rate.
            float prev = s.lastOut;
            const float step = 1.0f / static_cast<float>(hop_);
            unsigned i = 0;
            for (unsigned k = 0; k < m; ++k) {
                const float v = static_cast<float>(y[k]) * (1.0f / kScale);
                const float d = (v - prev) * step;
                for (unsigned h = 0; h < hop_; ++h) {
                    prev += d;
                    const float o = out_[c + 2u].lp(out_[c].lp(prev));
                    out[c][i++] = o;
                    const float a = std::fabs(o);
                    if (a > peak) peak = a;
                }
                prev = v;
            }
            s.lastOut = prev;
        }
        pos_ = (pos_ + m) & (kLine - 1u);
        if (peak > 1.0e-4f) { quiet_ = 0; dirty_ = true; }
        else if (quiet_ < 1u << 24) ++quiet_;
    }
    bool silent() const { return !dirty_ || (kick_ < 1.0e-4f && static_cast<float>(quiet_ * kBlock) * invSr_ > 0.15f); }

private:
    static constexpr unsigned kStages = 44, kStretch = 2, kLine = 2048;
    static constexpr float kScale = 33554432.0f; // 2^25: 64 times headroom
    struct Spring {
        std::vector<std::int32_t> line;
        std::int32_t history[kStages + 1][kStretch] = {}; // last samples between the sections
        std::int32_t a = 0, gain = 0, damp = 0;
        std::int32_t toward = 0, offset = 0; // 0..1 sample, Q31
        unsigned transit = 800;
        float lastOut = 0.0f;
    };
    static std::int32_t mul(std::int32_t x, std::int32_t q31) {
        return static_cast<std::int32_t>((static_cast<std::int64_t>(x) * q31) >> 32) * 2;
    }
    float kickCoef() const { return 1.0f - 260.0f * invSr_; } // 4 ms thump

    // y[n] = x[n-2] + a (x[n] - y[n-2]): all-pass, slowest at a quarter of the
    // rate (2.8 kHz). Even and odd samples are independent, which suits the
    // pipeline; the output history of a section is the input history of the next.
    static void chain(Spring& s, std::int32_t* w, unsigned m) {
        const std::int32_t a = s.a;
        std::int32_t x0 = s.history[0][0], x1 = s.history[0][1];
        for (unsigned j = 0; j < kStages; ++j) {
            std::int32_t y0 = s.history[j + 1][0], y1 = s.history[j + 1][1];
            const std::int32_t next0 = y0, next1 = y1;
            const std::int32_t last0 = w[m - 2u], last1 = w[m - 1u];
            for (unsigned k = 0; k < m; k += 2u) {
                const std::int32_t in0 = w[k], in1 = w[k + 1u];
                const std::int32_t t0 = mul(in0 - y0, a), t1 = mul(in1 - y1, a);
                y0 = x0 + t0;
                y1 = x1 + t1;
                w[k] = y0;
                w[k + 1u] = y1;
                x0 = in0;
                x1 = in1;
            }
            s.history[j][0] = last0;
            s.history[j][1] = last1;
            x0 = next0;
            x1 = next1;
        }
        s.history[kStages][0] = w[m - 2u];
        s.history[kStages][1] = w[m - 1u];
    }

    Spring spring_[2];
    OnePole in_[3], out_[4], thumpLp_, inHp_;
    float rate_ = 11025.0f, invSr_ = 1.0f / 44100.0f, kick_ = 0.0f;
    unsigned hop_ = 4, pos_ = 0, quiet_ = 0, wander_ = 0;
    bool dirty_ = true;
    NoiseGen rng_;
};

} // namespace zero::dsp
