#include "engines/wavescan_tables.h"

#include "dsp/fast_math.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace zero {

using namespace dsp;

namespace {

constexpr unsigned kLen = 1024; // analysis and largest synthesis length
constexpr unsigned kHarm = 240;

// Table order. Presets store the index: append, never reorder.
enum Table : unsigned {
    Basic, Reso, Hollow, Harmonic, Pwm, SyncSaw, SyncSine, Vocal, Choir, Organ, FmBell, Metal,
    Glass, Folder, Bits, Chip, Growl, Notches, Neuro, Brass, Chaos, Burst, Robot, Chirp
};

inline float sine(float turns) { // any argument within +-2048 turns
    return sinPhase(static_cast<std::uint32_t>(static_cast<std::int32_t>(turns * 1048576.0f)) << 12);
}
inline float bell(float x) { return exp2Fast(-x * x); } // 1 at 0, half at |x| = 1
inline float mixf(float a, float b, float t) { return a + (b - a) * clampf(t, 0.0f, 1.0f); }

struct Spectrum { float c[kHarm + 1], s[kHarm + 1]; }; // cosine and sine parts of harmonics 1..240

class Builder {
public:
    Builder() {
        for (unsigned i = 0; i < kLen * 3 / 4; ++i) {
            wr_[i] = sinPhase((i << 22) + 0x40000000u);
            wi_[i] = sinPhase(i << 22);
        }
        for (unsigned i = 0; i < kLen; ++i)
            reverse_[i] = static_cast<std::uint16_t>(i == 0 ? 0 : (reverse_[i >> 1] >> 1) | ((i & 1u) * (kLen / 2)));
        for (unsigned h = 0; h <= kHarm; ++h) { // undoes the treble loss of the linear read
            const float x = kPi * static_cast<float>(h) / static_cast<float>(kLen);
            const float sinc = 1.0f - x * x * (1.0f / 6.0f) + x * x * x * x * (1.0f / 120.0f);
            lift_[h] = 1.0f / (sinc * sinc);
        }
        NoiseGen n;
        n.seed(2024);
        for (unsigned h = 0; h <= kHarm; ++h) {
            const std::uint32_t p = n.nextU32();
            phaseC_[h] = sinPhase(p + 0x40000000u);
            phaseS_[h] = sinPhase(p);
        }
        for (auto& key : chaos_)
            for (float& a : key) { const float r = 0.5f + 0.5f * n.next(); a = r * r * r; }
    }

