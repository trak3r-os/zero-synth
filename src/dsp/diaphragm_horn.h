// ZERO-OS — compressed-air diaphragm horn (air horn, truck, locomotive, ship).
// Mechanism: air from a bottle fills a small chamber behind a thin disc that
// rests on the throat of a flared pipe. The pressure lifts the disc, a puff
// escapes into the pipe, travels to the bell, partly returns and lifts the disc
// again exactly when the next puff is due. So the pipe sets the pitch, the
// chamber pressure sets the loudness and how violently the disc snaps, and the
// blare (a pulse train that is flat over the first ten harmonics) is not drawn
// anywhere: it comes out of the loop.
//
//   chamber  one pressure state, filled through a hose, emptied by the puffs
//   disc     mass-spring-damper with a hard seat, driven by chamber + throat
//   valve    flow = opening * sqrt(pressure drop), solved against the pipe
//   pipe     one delay line per bell with a band-limited reflection
//   bell     what is not reflected radiates: a high-pass, louder upwards
//
// A free-running loop would be out of tune by the inertia of the disc, which
// depends on everything. The horn measures its own period at every opening and
// trims the pipe, as a horn tuner does with the real ones: the mean pitch is
// the requested one within a few cents while each puff keeps its irregularity.
//
// Real-time: prepare() allocates; render() is about 35 multiplies per sample plus a
// square root while the disc is open, no libm, one division per period.
#pragma once

#include "dsp/fast_math.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace zero::dsp {

struct HornTone {
    float bright = 1.0f;   // reflection and radiation corner, 1 = hand-held trumpet
    float preload = 0.15f; // spring that keeps the disc on its seat
    float buzz = 0.0f;     // loose disc: uneven puffs and seat rattle
    float air = 0.02f;     // turbulence of the jet
    float scoop = 0.0f;    // semitones below pitch at zero pressure
};

class DiaphragmHorn {
public:
    void prepare(float sampleRate, float lowestHz) {
        sr_ = sampleRate;
        invSr_ = 1.0f / sampleRate;
        unsigned size = 64;
        while (static_cast<float>(size) < 1.5f * sampleRate / lowestHz + 8.0f) size <<= 1u;
        pipe_.assign(size, 0.0f);
        mask_ = size - 1u;
        reset();
    }
    void reset() {
        for (float& v : pipe_) v = 0.0f;
        chamber_ = disc_ = speed_ = lp_ = hp_ = rad_ = 0.0f;
        trim_ = 0.994f;
        built_ = 0.0f;
        fraction_ = 0.0f;
        since_ = 0;
        open_ = odd_ = false;
        jitter_ = 0.0f;
        end_ = 0.0f;
        still_ = 0;
        primed_ = false;
        tonedHz_ = 0.0f;
    }
    void seed(std::uint32_t s) { rng_.seed(s); }
    // A new blast: the opening valve slams the air against the disc. Without that
    // first puff a low horn needs a tenth of a second to talk itself into it.
    void strike(float pressure) {
        speed_ += 1.4f * pressure;
        if (chamber_ < 1.1f * pressure) chamber_ = 1.1f * pressure;
    }

