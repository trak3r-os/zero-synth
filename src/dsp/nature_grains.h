// ZERO-OS — the small events nature is made of: a fixed pool of very short
// sounds and the statistics that decide when they happen.
//
//   Bubble  gas bubble in water: a damped sine whose pitch climbs while it
//           rings (it rises towards the surface). The damping follows from
//           the size, hence from the pitch (van den Doel's model).
//   Ping    one mode of a struck solid: metal, glass, stone, wood.
//   Tick    a noise burst through a resonance: drops on leaves, crackle, grit.
//   Chirp   a falling sweep: cracks travelling through an ice sheet (high
//           frequencies arrive first), electric arcs.
//
// start() uses only fast_math; render() is a few multiplies per grain and
// sample. Nothing allocates.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/sin_quick.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace zero::dsp {

// Natural logarithm for control-rate statistics, error < 2e-4.
inline float lnFast(float x) {
    std::uint32_t bits;
    std::memcpy(&bits, &x, sizeof(bits));
    const float e = static_cast<float>(static_cast<std::int32_t>(bits >> 23) - 127);
    bits = (bits & 0x007FFFFFu) | 0x3F800000u;
    float m;
    std::memcpy(&m, &bits, sizeof(m));
    const float l2 = -2.4968461f + m * (4.0285479f + m * (-2.0812142f + m * (0.6288736f - m * 0.0791582f)));
    return (e + l2) * 0.69314718f;
}

// Waiting times of independent events: exponential, so any rate that changes
// in time still gives a correct Poisson process. Call count() every tick.
class PoissonClock {
public:
    void reset(NoiseGen& rng) { left_ = draw(rng); }
    // Events in a step in which `expected` = rate * time are due on average.
    unsigned count(float expected, NoiseGen& rng) {
        left_ -= expected;
        unsigned n = 0;
        while (left_ <= 0.0f && n < 12) { left_ += draw(rng); ++n; }
        if (left_ < 0.0f) left_ = 0.0f;
        return n;
    }

private:
    static float draw(NoiseGen& rng) {
        const float u = (static_cast<float>(rng.nextU32() >> 8) + 0.5f) * (1.0f / 16777216.0f);
        return -lnFast(u);
    }
    float left_ = 1.0f;
};

enum class GrainKind : std::uint8_t { Bubble, Ping, Tick, Chirp };

struct GrainSpec {
    GrainKind kind = GrainKind::Ping;
    float hz = 1000.0f;
    float seconds = 0.05f;   // time to fall 60 dB
    float level = 0.3f;      // peak
    float slide = 0.0f;      // Bubble: rise factor (0..1); Chirp: semitones it falls
    float q = 2.0f;          // Tick: resonance
    float panL = 0.7f, panR = 0.7f;
    unsigned delay = 0;      // samples
};

// Damping (1/s) of a bubble that rings at `hz`: radiation + viscous + thermal
// losses for radius r = 3 / hz metres.
inline float bubbleDamping(float hz) {
    const float r = 3.0f / hz;
    return 0.13f / r + 0.0072f / (r * std::sqrt(r));
}

class GrainPool {
public:
    static constexpr unsigned kGrains = 64;

    void reset() { for (Grain& g : g_) g.life = 0; }
    void setSampleRate(float sr) { invSr_ = 1.0f / sr; sr_ = sr; }
    bool active() const {
        for (const Grain& g : g_) if (g.life > 0) return true;
        return false;
    }
    unsigned count() const { unsigned n = 0; for (const Grain& g : g_) n += g.life > 0; return n; }