    // Two neighbouring frames share one complex FFT each way.
    void framePair(unsigned table, unsigned frame, std::int16_t* const out[2][WaveTableBank::kMips]) {
        Spectrum sp[2];
        bool analyse = false;
        for (unsigned k = 0; k < 2; ++k) {
            const float t = static_cast<float>(frame + k) / static_cast<float>(WaveTableBank::kFrames - 1);
            std::memset(&sp[k], 0, sizeof(Spectrum));
            if (waveform(table, t, k == 0 ? re_ : im_)) analyse = true;
            else harmonics(table, t, sp[k]);
        }
        if (analyse) split(sp);
        float gain[2] = {1.0f, 1.0f};
        for (unsigned m = 0; m < WaveTableBank::kMips; ++m) {
            const unsigned n = WaveTableBank::size(m), top = WaveTableBank::harmonics(m), stretch = kLen / n;
            std::memset(re_, 0, n * sizeof(float));
            std::memset(im_, 0, n * sizeof(float));
            for (unsigned h = 1; h <= top; ++h) {
                const float g = 0.5f * lift_[h * stretch];
                const float ac = sp[0].c[h] * g, as = sp[0].s[h] * g, bc = sp[1].c[h] * g, bs = sp[1].s[h] * g;
                const unsigned up = reverse_[h] / stretch, down = reverse_[n - h] / stretch;
                re_[up] = ac + bs;   im_[up] = bc - as;   // A + iB at +h ...
                re_[down] = ac - bs; im_[down] = bc + as; // ... and at -h
            }
            transform(re_, im_, n);
            for (unsigned k = 0; k < 2; ++k) {
                const float* x = k == 0 ? re_ : im_;
                float sum = 1.0e-9f, peak = 1.0e-9f;
                for (unsigned i = 0; i < n; ++i) { sum += x[i] * x[i]; peak = std::max(peak, std::fabs(x[i])); }
                // Equal loudness, unless the wave is too spiky for the headroom. The
                // darker versions follow the brightest one; a few of them ring higher.
                if (m == 0) gain[k] = 0.42f / std::sqrt(sum / static_cast<float>(n));
                gain[k] = std::min(gain[k], 0.97f / peak);
                const float scale = gain[k] * WaveTableBank::kScale;
                std::int16_t* o = out[k][m];
                for (unsigned i = 0; i < n; ++i) o[i] = static_cast<std::int16_t>(x[i] * scale);
                o[n] = o[0];
            }
        }
    }

private:
    // Inverse FFT (e^+i), unnormalised, for a power of two up to kLen. Input in
    // bit-reversed order. Radix 4: about half the memory traffic and stalls of
    // the plain radix-2 loop, which made up most of the start-up time.
    void transform(float* re, float* im, unsigned n) const {
        unsigned half = 1;
        for (unsigned m = n; m > 1; m >>= 2)
            if (m == 2) { // odd power of two: one radix-2 pass first
                for (unsigned a = 0; a < n; a += 2) {
                    const float xr = re[a + 1], xi = im[a + 1];
                    re[a + 1] = re[a] - xr; im[a + 1] = im[a] - xi;
                    re[a] += xr; im[a] += xi;
                }
                half = 2;
            }
        for (; half < n; half *= 4) {
            const unsigned step = kLen / (4 * half);
            for (unsigned k = 0; k < half; ++k) {
                const float r1 = wr_[2 * k * step], i1 = wi_[2 * k * step];
                const float r2 = wr_[k * step], i2 = wi_[k * step];
                const float r3 = wr_[3 * k * step], i3 = wi_[3 * k * step];
                for (unsigned a = k; a < n; a += 4 * half) {
                    const unsigned b = a + half, c = b + half, d = c + half;
                    const float br = re[b] * r1 - im[b] * i1, bi = re[b] * i1 + im[b] * r1;
                    const float cr = re[c] * r2 - im[c] * i2, ci = re[c] * i2 + im[c] * r2;
                    const float dr = re[d] * r3 - im[d] * i3, di = re[d] * i3 + im[d] * r3;
                    const float sr = re[a] + br, si = im[a] + bi, tr = re[a] - br, ti = im[a] - bi;
                    const float ur = cr + dr, ui = ci + di, vr = cr - dr, vi = ci - di;
                    re[a] = sr + ur; im[a] = si + ui;
                    re[c] = sr - ur; im[c] = si - ui;
                    re[b] = tr - vi; im[b] = ti + vr;
                    re[d] = tr + vi; im[d] = ti - vr;
                }
            }
        }
    }

    // Harmonics of the two waveforms waiting in re_ / im_.
    void split(Spectrum* sp) {
        transform(re_, im_, kLen); // e^+i: bin h holds the conjugate of the usual one
        const float g = 1.0f / static_cast<float>(kLen);
        for (unsigned h = 1; h <= kHarm; ++h) {
            const float pr = re_[h], pi = im_[h], qr = re_[kLen - h], qi = im_[kLen - h];
            sp[0].c[h] = (pr + qr) * g; sp[0].s[h] = (pi - qi) * g;
            sp[1].c[h] = (pi + qi) * g; sp[1].s[h] = (qr - pr) * g;
        }
    }