    // Control rate, before render(). `supply` is the bottle pressure at the
    // hose (speaks from about 0.55, 1 = full, 2 = brutal), `nominal` the supply
    // at which the horn is in tune, `invSamples` = 1 / samples until the next call.
    void control(float hz, float supply, float nominal, const HornTone& t, float invSamples) {
        supply_ = supply;
        const float left = std::fabs(lp_) + std::fabs(end_) + chamber_;
        still_ = left < 1.0e-3f ? still_ + 1u : 0u;
        // The pitch follows the pressure that has built up behind the disc: a
        // rise of some 60 ms that one hears as the "yelp" of an air horn. It
        // falls faster, the valve lets go at once.
        const float pressure = supply / nominal;
        built_ += (pressure - built_) * clampf((pressure > built_ ? 32.0f : 90.0f) * invSr_ / invSamples, 0.0f, 1.0f);
        const float missing = clampf(1.0f - built_, 0.0f, 1.0f);
        if (missing > 0.002f) hz *= exp2Fast(-t.scoop * missing * (1.0f / 12.0f));
        hz = clampf(hz, 1.45f * sr_ / static_cast<float>(mask_ + 1u), 0.115f * sr_);
        period_ = sr_ / hz;
        invPeriod_ = hz * invSr_;
        // Everything below only shapes the tone: refresh it when the pitch has moved by a third of a semitone.
        if (hz > tonedHz_ * 1.02f || hz < tonedHz_ * 0.98f || t.bright != bright_) {
            tonedHz_ = hz;
            bright_ = t.bright;
            const float size = hz * (1.0f / 330.0f); // everything scales with the horn
            const float corner = std::sqrt(size) * (1.0f + 0.6f * clampf(size - 2.0f, 0.0f, 1.0f)); // small horns are shrill
            cLp_ = onePole(6200.0f * t.bright * corner);
            cHp_ = onePole(0.2f * hz);
            cRad_ = onePole(1500.0f * t.bright * corner);
            wd_ = clampf(kTwoPi * 3.23f * hz * invSr_, 0.0f, 0.9f);
            fill_ = clampf(486.0f * size * invSr_, 0.0f, 0.2f);
            drain_ = clampf(554.0f * size * invSr_, 0.0f, 0.2f);
        }
        preload_ = t.preload;
        buzz_ = t.buzz;
        air_ = t.air;
        const float length = clampf(period_ * trim_ - 1.0f, 2.0f, static_cast<float>(mask_ - 2u));
        const std::int32_t target = static_cast<std::int32_t>(length * 65536.0f);
        if (!primed_) { length_ = target; primed_ = true; }
        lengthInc_ = static_cast<std::int32_t>(static_cast<float>(target - length_) * invSamples);
    }

    // Adds gain * sound to out. The pipe is longer than a chunk, so all that
    // comes back from it is known in advance: three short loops with few
    // dependencies run almost twice as fast on the VFP11 as one long one.
    void render(float* out, unsigned n, float gain) {
        while (n > 0) {
            unsigned m = static_cast<unsigned>(length_ >> 16);
            m = m < 3u ? 1u : m - 1u; // never read what this chunk will write
            m = m < kChunk ? m : kChunk;
            m = m < n ? m : n;
            chunk(out, m, gain);
            out += m;
            n -= m;
        }
    }

    bool silent() const { return still_ > 24u; } // no pressure and no wave left
    float chamber() const { return chamber_; }

private:
    static constexpr float kBell = 0.97f;   // reflection at the bell
    static constexpr float kThroat = 4.07f; // throat pressure on the disc
    float onePole(float hz) const { return 1.0f - exp2Fast(-9.0647203f * clampf(hz * invSr_, 0.0f, 0.45f)); }

