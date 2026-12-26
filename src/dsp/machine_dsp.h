// ZERO-OS — building blocks shared by the machine simulators (motor, rotor).
// No allocation after prepare(), no libm per sample, no shared state.
//
//   Modes<N>   struck metal: a bank of exact two-pole resonators.
//   BusGlue    level rider: a machine is 40 dB louder at full load than at
//              idle, a recording of it is not.
//   FlyBy      the listener stands still and the machine moves: Doppler ratio,
//              distance loss, air absorption, panning with interaural delay and
//              the comb of the ground reflection that sweeps as it passes.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/fx.h"
#include "dsp/va_filter.h"

#include <cmath>
#include <cstdint>

namespace zero::dsp {

inline float cosTurns(float t) { // cos(2*pi*t), t in [0, 0.5]
    t += 0.25f;
    return sinTurnsBipolar(t > 0.5f ? t - 1.0f : t);
}

// Plain two-pole filter for whole chunks: coefficients stay put for the chunk,
// state lives in registers, no saturation. Meant for slowly moving cutoffs.
struct ChunkSvf {
    float z1 = 0.0f, z2 = 0.0f;
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
    void reset() { z1 = z2 = 0.0f; }
    void set(float hz, float damping, float invSr) { // damping 2 = no peak, small = resonant
        const float g = tanPi(clampf(hz, 16.0f, 20000.0f) * invSr);
        a1 = 1.0f / (1.0f + g * (g + damping));
        a2 = g * a1;
        a3 = g * a2;
    }
    template <typename Out> // out(i, lowpass, bandpass)
    void run(const float* x, unsigned n, Out out) {
        const float c1 = a1, c2 = a2, c3 = a3;
        float u = z1, w = z2;
        for (unsigned i = 0; i < n; ++i) {
            const float v = x[i] - w;
            const float bp = c1 * u + c2 * v, lp = w + c2 * u + c3 * v;
            u = bp + bp - u;
            w = lp + lp - w;
            out(i, lp, bp);
        }
        z1 = u;
        z2 = w;
    }
};

template <unsigned N>
class Modes {
public:
    void reset() { for (unsigned i = 0; i < N; ++i) y1_[i] = y2_[i] = 0.0f; }
    // Control rate: frequency, time to fall 60 dB, peak level for a unit click.
    void set(unsigned i, float hz, float t60, float gain, float invSr) {
        const float w = clampf(hz * invSr, 0.0002f, 0.45f);
        const float r = exp2Fast(-9.965784f * invSr / (t60 < 0.001f ? 0.001f : t60));
        a1_[i] = 2.0f * r * cosTurns(w);
        a2_[i] = -r * r;
        in_[i] = gain * sinTurnsBipolar(w);
    }
    // Adds the ringing of x to y.
    void add(const float* x, float* y, unsigned n) {
        for (unsigned m = 0; m < N; ++m) {
            const float a1 = a1_[m], a2 = a2_[m], g = in_[m];
            float u = y1_[m], v = y2_[m];
            for (unsigned i = 0; i < n; ++i) {
                const float t = g * x[i] + a1 * u + a2 * v;
                v = u;
                u = t;
                y[i] += t;
            }
            y1_[m] = u;
            y2_[m] = v;
        }
    }

private:
    float a1_[N] = {}, a2_[N] = {}, in_[N] = {}, y1_[N] = {}, y2_[N] = {};
};

// Feed-forward level rider. amount 0 = off, 1 = about 3:1 with 12 dB of lift
// for what is quiet. The gain moves every 16 samples on its own clock.
class BusGlue {
public:
    void prepare(float sr) {
        up_ = 1.0f - exp2Fast(-1.442695f / (0.004f * sr));
        down_ = 1.0f - exp2Fast(-1.442695f / (0.16f * sr));
        reset();
    }
    void reset() { env_ = 0.0f; gain_.snap(1.0f); tick_ = 0; primed_ = false; }
    void process(float* l, float* r, unsigned n, float amount) {
        for (unsigned i = 0; i < n; ++i) {
            const float a = l[i] < 0.0f ? -l[i] : l[i], b = r[i] < 0.0f ? -r[i] : r[i];
            const float x = a > b ? a : b;
            env_ += (x - env_) * (x > env_ ? up_ : down_);
            if (tick_ == 0) {
                const float g = (1.0f + 3.0f * amount) / (1.0f + amount * 9.0f * env_);
                if (primed_) gain_.to(g, 1.0f / 16.0f);
                else { gain_.snap(g); primed_ = true; }
            }
            tick_ = (tick_ + 1u) & 15u;
            const float g = gain_.next();
            l[i] *= g;
            r[i] *= g;
        }
    }

private:
    float env_ = 0.0f, up_ = 0.01f, down_ = 0.0001f;
    Ramp gain_;
    unsigned tick_ = 0;
    bool primed_ = false;
};

enum class Motion : std::uint8_t { Still, Pass, Laps, Orbit };

// The engines multiply every rate they generate by ratio(), which is what the
// Doppler effect does to a steady source, without the latency of a real
// propagation delay between the key and the sound.
class FlyBy {
public:
    static constexpr float kSound = 343.0f; // m/s