    // --- tables given as a waveform: fills x (bit-reversed) and returns true
    bool waveform(unsigned table, float t, float* x) const {
        const auto fill = [&](auto f) {
            for (unsigned i = 0; i < kLen; ++i) x[reverse_[i]] = f(static_cast<float>(i) * (1.0f / kLen));
            return true;
        };
        switch (table) {
        case SyncSaw: {
            const float r = 1.0f + 5.0f * t; // even steps: neighbouring frames stay in phase
            return fill([=](float p) {
                const float q = p * r;
                return 2.0f * (q - static_cast<float>(static_cast<int>(q))) - 1.0f;
            });
        }
        case SyncSine: {
            const float r = 1.0f + 8.0f * t;
            return fill([=](float p) { return (1.0f - p) * sine(p * r); });
        }
        case FmBell: {
            const float a = 0.65f * t, b = 0.35f * t * t;
            return fill([=](float p) { return sine(p + a * sine(2.0f * p) + b * sine(7.0f * p)); });
        }
        case Metal: {
            const float a = 0.12f + 0.45f * t, b = 0.55f * t * t;
            return fill([=](float p) {
                return 0.55f * sine(p) + sine(3.0f * p + a * sine(7.0f * p) + b * sine(11.0f * p));
            });
        }
        case Folder: {
            const float g = 0.24f + 1.9f * t, b = 0.06f * sine(1.5f * t);
            return fill([=](float p) { return sine(g * sine(p) + b); });
        }
        case Bits: {
            // An eight-bit ramp losing resolution while its bits get crossed.
            const unsigned cross = static_cast<unsigned>(t * 96.0f);
            const float steps = 128.0f * exp2Fast(-5.5f * t), inv = 1.0f / steps;
            return fill([=](float p) {
                const unsigned v = static_cast<unsigned>(p * 256.0f);
                const float y = static_cast<float>((v ^ ((v * 3u) & cross)) & 255u) * (1.0f / 128.0f); // 0..2
                return (static_cast<float>(static_cast<int>(y * steps)) + 0.5f) * inv - 1.0f;
            });
        }
        case Chip: {
            // Eight fixed console-style waves; the scan clicks from one to the next.
            const unsigned k = std::min(7u, static_cast<unsigned>(t * 8.0f));
            return fill([=](float p) {
                const unsigned s = static_cast<unsigned>(p * 32.0f);
                switch (k) {
                case 0: return s < 16u ? static_cast<float>(s) - 7.5f : 23.5f - static_cast<float>(s); // 4-bit triangle
                case 1: return p < 0.5f ? 7.5f : -7.5f;
                case 2: return p < 0.25f ? 7.5f : -7.5f;
                case 3: return p < 0.125f ? 7.5f : -7.5f;
                case 4: return static_cast<float>(s >> 1) - 7.5f;                  // 4-bit saw
                case 5: return static_cast<float>((s ^ (s >> 2)) & 15u) - 7.5f;    // crossed ramp
                case 6: return static_cast<float>((s * 5u + (s >> 3) * 3u) & 15u) - 7.5f;
                default: return static_cast<float>((s * s * 7u + s) & 15u) - 7.5f; // buzzing hash
                }
            });
        }
        case Growl: {
            const float a = 0.15f + 0.55f * t, b = 0.22f * (0.5f - 0.5f * sine(2.0f * t + 0.25f));
            const float g = 1.2f + 2.5f * t;
            return fill([=](float p) {
                const float y = sine(p + a * sine(2.0f * p) + b * sine(5.0f * p + 0.25f));
                return satCubic(g * y) + 0.35f * sine(p);
            });
        }
        case Neuro: {
            const float a = 0.10f + 0.30f * t, g = 0.35f + 0.95f * (0.5f - 0.5f * sine(1.5f * t + 0.25f)), b = 0.18f * t;
            return fill([=](float p) {
                const float y = sine(p + a * sine(3.0f * p) + b * sine(8.0f * p));
                return sine(g * y + 0.05f) + 0.3f * sine(p);
            });
        }
        case Burst: {
            const float r = 3.0f * exp2Fast(3.8f * t);
            return fill([=](float p) {
                const float u = p * r * (1.0f / 3.0f); // three cycles, then silence
                if (u >= 1.0f) return 0.0f;
                const float w = 4.0f * u * (1.0f - u);
                return w * w * sine(p * r);
            });
        }
        case Robot: {
            // Two resonances crossing each other inside a decaying period.
            const float f1 = 2.0f + 9.0f * t, f2 = 22.0f - 15.0f * t;
            return fill([=](float p) {
                const float w = (1.0f - p) * (1.0f - p);
                return w * (sine(f1 * p) + 0.7f * sine(f2 * p)) + 0.25f * sine(p);
            });
        }
        case Chirp: {
            const float n = 2.0f + 16.0f * t;
            return fill([=](float p) { return sine(n * p * (1.0f - p)) * (0.4f + 0.6f * sine(0.5f * p)); });
        }
        default: return false;
        }
    }