    void start(const GrainSpec& s, NoiseGen& rng) {
        // A free slot, or the quietest one if it is clearly below the new grain.
        Grain* slot = nullptr;
        float least = 1.0e9f;
        for (Grain& g : g_) {
            if (g.life <= 0) { slot = &g; break; }
            const float loud = g.level * static_cast<float>(g.life) * g.invLife;
            if (loud < least) { least = loud; slot = &g; }
        }
        if (slot->life > 0 && least > 0.12f * s.level) return;
        Grain& g = *slot;
        const float hz = clampf(s.hz, 20.0f, 0.44f * sr_);
        const float seconds = s.seconds < 0.0008f ? 0.0008f : s.seconds;
        g.kind = s.kind;
        g.delay = s.delay;
        g.level = s.level;
        g.gl = s.panL;
        g.gr = s.panR;
        const float decay = 6.9f / (seconds * sr_); // per sample, natural units
        const float k = exp2Fast(-1.442695f * decay);
        g.life = static_cast<int>(1.35f * seconds * sr_) + 8;
        g.invLife = 1.0f / static_cast<float>(g.life);
        const float w = hz * invSr_;
        switch (s.kind) {
        case GrainKind::Bubble:
        case GrainKind::Chirp:
            g.phase = 0;
            g.amp = s.level;
            g.k = k;
            g.inc = static_cast<std::int32_t>(w * 4294967296.0f);
            if (s.kind == GrainKind::Bubble) { // f(t) = f0 (1 + rise * damping * t)
                g.fall = 1.0f;
                g.step = static_cast<std::int32_t>(static_cast<float>(g.inc) * s.slide * decay);
                const float top = 0.4f * 4294967296.0f; // never past Nyquist
                const float end = static_cast<float>(g.inc) + static_cast<float>(g.step) * static_cast<float>(g.life);
                if (end > top) g.step = static_cast<std::int32_t>((top - static_cast<float>(g.inc)) * g.invLife);
                if (g.step < 0) g.step = 0;
            } else { // falls fast at first, like a dispersed click
                g.step = 0;
                g.fall = exp2Fast(-s.slide * (1.0f / 12.0f) * 2.2f * static_cast<float>(kStride) / (seconds * sr_));
                g.floor = static_cast<std::int32_t>(static_cast<float>(g.inc) * exp2Fast(-s.slide * (1.0f / 12.0f)));
                g.stride = 0;
            }
            break;
        case GrainKind::Ping: {
            // y[n] = 2 k cos(w) y[n-1] - k^2 y[n-2], started inside the first
            // eighth of a cycle: every hit has a slightly different edge.
            const float phi = 0.0625f * (1.0f + rng.next());
            g.c1 = 2.0f * k * sinTurnsBipolar(0.25f - w);
            g.c2 = k * k;
            g.y1 = s.level * sinTurnsBipolar(phi);
            g.y2 = s.level * sinTurnsBipolar(phi - w) / k;
            break;
        }
        case GrainKind::Tick: {
            // Resonator with its own bandwidth, excited by a decaying burst.
            const float bw = clampf(kPi * w / (s.q < 0.5f ? 0.5f : s.q), 0.0f, 0.7f);
            const float r = exp2Fast(-1.442695f * bw);
            const float c = sinTurnsBipolar(0.25f - w);
            g.c1 = 2.0f * r * c;
            g.c2 = r * r;
            g.y1 = g.y2 = 0.0f;
            g.amp = s.level * 2.4f * std::sqrt(1.0f - r) * std::sqrt(clampf(w * 6.0f, 0.02f, 1.0f));
            g.k = k;
            g.noise.seed(rng.nextU32());
            break;
        }
        }
    }

