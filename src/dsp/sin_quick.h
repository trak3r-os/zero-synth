// ZERO-OS — the cheapest usable sine for sources made of many partials.
#pragma once

#include <cstdint>

namespace zero::dsp {

// sin of a 32-bit phase (a full turn = 2^32) with the quarter-wave fold done
// in integers: float compares stall the Pi's pipeline. Error < 2e-4.
inline float sinQuick(std::uint32_t phase) {
    if ((phase + 0x40000000u) & 0x80000000u) phase = 0x80000000u - phase;
    const float t = static_cast<float>(static_cast<std::int32_t>(phase)) * (1.0f / 4294967296.0f);
    const float t2 = t * t;
    return t * (6.2817469f + t2 * (-41.133231f + t2 * 74.168242f));
}

} // namespace zero::dsp