    // --- tables given as a spectrum
    static void vowel(const float (*path)[3], unsigned stops, float t, float* hz) {
        const float pos = t * static_cast<float>(stops - 1);
        const unsigned i = std::min(stops - 2, static_cast<unsigned>(pos));
        for (unsigned k = 0; k < 3; ++k) hz[k] = mixf(path[i][k], path[i + 1][k], pos - static_cast<float>(i));
    }

    void harmonics(unsigned table, float t, Spectrum& sp) const {
        static constexpr float kVowels[6][3] = {{320, 720, 2350}, {460, 830, 2500}, {740, 1180, 2550},
                                                {500, 1820, 2560}, {290, 2250, 3000}, {330, 1500, 2300}};
        static constexpr float kChoir[4][3] = {{330, 700, 2700}, {440, 880, 2800}, {700, 1150, 2850}, {420, 1950, 2700}};
        static constexpr unsigned kPipe[9] = {1, 2, 3, 4, 6, 8, 10, 12, 16};
        static constexpr float kStops[6][9] = {
            {8, 0, 0, 0, 0, 0, 0, 0, 0}, {8, 8, 4, 0, 0, 0, 0, 0, 0}, {8, 8, 8, 0, 0, 0, 0, 0, 8},
            {6, 8, 8, 6, 0, 0, 0, 0, 0}, {8, 0, 8, 0, 8, 0, 6, 8, 0}, {8, 8, 8, 8, 8, 8, 8, 8, 8}};
        static constexpr unsigned kGlass[8] = {1, 4, 9, 13, 21, 30, 43, 58};
        float f[3] = {};
        if (table == Vocal) vowel(kVowels, 6, t, f);
        if (table == Choir) vowel(kChoir, 4, t, f);
        if (table == Organ) {
            const float pos = t * 5.0f;
            const unsigned i = std::min(4u, static_cast<unsigned>(pos));
            for (unsigned k = 0; k < 9; ++k) sp.s[kPipe[k]] = mixf(kStops[i][k], kStops[i + 1][k], pos - static_cast<float>(i));
            return;
        }
        if (table == Glass) {
            for (unsigned k = 0; k < 8; ++k)
                sp.s[kGlass[k]] = (k == 0 ? 0.75f : 0.0f) + 0.9f * bell((static_cast<float>(k) - 7.0f * t) * 0.7f) +
                                  0.12f / static_cast<float>(k + 1);
            return;
        }
        const float key = 7.0f * t;
        const unsigned chaos = std::min(6u, static_cast<unsigned>(key));
        const float cutoff = 1.5f * exp2Fast(6.2f * t);
        for (unsigned h = 1; h <= kHarm; ++h) {
            const float x = static_cast<float>(h), inv = 1.0f / x;
            const float odd = (h & 1u) ? 1.0f : 0.0f;
            switch (table) {
            case Basic: { // sine > triangle > saw > square > thin pulse
                const float tri = odd * inv * inv * ((h & 2u) ? -1.0f : 1.0f);
                if (t < 0.25f) sp.s[h] = h == 1 ? 1.0f : tri * 4.0f * t;
                else if (t < 0.5f) sp.s[h] = mixf(tri, inv, 4.0f * t - 1.0f);
                else if (t < 0.75f) sp.s[h] = inv * (1.0f + (2.0f * odd - 1.0f) * (4.0f * t - 2.0f));
                else pulse(sp, h, 0.5f - 0.42f * (4.0f * t - 3.0f));
                break;
            }
            case Pwm: pulse(sp, h, 0.5f - 0.47f * t); break;
            case Reso: sp.s[h] = inv * resonance(x, cutoff, 7.0f); break;
            case Hollow: sp.s[h] = odd * inv * resonance(x, cutoff, 9.0f); break;
            case Harmonic: sp.s[h] = (h == 1 ? 0.7f : 0.0f) + bell((x - 1.0f - 31.0f * t) * 0.9f); break;
            case Vocal: {
                float a = 0.02f * inv;
                static constexpr float kGain[3] = {1.0f, 0.75f, 0.45f};
                for (unsigned k = 0; k < 3; ++k)
                    a += kGain[k] * bell((x * 110.0f - f[k]) * (1.0f / (55.0f + 0.05f * f[k])));
                sp.s[h] = a * exp2Fast(-0.05f * x) + (h == 1 ? 0.25f : 0.0f);
                break;
            }
            case Choir: {
                float a = 0.05f * inv;
                static constexpr float kGain[3] = {1.0f, 0.5f, 0.35f};
                for (unsigned k = 0; k < 3; ++k)
                    a += kGain[k] * bell((x * 165.0f - f[k]) * (1.0f / (110.0f + 0.09f * f[k])));
                sp.c[h] = a * phaseC_[h];
                sp.s[h] = a * phaseS_[h];
                break;
            }
            case Notches: {
                const float d = 0.012f * exp2Fast(5.3f * t); // delay of the comb, as a part of the period
                sp.s[h] = inv * (1.0f + 0.93f * sine(x * d + 0.25f));
                sp.c[h] = -inv * 0.93f * sine(x * d);
                break;
            }
            case Brass: {
                const float r = x / (1.3f + 38.0f * t * t);
                const float peak = 1.0f + 1.5f * t * bell((x - 9.0f) * 0.25f);
                sp.s[h] = peak / (std::sqrt(x) * (1.0f + r * r * r));
                break;
            }
            case Chaos: {
                const float a = 3.0f * inv * mixf(chaos_[chaos][h], chaos_[chaos + 1][h], key - static_cast<float>(chaos));
                sp.c[h] = a * phaseC_[h];
                sp.s[h] = a * phaseS_[h];
                break;
            }
            default: sp.s[h] = inv; break;
            }
        }
        if (table == Chaos) { sp.c[1] = 0.0f; sp.s[1] = 0.8f; } // a steady fundamental
    }

