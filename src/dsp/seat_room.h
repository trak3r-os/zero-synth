// ZERO-OS — what the player sits on, and the room around it.
// A small acoustic surrounding for near-field sources: a handful of modal
// resonators (wood, porcelain, sheet metal), a muffling low-pass (cushion,
// water), short reflections and, where the place has one, a reverberant tail.
// Changing the place fades out, swaps the coefficients and fades in again.
#pragma once

#include "dsp/fx.h"

#include <cstdint>

namespace zero::dsp {

enum class Seat : std::uint8_t { Dry, Wood, Sofa, Bath, Toilet, Bin, Church };
constexpr unsigned kSeatCount = 7;

class SeatRoom {
public:
    static constexpr unsigned kModes = 6;

    void prepare(float sr) {
        sr_ = sr;
        reverb_.prepare(sr);
        early_.prepare(static_cast<unsigned>(0.05f * sr) + 8u);
        reset();
    }
    void reset() {
        load(Seat::Dry); // the next set() moves in again
        for (auto& m : modes_) m.y1 = m.y2 = 0.0f;
        x1_ = x2_ = 0.0f;
        muffle_[0].reset();
        muffle_[1].reset();
        early_.clear();
        reverb_.reset();
        mix_.snap(0.0f);
        fade_ = 0.0f;
    }

    // Control rate. `mix` 0..1.
    void set(Seat seat, float mix, float invSamples) {
        if (seat != seat_) {
            fade_ -= 0.06f; // about 6 ms down, then swap in silence
            if (fade_ <= 0.0f) {
                fade_ = 0.0f;
                load(seat);
                for (auto& m : modes_) m.y1 = m.y2 = 0.0f;
                early_.clear();
                reverb_.reset();
            }
        } else if (fade_ < 1.0f) {
            fade_ = fade_ + 0.06f > 1.0f ? 1.0f : fade_ + 0.06f;
        }
        mix_.to(mix * fade_, invSamples);
        active_ = seat_ != Seat::Dry && (mix_.value > 1.0e-4f || mix > 1.0e-4f);
    }
    bool active() const { return active_; }
    Seat seat() const { return seat_; }

    void process(float& l, float& r) {
        const float wet = mix_.next();
        const Place& p = *place_;
        float x = 0.5f * (l + r);
        // Hard contact: whatever rests on wood or tin rattles on loud peaks.
        if (p.rattle > 0.0f) {
            const float over = (x < 0.0f ? -x : x) - 0.12f;
            if (over > 0.0f) x += p.rattle * over;
        }
        const float dx = x - x2_;
        x2_ = x1_;
        x1_ = x;
        float a = 0.0f, b = 0.0f;
        for (unsigned i = 0; i < p.modes; ++i) {
            Resonator& m = modes_[i];
            const float y = m.b * dx + m.a1 * m.y1 - m.a2 * m.y2;
            m.y2 = m.y1;
            m.y1 = y;
            a += m.gl * y;
            b += m.gr * y;
        }
        float dl = l, dr = r;
        if (p.muffleHz > 0.0f) { dl = muffle_[0].lp(l); dr = muffle_[1].lp(r); }
        float wl = dl * p.direct + a, wr = dr * p.direct + b;
        if (p.echo > 0.0f) {
            const float e1 = early_.readInt(tap_[0]), e2 = early_.readInt(tap_[1]);
            early_.write(0.5f * (wl + wr) + 0.45f * p.echo * (e1 - e2));
            wl += p.echo * e1;
            wr += p.echo * e2;
        }
        if (p.reverb > 0.0f) reverb_.process(wl, wr);
        l += (wl - l) * wet;
        r += (wr - r) * wet;
    }

    // Frequencies of the strongest modes, for the tests.
    static float modeHz(Seat s, unsigned i) { return places()[static_cast<unsigned>(s)].mode[i].hz; }

private:
    struct Mode { float hz, q, gain, pan; };
    struct Place {
        unsigned modes;
        Mode mode[kModes];
        float direct;             // level of the direct sound
        float muffleHz;           // low-pass on it, 0 = none
        float rattle;
        float echo, tapMs[2];     // first reflections
        float reverb, size, damp; // tail level, FdnReverb settings
    };
    struct Resonator { float b = 0.0f, a1 = 0.0f, a2 = 0.0f, y1 = 0.0f, y2 = 0.0f, gl = 0.0f, gr = 0.0f; };

