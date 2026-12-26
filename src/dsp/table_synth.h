// ZERO-OS — spectral table synthesis for the sample/wavetable engines.
// Waves are described by their spectrum and turned into loop tables with an
// inverse FFT at initialize(), which is far cheaper than summing sines and
// gives exact band limits. Nothing here runs on the audio thread except the
// readers at the end of the file.
//
//   TablePairSynth  fills two real tables per transform (one in the real, one
//                   in the imaginary part), for every octave level of a loop
//   LoopTable       int16 loop with octave levels: each level is half as long
//                   and holds half the harmonics, so high notes do not alias
#pragma once

#include "dsp/fast_math.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zero::dsp {

struct LoopTable {
    static constexpr unsigned kMaxLevels = 6;
    std::vector<std::int16_t> data; // all levels, each followed by 3 guard samples (index -1 is before each level)
    unsigned offset[kMaxLevels] = {};
    unsigned levels = 0;
    unsigned log2Len = 0;   // of level 0
    float cycles = 1.0f;    // periods of the note in one loop
    float gain = 1.0f;      // int16 -> float, evens out the loudness of the waves
    float topBin = 1.0f;    // highest partial of level 0, in loop bins

    const std::int16_t* level(unsigned l) const { return data.data() + offset[l]; }

    // Finest level whose top partial stays below ~0.45 fs. `loopsPerSample`
    // is the playback speed in loops per output sample.
    unsigned pickLevel(float loopsPerSample) const {
        float top = topBin * loopsPerSample;
        unsigned l = 0;
        while (top > 0.46f && l + 1u < levels) { top *= 0.5f; ++l; }
        return l;
    }
};

// Loop reader on a 32-bit phase (one loop = 2^32).
struct LoopReader {
    const std::int16_t* t = nullptr;
    unsigned shift = 20;         // 32 - log2(level length)
    float gain = 0.0f;
    void set(const LoopTable& tab, float loopsPerSample) {
        const unsigned l = tab.pickLevel(loopsPerSample);
        t = tab.level(l);
        shift = 32u - (tab.log2Len - l);
        gain = tab.gain;
    }
    float linear(std::uint32_t phase) const {
        const std::uint32_t i = phase >> shift;
        const float f = static_cast<float>((phase << (32u - shift)) >> 8) * (1.0f / 16777216.0f);
        const float a = static_cast<float>(t[i]), b = static_cast<float>(t[i + 1]);
        return (a + (b - a) * f) * gain;
    }
    // 4-point Hermite: for tables with few samples per top partial.
    float hermite(std::uint32_t phase) const {
        const std::uint32_t i = phase >> shift;
        const float f = static_cast<float>((phase << (32u - shift)) >> 8) * (1.0f / 16777216.0f);
        const std::int16_t* p = t + i;
        const float xm1 = static_cast<float>(p[-1]), x0 = static_cast<float>(p[0]);
        const float x1 = static_cast<float>(p[1]), x2 = static_cast<float>(p[2]);
        const float c = (x1 - xm1) * 0.5f, v = x0 - x1, w = c + v;
        const float a = w + v + (x2 - x0) * 0.5f, b = w + a;
        return ((((a * f) - b) * f + c) * f + x0) * gain;
    }
};

class TablePairSynth {
public:
    explicit TablePairSynth(unsigned log2Max);

    // Start two loops of 2^log2Len samples with empty spectra.
    void begin(unsigned log2Len);
    // Add a partial to loop `which` (0/1). `bin` = periods per loop, phase in
    // turns; or the complex form used for noise-like bands.
    void partial(unsigned which, unsigned bin, float amp, float phaseTurns);
    void bin(unsigned which, unsigned k, float re, float im) {
        float* w = which == 0 ? specA_.data() : specB_.data();
        w[2 * k] += re;
        w[2 * k + 1] += im;
        if (k > top_[which]) top_[which] = k;
    }
    // Add the spectra of two single-cycle or multi-cycle waves given as samples
    // (2^log2Len each), band-limited to bin `kMax`.
    void waves(const float* a, const float* b, unsigned kMax);
    // Render both. The RMS of each table becomes `rms` after LoopTable::gain.
    void finish(LoopTable& a, LoopTable& b, unsigned levels, float cyclesA, float cyclesB, float rms);

private:
    void inverse(unsigned log2n);
    unsigned log2Max_, log2Len_ = 0;
    unsigned top_[2] = {0, 0};
    std::vector<float> re_, im_, specA_, specB_, cos_, sin_, cos3_, sin3_;
};

} // namespace zero::dsp