    static float resonance(float h, float cutoff, float q) {
        const float r = h / cutoff, r2 = r * r;
        return (1.0f + q * bell((h - cutoff) / (0.10f * cutoff + 0.7f))) / (1.0f + r2 * r2);
    }
    static void pulse(Spectrum& sp, unsigned h, float width) { // saw(p) - saw(p - width)
        const float inv = 1.0f / static_cast<float>(h), a = static_cast<float>(h) * width;
        sp.s[h] = inv * (1.0f - sine(a + 0.25f));
        sp.c[h] = inv * sine(a);
    }

    float wr_[kLen * 3 / 4], wi_[kLen * 3 / 4];
    std::uint16_t reverse_[kLen];
    float re_[kLen], im_[kLen];
    float lift_[kHarm + 1];
    float phaseC_[kHarm + 1], phaseS_[kHarm + 1];
    float chaos_[8][kHarm + 1];
};

} // namespace

std::vector<std::string> WaveTableBank::names() {
    return {"BASIC", "RESO",    "HOLLOW",  "HARMONIC", "PWM",   "SYNC SAW", "SYNC SINE", "VOCAL",
            "CHOIR", "ORGAN",   "FM BELL", "METAL",    "GLASS", "FOLDER",   "BITS",      "CHIP",
            "GROWL", "NOTCHES", "NEURO",   "BRASS",    "CHAOS", "BURST",    "ROBOT",     "CHIRP"};
}

const WaveTableBank& WaveTableBank::instance() {
    static const WaveTableBank bank;
    return bank;
}

WaveTableBank::WaveTableBank() : samples_(static_cast<std::size_t>(kTables) * kFrames * kFrameTotal) {
    const auto builder = std::make_unique<Builder>(); // ~30 KB of work space, too much for some stacks
    for (unsigned t = 0; t < kTables; ++t)
        for (unsigned f = 0; f < kFrames; f += 2) {
            std::int16_t* out[2][kMips];
            for (unsigned m = 0; m < kMips; ++m)
                for (unsigned k = 0; k < 2; ++k)
                    out[k][m] = samples_.data() + (data(t, m) - samples_.data()) + (f + k) * (size(m) + 1);
            builder->framePair(t, f, out);
        }
    for (unsigned i = 0; i <= kLongest; ++i) {
        const float x = sinPhase(i << 22);
        sine_.push_back(static_cast<std::int16_t>(x * kScale));
        sub_.push_back(static_cast<std::int16_t>(satCubic(1.35f * x) * kScale));
    }
}

} // namespace zero
