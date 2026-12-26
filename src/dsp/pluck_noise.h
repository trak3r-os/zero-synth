// ZERO-OS — the burst that plucks a delay-loop string: one period of noise.
// Drawn sample by sample, such a burst has a different fundamental every time
// (a random number with a spread of 6 dB and more), so equal strokes come out
// soft or loud at random. These bursts come from tables whose partials all have
// the same level and random phases: no two strokes are alike, all are equally
// strong.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/table_synth.h"

#include <cmath>

namespace zero::dsp {

class PluckNoise {
public:
    struct Burst {
        const std::int16_t* t = nullptr;
        std::uint32_t phase = 0, inc = 0;
        unsigned shift = 21, left = 0; // samples to go
        float gain = 0.0f;
        float next() {
            const std::uint32_t i = phase >> shift;
            const float f = static_cast<float>((phase << (32u - shift)) >> 8) * (1.0f / 16777216.0f);
            const float a = static_cast<float>(t[i]), b = static_cast<float>(t[i + 1]);
            phase += inc;
            --left;
            return (a + (b - a) * f) * gain;
        }
    };

    // initialize() only.
    void build() {
        if (!table_[0].data.empty()) return;
        TablePairSynth synth(kLog2);
        NoiseGen rng;
        rng.seed(0x5177);
        for (unsigned pair = 0; pair < kTables; pair += 2) {
            synth.begin(kLog2);
            for (unsigned which = 0; which < 2; ++which)
                for (unsigned h = 1; h < (1u << (kLog2 - 1)); ++h) synth.partial(which, h, 1.0f, 0.5f + 0.5f * rng.next());
            synth.finish(table_[pair], table_[pair + 1], LoopTable::kMaxLevels, 1.0f, 1.0f, 0.577f);
        }
    }
    // One period; `amp` as for white noise in -1..1.
    Burst start(float period, float amp, NoiseGen& rng) const {
        const std::uint32_t dice = rng.nextU32();
        const LoopTable& tab = table_[dice & (kTables - 1u)];
        unsigned l = 0;
        // Level l holds partials up to 1024 >> l; all must stay below Nyquist.
        while (l + 1u < tab.levels && static_cast<float>(1u << (kLog2 - l)) > period) ++l;
        Burst b;
        b.t = tab.level(l);
        b.shift = 32u - (kLog2 - l);
        b.phase = dice;
        b.inc = static_cast<std::uint32_t>(4294967296.0f / period);
        b.left = static_cast<unsigned>(period) + 1u;
        // Equal power per partial, whatever the length of the period.
        b.gain = tab.gain * amp * std::sqrt(static_cast<float>(1u << kLog2) / period);
        return b;
    }

private:
    static constexpr unsigned kLog2 = 11, kTables = 4;
    LoopTable table_[kTables];
};

} // namespace zero::dsp
