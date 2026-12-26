// ZERO-OS — per-voice multimode filter with drive, mono or stereo.
// Wraps the shared filters of dsp/va_filter.h behind one TYPE switch for the
// digital-oscillator engines (MUTANT, WAVESCAN). set() once per control tick,
// process() in place on up to one tick of samples.
#pragma once

#include "dsp/va_filter.h"

#include <cstdint>
#include <string>
#include <vector>

namespace zero {

class VoiceFilter {
public:
    enum Type : std::uint8_t { Lp12, Bp12, Hp12, Notch, Lp24, Acid };
    static std::vector<std::string> typeNames() { return {"LP12", "BP12", "HP12", "NOTCH", "LP24", "ACID"}; }

    void reset(Type t) {
        type_ = t;
        for (Side& s : side_) { s.svf.reset(); s.ladder.reset(); s.diode.reset(); }
        fresh_ = true;
    }
    Type type() const { return type_; }

    // Control rate; `invSamples` = 1 / tick length. Drive 0 is exactly clean.
    void set(float hz, float reso, float drive, bool stereo, float invSr, float invSamples) {
        for (unsigned i = 0; i < (stereo ? 2u : 1u); ++i) {
            if (type_ == Lp24) side_[i].ladder.set(hz, 0.98f * reso, invSr, invSamples);
            else if (type_ == Acid) side_[i].diode.set(hz, reso, invSr, invSamples);
            else side_[i].svf.set(hz, reso, invSr, invSamples);
        }
        band_ = 0.5f + 0.6f * (2.0f - 1.96f * reso); // keeps the band-pass level usable at any resonance
        const float gain = 1.0f + 9.0f * drive * drive, mix = drive < 0.25f ? 4.0f * drive : 1.0f;
        if (fresh_) { gain_.snap(gain); mix_.snap(mix); fresh_ = false; }
        else { gain_.to(gain, invSamples); mix_.to(mix, invSamples); }
    }

    void process(float* l, float* r, unsigned n) { // r may be null
        if (mix_.value > 0.0f || mix_.inc > 0.0f) {
            // Ahead of the filter: the source gets fat, the resonance stays clean.
            for (unsigned i = 0; i < n; ++i) {
                const float g = gain_.next(), m = mix_.next();
                l[i] += m * (dsp::satCubic(l[i] * g) - l[i]);
                if (r) r[i] += m * (dsp::satCubic(r[i] * g) - r[i]);
            }
        }
        if (!r) { run(side_[0], l, n); return; }
        Side &a = side_[0], &b = side_[1];
        switch (type_) { // the common ones run both sides in one loop: they fill each other's pipeline stalls
        case Lp24: for (unsigned i = 0; i < n; ++i) { l[i] = a.ladder.process(l[i]); r[i] = b.ladder.process(r[i]); } break;
        case Lp12:
            for (unsigned i = 0; i < n; ++i) { a.svf.tick(l[i]); b.svf.tick(r[i]); l[i] = a.svf.lp; r[i] = b.svf.lp; }
            break;
        default: run(a, l, n); run(b, r, n); break;
        }
    }

private:
    struct Side { dsp::SvfFilter svf; dsp::LadderFilter ladder; dsp::DiodeLadder diode; };
    void run(Side& s, float* x, unsigned n) {
        dsp::SvfFilter& f = s.svf;
        switch (type_) {
        case Lp12: for (unsigned i = 0; i < n; ++i) { f.tick(x[i]); x[i] = f.lp; } break;
        case Bp12: for (unsigned i = 0; i < n; ++i) { f.tick(x[i]); x[i] = f.bp * band_; } break;
        case Hp12: for (unsigned i = 0; i < n; ++i) { f.tick(x[i]); x[i] = f.x - f.k * f.bp - f.lp; } break;
        case Notch: for (unsigned i = 0; i < n; ++i) { f.tick(x[i]); x[i] = f.x - f.k * f.bp; } break;
        case Lp24: for (unsigned i = 0; i < n; ++i) x[i] = s.ladder.process(x[i]); break;
        case Acid: for (unsigned i = 0; i < n; ++i) x[i] = 1.8f * s.diode.process(x[i]); break; // as loud as LP24
        }
    }
    Side side_[2];
    dsp::Ramp gain_, mix_;
    float band_ = 1.0f;
    Type type_ = Lp12;
    bool fresh_ = true;
};

} // namespace zero
