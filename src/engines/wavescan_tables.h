// ZERO-OS — wavetable bank of the WAVESCAN engine: 24 tables of 32 frames,
// computed from original formulas (no sampled or copied wave data).
//
// Every frame is stored as eight band-limited versions, one per octave, with at
// least four samples per cycle of its highest harmonic, so a linear read stays
// clean. int16 samples: the longest cycle is 2 KB, which keeps the 16 KB data
// cache of the Pi Zero useful.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zero {

class WaveTableBank {
public:
    static constexpr unsigned kTables = 24, kFrames = 32, kMips = 8;
    // Full scale. One bit of headroom: the difference of two samples still fits
    // in 16 bits, so the oscillator can use the ARM11's one-cycle multiplies.
    static constexpr float kScale = 16383.0f;

    // The one bank of the process: 3.2 MB, built by the first call (0.4 s on the
    // Pi Zero), read-only ever after and shared by all engine instances. Safe to
    // call from several threads at once: C++ guarantees that exactly one of them
    // builds a function-local static while the others wait for it. That wait is
    // why it belongs in initialize() and never in the audio thread; the engine
    // keeps the reference and never comes back here while it plays.
    static const WaveTableBank& instance();
    static std::vector<std::string> names();

    static constexpr unsigned kLongest = 1024;
    static constexpr unsigned size(unsigned mip) { return mip < 5 ? kLongest >> mip : 32u; }
    static constexpr unsigned harmonics(unsigned mip) { return 240u >> mip; } // 240, 120 ... 3, 1
    // First sample of a table's mip level. Frames follow each other; each one
    // has size(mip) + 1 samples, the last repeating the first.
    const std::int16_t* data(unsigned table, unsigned mip) const {
        static constexpr unsigned kOffset[kMips] = {0, 1025, 1538, 1795, 1924, 1989, 2022, 2055};
        return samples_.data() + kFrames * (table * kFrameTotal + kOffset[mip]);
    }
    // Two plain cycles for the oscillators beside the tables: a sine, and a
    // slightly overdriven one for the sub. Full scale, kLongest + 1 samples.
    const std::int16_t* sine() const { return sine_.data(); }
    const std::int16_t* sub() const { return sub_.data(); }

private:
    WaveTableBank();
    static constexpr unsigned kFrameTotal = 2088; // samples of all mip levels of one frame
    std::vector<std::int16_t> samples_, sine_, sub_;
};

} // namespace zero