    void render(float* l, float* r, unsigned n) {
        for (Grain& g : g_) {
            if (g.life <= 0) continue;
            unsigned i = 0;
            if (g.delay > 0) {
                if (g.delay >= n) { g.delay -= n; continue; }
                i = g.delay;
                g.delay = 0;
            }
            g.life -= static_cast<int>(n - i);
            const float gl = g.gl, gr = g.gr;
            switch (g.kind) {
            case GrainKind::Bubble: {
                std::uint32_t ph = g.phase;
                std::int32_t inc = g.inc;
                float a = g.amp;
                const std::int32_t step = g.step;
                const float k = g.k;
                for (; i < n; ++i) {
                    const float v = a * sinQuick(ph);
                    ph += static_cast<std::uint32_t>(inc);
                    inc += step;
                    a *= k;
                    l[i] += v * gl;
                    r[i] += v * gr;
                }
                g.phase = ph; g.inc = inc; g.amp = a;
                break;
            }
            case GrainKind::Chirp: {
                std::uint32_t ph = g.phase;
                float a = g.amp;
                const float k = g.k;
                for (; i < n; ++i) {
                    if (g.stride++ == kStride) {
                        g.stride = 1;
                        g.inc = g.floor + static_cast<std::int32_t>(static_cast<float>(g.inc - g.floor) * g.fall);
                    }
                    const float v = a * sinQuick(ph);
                    ph += static_cast<std::uint32_t>(g.inc);
                    a *= k;
                    l[i] += v * gl;
                    r[i] += v * gr;
                }
                g.phase = ph; g.amp = a;
                break;
            }
            case GrainKind::Ping: {
                float y1 = g.y1, y2 = g.y2;
                const float c1 = g.c1, c2 = g.c2;
                for (; i < n; ++i) {
                    const float y = c1 * y1 - c2 * y2;
                    y2 = y1;
                    y1 = y;
                    l[i] += y * gl;
                    r[i] += y * gr;
                }
                g.y1 = y1; g.y2 = y2;
                break;
            }
            case GrainKind::Tick: {
                float y1 = g.y1, y2 = g.y2, a = g.amp;
                const float c1 = g.c1, c2 = g.c2, k = g.k;
                NoiseGen noise = g.noise;
                for (; i < n; ++i) {
                    const float y = c1 * y1 - c2 * y2 + a * noise.next();
                    a *= k;
                    l[i] += (y - y2) * gl; // zeros at DC and Nyquist
                    r[i] += (y - y2) * gr;
                    y2 = y1;
                    y1 = y;
                }
                g.y1 = y1; g.y2 = y2; g.amp = a;
                g.noise = noise;
                break;
            }
            }
        }
    }

private:
    static constexpr int kStride = 8;
    struct Grain {
        GrainKind kind = GrainKind::Ping;
        int life = 0;
        unsigned delay = 0;
        float level = 0.0f, invLife = 1.0f, gl = 0.0f, gr = 0.0f;
        float amp = 0.0f, k = 0.0f, y1 = 0.0f, y2 = 0.0f, c1 = 0.0f, c2 = 0.0f, fall = 1.0f;
        std::uint32_t phase = 0;
        std::int32_t inc = 0, step = 0, floor = 0;
        int stride = 0;
        NoiseGen noise;
    };
    Grain g_[kGrains];
    float sr_ = 44100.0f, invSr_ = 1.0f / 44100.0f;
};

// Slow, never repeating movement: three random walks an octave and a half
// apart, about -1..1, more slow than fast (what wind, swell and flames share).
class Wander {
public:
    void reset(NoiseGen& rng) {
        for (unsigned i = 0; i < 3; ++i) { z_[i] = 0.5f * rng.next(); goal_[i] = rng.next(); left_[i] = 0.0f; }
        fast_ = 0.0f;
        value_ = 0.6f * z_[0] + 0.4f * z_[1];
    }
    // dt * rate in units of the slowest walk's step.
    float step(float dt, NoiseGen& rng) {
        static constexpr float kRate[3] = {1.0f, 2.9f, 8.3f};
        for (unsigned i = 0; i < 3; ++i) {
            const float d = dt * kRate[i];
            left_[i] -= d;
            if (left_[i] <= 0.0f) { left_[i] = 0.6f + 0.4f * rng.next(); goal_[i] = rng.next(); }
            const float c = 2.6f * d;
            z_[i] += (goal_[i] - z_[i]) * (c < 1.0f ? c : 1.0f);
        }
        value_ = 1.05f * (0.62f * z_[0] + 0.42f * z_[1] + 0.22f * z_[2]);
        fast_ = z_[2];
        return value_;
    }
    float value() const { return value_; }
    float fast() const { return fast_; }

private:
    float z_[3] = {}, goal_[3] = {}, left_[3] = {}, value_ = 0.0f, fast_ = 0.0f;
};

} // namespace zero::dsp
