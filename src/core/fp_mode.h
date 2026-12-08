// ZERO-OS — floating-point mode for audio threads.
// Enables flush-to-zero (and denormals-are-zero where the CPU has it) so
// decaying filter/delay tails never reach denormal numbers. On the Pi Zero's
// ARM1176 (VFP11) a denormal operand traps into the kernel's support code and
// a sounding-then-idle engine can burn most of the core in system time.
// Call once at the start of each audio thread; it changes only that thread.
#pragma once

#include <cstdint>

#if defined(__SSE__) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

namespace zero {

inline void enableFlushToZero() {
#if defined(ZERO_DISABLE_FTZ)
    // experiment switch: leave the default FP mode
#elif defined(__arm__) && (defined(__VFP_FP__) || defined(__ARM_PCS_VFP))
    std::uint32_t fpscr;
    asm volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= (1u << 24); // FZ: flush denormals to zero
    asm volatile("vmsr fpscr, %0" : : "r"(fpscr));
#elif defined(__SSE__) || defined(__x86_64__)
    _mm_setcsr(_mm_getcsr() | 0x8040u); // FTZ + DAZ
#endif
}

} // namespace zero