    static const Place* places() {
        static constexpr Place kPlaces[kSeatCount] = {
            {0, {}, 1.0f, 0.0f, 0.0f, 0.0f, {1.0f, 1.0f}, 0.0f, 0.0f, 0.0f},
            // Hollow wooden chair: seat board and back, a loose joint.
            {6, {{118, 11, 1.8f, -0.2f}, {196, 15, 2.1f, 0.3f}, {331, 17, 2.0f, -0.5f}, {523, 18, 1.8f, 0.5f},
                 {846, 20, 1.6f, -0.6f}, {1370, 22, 1.4f, 0.6f}},
             0.55f, 0.0f, 1.4f, 0.0f, {1.0f, 1.0f}, 0.0f, 0.0f, 0.0f},
            // Leather sofa: the cushion swallows the top and booms softly.
            {3, {{88, 3, 1.3f, 0.0f}, {214, 2.5f, 0.9f, -0.4f}, {410, 3, 0.5f, 0.4f}},
             0.75f, 950.0f, 0.0f, 0.0f, {1.0f, 1.0f}, 0.0f, 0.0f, 0.0f},
            // Bath: under water nothing but the lows, the tiled room above.
            {4, {{142, 4, 1.6f, 0.0f}, {267, 5, 1.2f, -0.5f}, {455, 6, 0.8f, 0.5f}, {730, 7, 0.4f, -0.3f}},
             0.6f, 480.0f, 0.0f, 0.0f, {1.0f, 1.0f}, 0.30f, 0.28f, 0.35f},
            // Toilet bowl: a porcelain horn, close reflections, a small tiled room.
            {5, {{236, 6, 1.5f, 0.0f}, {497, 7, 1.7f, -0.4f}, {873, 9, 1.4f, 0.4f}, {1480, 10, 1.1f, -0.6f}, {2350, 12, 0.8f, 0.6f}},
             0.45f, 0.0f, 0.0f, 0.5f, {2.3f, 3.9f}, 0.40f, 0.20f, 0.30f},
            // Metal bin: long inharmonic ringing.
            {6, {{312, 30, 4.2f, -0.3f}, {697, 40, 4.6f, 0.4f}, {1163, 45, 4.4f, -0.6f}, {1874, 50, 4.2f, 0.6f},
                 {2741, 50, 4.0f, -0.8f}, {3890, 50, 3.6f, 0.8f}},
             0.6f, 0.0f, 2.2f, 0.25f, {1.1f, 1.9f}, 0.0f, 0.0f, 0.0f},
            // Church: a wooden pew and a very long, very audible silence after it.
            {2, {{131, 9, 1.0f, -0.3f}, {288, 11, 0.7f, 0.3f}},
             0.8f, 0.0f, 0.0f, 0.22f, {23.0f, 37.0f}, 0.55f, 0.74f, 0.55f},
        };
        return kPlaces;
    }

    void load(Seat s) {
        seat_ = s;
        place_ = &places()[static_cast<unsigned>(s)];
        const float inv = 1.0f / sr_;
        for (unsigned i = 0; i < place_->modes; ++i) {
            const Mode& m = place_->mode[i];
            const float t = clampf(m.hz * inv, 0.0001f, 0.45f);
            const float alpha = sinTurnsBipolar(t) / (2.0f * m.q), norm = 1.0f / (1.0f + alpha);
            Resonator& o = modes_[i];
            o.b = alpha * norm; // 0 dB at the peak
            o.a1 = 2.0f * sinTurnsBipolar(0.25f - t) * norm;
            o.a2 = (1.0f - alpha) * norm;
            o.gl = m.gain * (m.pan > 0.0f ? 1.0f - m.pan : 1.0f);
            o.gr = m.gain * (m.pan < 0.0f ? 1.0f + m.pan : 1.0f);
        }
        if (place_->muffleHz > 0.0f)
            for (auto& f : muffle_) f.setHz(place_->muffleHz, inv);
        for (unsigned i = 0; i < 2; ++i) tap_[i] = static_cast<unsigned>(place_->tapMs[i] * 0.001f * sr_) + 1u;
        reverb_.set(place_->size, place_->damp, place_->reverb);
    }

    const Place* place_ = &places()[0];
    Seat seat_ = Seat::Dry;
    Resonator modes_[kModes];
    OnePole muffle_[2];
    DelayLine early_;
    FdnReverb reverb_;
    Ramp mix_;
    float sr_ = 44100.0f, x1_ = 0.0f, x2_ = 0.0f, fade_ = 0.0f;
    unsigned tap_[2] = {1, 1};
    bool active_ = false;
};

} // namespace zero::dsp