    static constexpr unsigned kChunk = 16;
    void chunk(float* out, unsigned n, float gain) {
        const unsigned mask = mask_;
        float* const pipe = pipe_.data();
        float end[kChunk], back[kChunk], sound[kChunk];
        {   // Wave coming back down the pipe.
            const unsigned pos = pos_;
            std::int32_t length = length_;
            const std::int32_t inc = lengthInc_;
#pragma GCC unroll 4
            for (unsigned i = 0; i < n; ++i) {
                length += inc;
                const std::uint32_t at = pos + i - (static_cast<std::uint32_t>(length) >> 16);
                const float a = pipe[at & mask], b = pipe[(at - 1u) & mask];
                end[i] = a + (b - a) * (static_cast<float>(length & 0xffff) * (1.0f / 65536.0f));
            }
            length_ = length;
        }
        {   // Bell: what is not reflected radiates.
            // y = keep * y + c * x: one operation in the recursion instead of two.
            float lp = lp_, hp = hp_, rad = rad_;
            const float cLp = cLp_, cHp = cHp_, cRad = cRad_;
            const float kLp = 1.0f - cLp, kHp = 1.0f - cHp, kRad = 1.0f - cRad;
#pragma GCC unroll 2
            for (unsigned i = 0; i < n; ++i) {
                const float x = end[i];
                lp = kLp * lp + cLp * x;
                rad = kRad * rad + cRad * x;
                hp = kHp * hp + cHp * lp;
                sound[i] = x - rad;
                back[i] = kBell * (lp - hp);
            }
            lp_ = lp; hp_ = hp; rad_ = rad;
            end_ = end[n - 1u];
        }
        // Disc and valve.
        unsigned pos = pos_;
        float pc = chamber_, y = disc_, v = speed_;
        const float wd = wd_, supply = supply_, fill = fill_, drain = drain_, air = air_, rattle = 0.35f * buzz_;
        float seat = preload_ * (1.0f + jitter_);
        for (unsigned i = 0; i < n; ++i) {
            const float in = back[i];
            v += wd * ((pc - seat) + (kThroat * in - y) - 1.31f * v);
            pc += (supply - pc) * fill;
            y += wd * v;
            float jet = in;
            if (y > 0.0f) {
                if (y > 1.5f) { // end stop
                    y = 1.5f;
                    v *= 0.3f;
                }
                // Valve: a soft corner, then flow against its own pressure in the throat.
                const float h = y < 0.18f ? y * y * 2.7777778f : y - 0.09f;
                const float drop = pc - 2.0f * in;
                if (drop > 0.0f) {
                    const float flow = 0.5f * h * (std::sqrt(h * h + 4.0f * drop) - h);
                    jet += flow * (1.0f + air * rng_.next());
                    pc -= flow * drain;
                    if (pc < 0.0f) pc = 0.0f;
                }
                if (!open_ && h > 0.02f) {
                    opened(h, i);
                    seat = preload_ * (1.0f + jitter_);
                }
                last_ = h;
            } else if (y < -0.02f) { // seat
                sound[i] += rattle * v * rng_.next();
                y = -0.02f;
                v *= -0.3f;
                open_ = false;
                last_ = 0.0f;
            }
            pos = (pos + 1u) & mask;
            pipe[pos] = jet;
        }
        pos_ = pos;
        since_ += static_cast<int>(n);
        chamber_ = pc; disc_ = y; speed_ = v;
#pragma GCC unroll 4
        for (unsigned i = 0; i < n; ++i) out[i] += sound[i] * gain;
    }

    // The disc lifted off at sample `i` of the running block.
    void opened(float h, unsigned i) {
        open_ = true;
        const float fraction = (0.02f - last_) / (h - last_ + 1.0e-9f); // between the previous sample and this one
        const float error = (static_cast<float>(since_ + static_cast<int>(i)) + fraction - fraction_) * invPeriod_ - 1.0f;
        if (error > -0.35f && error < 0.35f) trim_ = clampf(trim_ * (1.0f - 0.15f * error), 0.7f, 1.2f);
        since_ = -static_cast<int>(i);
        fraction_ = fraction;
        // A loose disc never lands the same way twice, and tends to alternate.
        odd_ = !odd_;
        jitter_ = buzz_ * (0.5f * rng_.next() + (odd_ ? 0.35f : -0.35f));
    }

    std::vector<float> pipe_;
    unsigned mask_ = 0, pos_ = 0;
    float sr_ = 44100.0f, invSr_ = 1.0f / 44100.0f;
    float chamber_ = 0.0f, disc_ = 0.0f, speed_ = 0.0f, lp_ = 0.0f, hp_ = 0.0f, rad_ = 0.0f;
    float supply_ = 0.0f, period_ = 100.0f, invPeriod_ = 0.01f, trim_ = 0.994f;
    float cLp_ = 0.5f, cHp_ = 0.01f, cRad_ = 0.2f, wd_ = 0.1f, fill_ = 0.003f, drain_ = 0.02f;
    float preload_ = 0.25f, buzz_ = 0.0f, air_ = 0.0f, jitter_ = 0.0f;
    std::int32_t length_ = 0, lengthInc_ = 0;
    float built_ = 0.0f;
    float last_ = 0.0f, fraction_ = 0.0f, end_ = 0.0f;
    unsigned still_ = 0;
    float tonedHz_ = 0.0f, bright_ = 0.0f;
    int since_ = 0;
    bool open_ = false, odd_ = false, primed_ = false;
    NoiseGen rng_;
};

} // namespace zero::dsp
