// ZERO-OS — wavefolder (West Coast style). Triangle-reflection fold:
// bounded output, adds harmonics as drive increases. Cheap on ARMv6
// (one fmod + branches per sample). Original implementation.
#pragma once

#include <cmath>

namespace zero {

// Fold x into [-1, 1] with the given drive (>= 1). drive = 1 passes
// roughly the fundamental; higher drive folds more harmonics.
inline float wavefold(float x, float drive) {
    float y = x * drive;
    y = std::fmod(y + 1.0f, 4.0f);
    if (y < 0.0f) y += 4.0f;   // [0, 4)
    if (y > 2.0f) y = 4.0f - y; // [0, 2]
    return y - 1.0f;            // [-1, 1] triangle fold
}

// Soft-clip safety after folding (tanh approximation, bounded).
inline float softclip(float x) {
    if (x > 2.0f) return 1.0f;
    if (x < -2.0f) return -1.0f;
    return x - x * x * x * 0.25f; // cheap tanh-ish for |x| <= 2
}

} // namespace zero
