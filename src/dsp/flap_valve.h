// ZERO-OS — self-oscillating elastic valve: two soft flaps pressed together
// and blown apart by the air behind them (lips on a mouthpiece, vocal folds,
// the neck of a balloon, a whoopee cushion).
//
// Each flap is a mass on a spring with damping. A surface wave travels through
// the soft tissue, so the inner edge of the gap leads the outer edge by `wave`:
// while the flaps open the channel converges and the pressure pushes, while
// they close it diverges and the pressure lets go. That net push in the
// direction of motion is what feeds the oscillation. Consequences that the
// tests check:
//   - it starts by itself only above a threshold pressure, about
//     damping * rest / (4 * wave) for a gap that rests open;
//   - a valve that rests pressed shut needs a minimum pressure to pop open;
//   - two unequal flaps (`skew`) fall into period doubling and flutter.
//
// The model works in dimensionless time (one radian of the free flap), so the
// behaviour is the same at every pitch, and it is homogeneous: pressure, rest
// position and output scale together. Semi-implicit Euler, one division per
// step, meant to run at twice the sample rate.
#pragma once

#include "dsp/fast_math.h"

#include <cstdint>

namespace zero::dsp {

class FlapValve {
public:
    struct Shape {
        float rest = 0.0f;     // gap at rest; negative = pressed shut
        float damping = 0.2f;
        float wave = 0.6f;     // surface-wave delay in radians; larger = shorter, brighter pulses
        float skew = 0.0f;     // 0..0.7, how much lazier the second flap is
        float collision = 12.0f;
    };

    void reset() { x_[0] = x_[1] = v_[0] = v_[1] = 0.0f; gap_ = mean_ = above_ = 0.0f; }
    // Starts closed with a tiny asymmetry, or keeps moving when it already does.
    void nudge(float amount) { v_[0] += amount; v_[1] += 0.7f * amount; }

    void setShape(const Shape& s) {
        half_ = 0.5f * s.rest;
        damping_ = s.damping;
        collision_ = 0.5f * s.collision;
        soft_ = (1.0f - s.skew) * (1.0f - s.skew);
        wave_ = s.wave;
    }

    void setRest(float rest) { half_ = 0.5f * rest; }

    // One step of `h` radians (at most 0.42) under `pressure`; returns the flow
    // area (>= 0).
    float step(float h, float pressure) {
        const float v = v_[0] + v_[1];
        const float w = wave_ * v;
        const float inner = gap_ + w, outer = gap_ - w;
        float push = 0.0f;
        if (inner <= 0.0f) push = outer <= 0.0f ? kFace * pressure : 0.0f; // shut: only the inner face is loaded
        else if (outer <= 0.0f) push = pressure;
        else if (w > 0.0f) { const float q = outer / inner; push = pressure * (1.0f - q * q); }
        float r = damping_;
        if (gap_ < 0.0f) { push -= collision_ * gap_; r += kContactLoss; }
        v_[0] += h * (push - (x_[0] - half_) - r * v_[0]);
        v_[1] += h * (push - soft_ * (x_[1] - half_) - r * v_[1]);
        x_[0] += h * v_[0];
        x_[1] += h * v_[1];
        gap_ = x_[0] + x_[1];
        const float area = gap_ - wave_ * __builtin_fabsf(v_[0] + v_[1]);
        return area > 0.0f ? area : 0.0f;
    }

    // Call every other step: true once per cycle, when the gap passes its own
    // mean upwards. late() is how long ago, as a fraction of the two steps.
    bool opened(float h) {
        const float before = above_;
        mean_ += (gap_ - mean_) * 0.2f * h;
        above_ = gap_ - mean_;
        if (before >= 0.0f || above_ < 0.0f) return false;
        late_ = above_ / (above_ - before);
        return true;
    }
    // Control rate: far outside the physical range, so any jump stays bounded.
    void limit() {
        for (unsigned i = 0; i < 2; ++i) {
            v_[i] = clampf(v_[i], -kLimit, kLimit);
            x_[i] = clampf(x_[i], -kLimit, kLimit);
        }
    }
    float late() const { return late_; }
    float gap() const { return gap_; }

    // Oscillation frequency over free-flap frequency for load = rest/pressure
    // in -0.6..0.6 and skew up to 0.35: 1 % typical error, 5 % worst (fit to
    // the model itself). The caller's tuning loop removes the rest.
    static float speedUp(float load, float damping, float wave, float skew) {
        return 1.517f - damping * (0.196f + 0.154f * wave) - load * (0.055f + 0.407f * damping) -
               skew * (0.599f + 0.412f * damping - 0.11f * load);
    }
    // Pressure that forces a valve open which rests pressed shut by `rest` < 0.
    static float openingPressure(float rest) { return rest < 0.0f ? -rest * (0.5f / kFace) : 0.0f; }

private:
    static constexpr float kFace = 0.35f;       // share of the pressure that acts on the closed valve
    static constexpr float kContactLoss = 0.5f; // flesh hitting flesh
    static constexpr float kLimit = 40.0f;
    float x_[2] = {}, v_[2] = {};
    float gap_ = 0.0f, mean_ = 0.0f, above_ = 0.0f, late_ = 0.0f;
    float half_ = 0.0f, damping_ = 0.2f, collision_ = 6.0f, soft_ = 1.0f, wave_ = 0.6f;
};

} // namespace zero::dsp