    void prepare(float sr) {
        sr_ = sr;
        for (auto& d : line_) d.prepare(static_cast<unsigned>(0.0125f * sr) + 8u);
        reset();
    }
    void reset() {
        for (auto& d : line_) d.clear();
        for (float& z : air_) z = 0.0f;
        start();
        ratio_ = 1.0f;
        primed_ = false;
    }
    // Back to the far end of the path (first key of a phrase).
    void start() {
        t_ = 0.0f;
        lap_ = 0;
        last_ = -1.0f;
        gone_ = false;
        snap_ = true; // jump there at the next control tick
    }
    bool active() const { return motion_ != Motion::Still; }
    bool gone() const { return gone_; } // a single pass is over and out of earshot
    float ratio() const { return ratio_; }
    float distance() const { return last_; }

    // Control rate. speed m/s, closest distance m, height m, `lead` seconds
    // from the start to the closest point, dt seconds since the last call.
    void control(Motion m, float speed, float nearest, float height, float lead, float dt, float invSamples) {
        if (m != motion_) { motion_ = m; start(); }
        if (m == Motion::Still) { ratio_ = 1.0f; return; }
        t_ += dt;
        float x, y, fade = 1.0f;
        if (m == Motion::Orbit) {
            // A circle around a point beside the listener: always near on one
            // side, four times as far on the other.
            const float radius = 2.5f * nearest;
            turn_ += static_cast<std::uint32_t>(clampf(speed * dt / (kTwoPi * radius), 0.0f, 0.4f) * 4294967296.0f);
            x = radius * sinPhase(turn_);
            y = radius * (0.6f + sinPhase(turn_ + 0x40000000u));
        } else {
            const float end = lead * (m == Motion::Pass ? 1.0e6f : 1.6f);
            if (t_ > lead + end) { t_ = 0.0f; ++lap_; last_ = -1.0f; }
            x = speed * (t_ - lead);
            y = nearest;
            if (m == Motion::Laps) { // the far ends of a lap are out of sight
                const float edge = 0.18f * lead;
                if (t_ > lead + end - edge) fade = (lead + end - t_) / edge;
                else if (lap_ > 0 && t_ < edge) fade = t_ / edge;
            }
        }
        const float r2 = x * x + y * y;
        const float r = std::sqrt(r2);
        float ratio = ratio_;
        if (last_ >= 0.0f) ratio = kSound / clampf(kSound + (r - last_) / dt, 0.4f * kSound, 2.5f * kSound);
        last_ = r;
        ratio_ = ratio;
        const float gain = fade * clampf(nearest / r, 0.0f, 1.0f);
        gone_ = m == Motion::Pass && t_ > lead && gain < 0.012f;
        // Ground reflection: longer path over the ground, soft surface.
        const float ear = 1.7f;
        const float direct = std::sqrt(r2 + (height - ear) * (height - ear)), image = std::sqrt(r2 + (height + ear) * (height + ear));
        const float extra = clampf((image - direct) * (1.0f / kSound), 0.0f, 0.0105f) * sr_;
        const float pan = clampf(x / r, -1.0f, 1.0f); // -1 left .. +1 right
        const float itd = 0.00030f * sr_;
        const float tone = 2.0f * tanPi(clampf(19000.0f / (1.0f + r * (1.0f / 90.0f)), 900.0f, 17000.0f) / sr_);
        const float v[7] = {1.0f + itd * (1.0f + pan), 1.0f + itd * (1.0f - pan), extra, gain * std::sqrt(0.5f * (1.0f - 0.88f * pan)) * 1.3f,
                            gain * std::sqrt(0.5f * (1.0f + 0.88f * pan)) * 1.3f, clampf(1.6f * nearest / r, 0.0f, 1.0f), tone / (1.0f + 0.5f * tone)};
        for (unsigned i = 0; i < 7; ++i) {
            if (primed_ && !snap_) ramp_[i].to(v[i], invSamples);
            else ramp_[i].snap(v[i]);
        }
        primed_ = true;
        snap_ = false;
    }
    void process(float* l, float* r, unsigned n) {
        if (motion_ == Motion::Still || !primed_) return;
        for (unsigned i = 0; i < n; ++i) {
            const float width = ramp_[5].next();
            const float mid = 0.5f * (l[i] + r[i]), side = 0.5f * (l[i] - r[i]) * width;
            line_[0].write(mid + side);
            line_[1].write(mid - side);
            const float extra = ramp_[2].next(), a = clampf(ramp_[6].next(), 0.0f, 1.0f);
            const float dl = ramp_[0].next(), dr = ramp_[1].next();
            const float x = line_[0].read(dl) + 0.55f * line_[0].read(dl + extra);
            const float y = line_[1].read(dr) + 0.55f * line_[1].read(dr + extra);
            air_[0] += (x - air_[0]) * a;
            air_[1] += (y - air_[1]) * a;
            l[i] = air_[0] * ramp_[3].next();
            r[i] = air_[1] * ramp_[4].next();
        }
    }

private:
    DelayLine line_[2];
    Ramp ramp_[7]; // delay l, delay r, ground path, gain l, gain r, width, air
    float air_[2] = {};
    float sr_ = 44100.0f, t_ = 0.0f, last_ = -1.0f, ratio_ = 1.0f;
    std::uint32_t turn_ = 0x80000000u;
    unsigned lap_ = 0;
    Motion motion_ = Motion::Still;
    bool primed_ = false, snap_ = true, gone_ = false;
};

} // namespace zero::dsp
