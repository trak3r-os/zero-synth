#include "dsp/table_synth.h"

#include <algorithm>
#include <cmath>

namespace zero::dsp {

TablePairSynth::TablePairSynth(unsigned log2Max) : log2Max_(log2Max) {
    const unsigned n = 1u << log2Max;
    re_.resize(n);
    im_.resize(n);
    specA_.resize(n + 2);
    specB_.resize(n + 2);
    // Twiddles e^(i pi k / half), stored per stage at [half + k]: read in order
    // whatever the transform size, which is kind to a small data cache.
    cos_.resize(n);
    sin_.resize(n);
    cos3_.resize(n / 2);
    sin3_.resize(n / 2);
    // Computed for the last stage; the others are every 2nd, 4th... of it.
    const unsigned top = n / 2, shift = 32u - log2Max;
    for (unsigned k = 0; k < top; ++k) {
        const std::uint32_t ph = k << shift;
        cos_[top + k] = sinPhase(ph + 0x40000000u);
        sin_[top + k] = sinPhase(ph);
    }
    for (unsigned half = top / 2; half >= 1; half >>= 1)
        for (unsigned k = 0; k < half; ++k) {
            cos_[half + k] = cos_[2 * half + 2 * k];
            sin_[half + k] = sin_[2 * half + 2 * k];
        }
    for (unsigned half = 1; half < top; half <<= 1) // three times the angle of the next stage
        for (unsigned k = 0; k < half; ++k) {
            const float c1 = cos_[half + k], s1 = sin_[half + k], c2 = cos_[2 * half + k], s2 = sin_[2 * half + k];
            cos3_[half + k] = c1 * c2 - s1 * s2;
            sin3_[half + k] = s1 * c2 + c1 * s2;
        }
}

void TablePairSynth::begin(unsigned log2Len) {
    log2Len_ = std::min(log2Len, log2Max_);
    const unsigned n = 1u << log2Len_;
    std::fill(specA_.begin(), specA_.begin() + n + 2, 0.0f);
    std::fill(specB_.begin(), specB_.begin() + n + 2, 0.0f);
    top_[0] = top_[1] = 0;
}

void TablePairSynth::partial(unsigned which, unsigned k, float amp, float phaseTurns) {
    if (k == 0 || k >= (1u << log2Len_) / 2) return;
    // amp * sin(2 pi (k n / N + phase)) as half of a conjugate pair.
    const std::uint32_t ph = static_cast<std::uint32_t>(static_cast<std::int64_t>(phaseTurns * 4294967296.0f));
    bin(which, k, 0.5f * amp * sinPhase(ph), -0.5f * amp * sinPhase(ph + 0x40000000u));
}

// Unnormalised inverse transform x[n] = sum X[k] e^(+2 pi i k n / N), in place,
// decimation in time. The first two stages need no multiplications.
void TablePairSynth::inverse(unsigned log2n) {
    const unsigned n = 1u << log2n;
    float* re = re_.data();
    float* im = im_.data();
    for (unsigned i = 1, j = 0; i < n; ++i) { // bit reversal
        unsigned bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (unsigned i = 0; i + 3 < n; i += 4) {
        const float r0 = re[i] + re[i + 1], i0 = im[i] + im[i + 1];
        const float r1 = re[i] - re[i + 1], i1 = im[i] - im[i + 1];
        const float r2 = re[i + 2] + re[i + 3], i2 = im[i + 2] + im[i + 3];
        const float r3 = re[i + 2] - re[i + 3], i3 = im[i + 2] - im[i + 3];
        re[i] = r0 + r2; im[i] = i0 + i2;
        re[i + 2] = r0 - r2; im[i + 2] = i0 - i2;
        re[i + 1] = r1 - i3; im[i + 1] = i1 + r3; // +i twiddle
        re[i + 3] = r1 + i3; im[i + 3] = i1 - r3;
    }
    unsigned half = 4;
    if (log2n & 1u) { // one radix-2 stage makes the rest pairs
        const float* c = cos_.data() + half;
        const float* s = sin_.data() + half;
        for (unsigned b = 0; b < n; b += 2 * half)
            for (unsigned k = 0; k < half; ++k) {
                const unsigned p = b + k, q = p + half;
                const float tr = re[q] * c[k] - im[q] * s[k], ti = re[q] * s[k] + im[q] * c[k];
                re[q] = re[p] - tr; im[q] = im[p] - ti;
                re[p] += tr; im[p] += ti;
            }
        half = 8;
    }
    // Radix-4: two stages in one pass over memory.
    for (; half < n; half <<= 2) {
        const float* c1 = cos_.data() + half; const float* s1 = sin_.data() + half;
        const float* c2 = cos_.data() + 2 * half; const float* s2 = sin_.data() + 2 * half;
        const float* c3 = cos3_.data() + half; const float* s3 = sin3_.data() + half;
        for (unsigned b = 0; b < n; b += 4 * half) {
            float* __restrict r0 = re + b; float* __restrict i0 = im + b;
            float* __restrict r1 = r0 + half; float* __restrict i1 = i0 + half;
            float* __restrict r2 = r1 + half; float* __restrict i2 = i1 + half;
            float* __restrict r3 = r2 + half; float* __restrict i3 = i2 + half;
            for (unsigned k = 0; k < half; ++k) {
                const float br = r1[k] * c1[k] - i1[k] * s1[k], bi = r1[k] * s1[k] + i1[k] * c1[k];
                const float cr = r2[k] * c2[k] - i2[k] * s2[k], ci = r2[k] * s2[k] + i2[k] * c2[k];
                const float dr = r3[k] * c3[k] - i3[k] * s3[k], di = r3[k] * s3[k] + i3[k] * c3[k];
                const float ar = r0[k], ai = i0[k];
                const float pr = ar + br, pi = ai + bi, mr = ar - br, mi = ai - bi;
                const float qr = cr + dr, qi = ci + di, tr = cr - dr, ti = ci - di;
                r0[k] = pr + qr; i0[k] = pi + qi;
                r2[k] = pr - qr; i2[k] = pi - qi;
                r1[k] = mr - ti; i1[k] = mi + tr; // + i t
                r3[k] = mr + ti; i3[k] = mi - tr;
            }
        }
    }
}

void TablePairSynth::waves(const float* a, const float* b, unsigned kMax) {
    const unsigned n = 1u << log2Len_;
    std::copy(a, a + n, re_.begin());
    std::copy(b, b + n, im_.begin());
    inverse(log2Len_); // of a + ib: the forward transform with k reversed
    const float norm = 0.5f / static_cast<float>(n);
    kMax = std::min(kMax, n / 2 - 1);
    for (unsigned k = 1; k <= kMax; ++k) {
        const float r1 = re_[n - k], i1 = im_[n - k], r2 = re_[k], i2 = im_[k]; // Z[k], Z[-k]
        bin(0, k, (r1 + r2) * norm, (i1 - i2) * norm);
        bin(1, k, (i1 + i2) * norm, (r2 - r1) * norm);
    }
}

void TablePairSynth::finish(LoopTable& a, LoopTable& b, unsigned levels, float cyclesA, float cyclesB, float rms) {
    levels = std::clamp(levels, 1u, LoopTable::kMaxLevels);
    LoopTable* out[2] = {&a, &b};
    const float cycles[2] = {cyclesA, cyclesB};
    unsigned total = 0;
    unsigned offs[LoopTable::kMaxLevels] = {};
    for (unsigned l = 0; l < levels; ++l) { offs[l] = total + 1; total += (1u << (log2Len_ - l)) + 4; }
    for (unsigned w = 0; w < 2; ++w) {
        LoopTable& t = *out[w];
        t.data.assign(total, 0);
        t.levels = levels;
        t.log2Len = log2Len_;
        t.cycles = cycles[w];
        t.topBin = static_cast<float>(std::max(1u, top_[w]));
        for (unsigned l = 0; l < levels; ++l) t.offset[l] = offs[l];
    }
    float store[2] = {0.0f, 0.0f};
    for (unsigned l = 0; l < levels; ++l) {
        const unsigned log2n = log2Len_ - l, n = 1u << log2n;
        std::fill(re_.begin(), re_.begin() + n, 0.0f);
        std::fill(im_.begin(), im_.begin() + n, 0.0f);
        for (unsigned w = 0; w < 2; ++w) {
            const float* s = w == 0 ? specA_.data() : specB_.data();
            const unsigned kMax = std::min(top_[w] >> l, n / 2 - 1);
            for (unsigned k = 1; k <= kMax; ++k) {
                const float sr = s[2 * k], si = s[2 * k + 1];
                if (w == 0) { re_[k] += sr; im_[k] += si; re_[n - k] += sr; im_[n - k] -= si; }
                else { re_[k] -= si; im_[k] += sr; re_[n - k] += si; im_[n - k] += sr; }
            }
        }
        inverse(log2n);
        for (unsigned w = 0; w < 2; ++w) {
            const float* x = w == 0 ? re_.data() : im_.data();
            if (l == 0) { // scale from the full spectrum; the upper levels reuse it
                // Four independent sums: no waiting on the previous result.
                float hi[4] = {1.0e-9f, 1.0e-9f, 1.0e-9f, 1.0e-9f}, sq[4] = {1.0e-9f, 0.0f, 0.0f, 0.0f};
                for (unsigned i = 0; i < n; i += 4)
                    for (unsigned k = 0; k < 4; ++k) {
                        const float v = x[i + k], a2 = v * v;
                        sq[k] += a2;
                        hi[k] = a2 > hi[k] ? a2 : hi[k];
                    }
                const float peak = std::sqrt(std::max(std::max(hi[0], hi[1]), std::max(hi[2], hi[3])));
                const float power = sq[0] + sq[1] + sq[2] + sq[3];
                store[w] = 30000.0f / peak;
                out[w]->gain = rms / (std::sqrt(power / static_cast<float>(n)) * store[w]);
            }
            std::int16_t* d = out[w]->data.data() + offs[l];
            const float g = store[w];
            for (unsigned i = 0; i < n; ++i) // offset so that the cast rounds
                d[i] = static_cast<std::int16_t>(static_cast<std::int32_t>(clampf(x[i] * g, -32767.0f, 32767.0f) + 32768.5f) - 32768);
            d[-1] = d[n - 1];
            d[n] = d[0]; d[n + 1] = d[1]; d[n + 2] = d[2];
        }
    }
}

} // namespace zero::dsp
