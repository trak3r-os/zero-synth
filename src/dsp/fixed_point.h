// ZERO-OS — 16 x 16 and 32 x 16 bit multiplies for integer audio loops.
// The ARM1176 has them as single-cycle DSP instructions (ARMv5TE, so no NEON
// involved); GCC does not find them by itself, hence the one-line assembly. The
// portable versions give the same results on every other machine.
#pragma once

#include <cstdint>

namespace zero::dsp {

// mul16: a * b of the low halves. mulHigh: (a * low half of b) >> 16. All signed.
#if defined(__ARM_FEATURE_DSP) && defined(__arm__)
inline std::int32_t mul16(std::int32_t a, std::int32_t b) {
    std::int32_t r;
    asm("smulbb %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
inline std::int32_t mulAdd16(std::int32_t a, std::int32_t b, std::int32_t sum) {
    std::int32_t r;
    asm("smlabb %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(sum));
    return r;
}
inline std::int32_t mulHigh(std::int32_t a, std::int32_t b) {
    std::int32_t r;
    asm("smulwb %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
inline std::int32_t mulAddHigh(std::int32_t a, std::int32_t b, std::int32_t sum) {
    std::int32_t r;
    asm("smlawb %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(sum));
    return r;
}
#else
inline std::int32_t mul16(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::int16_t>(a)) * static_cast<std::int16_t>(b);
}
inline std::int32_t mulAdd16(std::int32_t a, std::int32_t b, std::int32_t sum) { return sum + mul16(a, b); }
inline std::int32_t mulHigh(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>((static_cast<std::int64_t>(a) * static_cast<std::int16_t>(b)) >> 16);
}
inline std::int32_t mulAddHigh(std::int32_t a, std::int32_t b, std::int32_t sum) { return sum + mulHigh(a, b); }
#endif

} // namespace zero::dsp
