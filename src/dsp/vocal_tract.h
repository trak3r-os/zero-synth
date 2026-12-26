// ZERO-OS — the human vocal tract as a digital waveguide.
// The throat and mouth are a chain of short tubes; at every joint part of the
// travelling wave is reflected (Kelly and Lochbaum's model, in its one-multiply
// form). Resonances are not filters set to a formant table: they come out of
// the shape, so moving the tongue, closing the lips or opening the nose does
// everything at once, transitions and closures included.
//
// A section is half a sample long (4 mm at 44.1 kHz), so at any moment each one
// holds a wave travelling either up or down: even joints work first, odd joints
// next. All joints of a half step are independent, which is what a pipelined
// scalar FPU wants (dsp/wave_joints.h).
//
// Vowels are area functions (cm2 from the glottis to the lips, stored as log2).
// They were fitted offline so that the poles of exactly this waveguide fall on
// published averages for men: Peterson and Barney 1952 (A I U EH AE ER),
// Hillenbrand et al. 1995 (E O), neutral tube (UH), a front rounded vowel (UE).
// tests/test_body.cpp measures the result.
//
// The source is the derivative of the glottal flow, therefore the output is
// already the radiated pressure. Shapes are set at control rate on a grid of 24
// points, the joints follow in small steps; while nothing moves that is free.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/wave_joints.h"

#include <algorithm>
#include <cstdint>

namespace zero::dsp {

enum class Vowel : std::uint8_t { A, E, I, O, U, EH, AE, UH, UE, ER };
constexpr unsigned kVowelCount = 10;
constexpr unsigned kTractGrid = 24;

struct VowelShapes {
    static const float* logArea(Vowel v) {
        static constexpr float kTable[kVowelCount][kTractGrid] = {
            {0.03f, -0.10f, -0.22f, -0.35f, -0.55f, -0.75f, -0.84f, -0.79f, -0.59f, -0.31f, 0.02f, 0.39f,
             0.79f, 1.22f, 1.68f, 2.14f, 2.60f, 3.00f, 3.25f, 3.31f, 3.21f, 2.88f, 2.35f, 1.70f}, // A
            {-1.10f, -0.63f, -0.09f, 0.49f, 0.99f, 1.41f, 1.77f, 2.06f, 2.22f, 2.25f, 2.13f, 1.89f,
             1.56f, 1.21f, 0.87f, 0.60f, 0.44f, 0.45f, 0.65f, 0.99f, 1.39f, 1.80f, 2.19f, 2.59f}, // E
            {-1.02f, -0.37f, 0.36f, 1.11f, 1.74f, 2.23f, 2.59f, 2.81f, 2.87f, 2.77f, 2.55f, 2.20f,
             1.76f, 1.26f, 0.69f, 0.07f, -0.50f, -0.91f, -1.03f, -0.86f, -0.50f, -0.03f, 0.52f, 1.09f}, // I
            {0.74f, 0.52f, 0.35f, 0.23f, 0.12f, 0.03f, -0.03f, -0.08f, -0.17f, -0.26f, -0.30f, -0.16f,
             0.17f, 0.64f, 1.21f, 1.80f, 2.38f, 2.86f, 3.12f, 3.08f, 2.67f, 1.88f, 0.73f, -0.61f}, // O
            {1.85f, 1.24f, 0.90f, 1.03f, 1.47f, 2.01f, 2.39f, 2.41f, 2.06f, 1.47f, 0.82f, 0.22f,
             -0.27f, -0.57f, -0.53f, -0.01f, 0.87f, 1.83f, 2.54f, 2.72f, 2.27f, 1.20f, -0.33f, -1.94f}, // U
            {-0.63f, -0.28f, 0.13f, 0.54f, 0.87f, 1.13f, 1.37f, 1.59f, 1.76f, 1.84f, 1.81f, 1.66f,
             1.41f, 1.14f, 0.90f, 0.76f, 0.75f, 0.88f, 1.11f, 1.37f, 1.61f, 1.80f, 1.94f, 2.05f}, // EH
            {-0.80f, -0.54f, -0.23f, 0.09f, 0.34f, 0.56f, 0.77f, 1.00f, 1.23f, 1.41f, 1.49f, 1.47f,
             1.37f, 1.24f, 1.15f, 1.15f, 1.27f, 1.48f, 1.74f, 1.99f, 2.21f, 2.37f, 2.48f, 2.56f}, // AE
            {-0.37f, 0.12f, 0.62f, 1.08f, 1.36f, 1.50f, 1.55f, 1.58f, 1.59f, 1.61f, 1.61f, 1.61f,
             1.60f, 1.57f, 1.54f, 1.54f, 1.57f, 1.64f, 1.72f, 1.74f, 1.67f, 1.45f, 1.10f, 0.67f}, // UH
            {0.27f, 0.50f, 0.78f, 1.08f, 1.32f, 1.56f, 1.86f, 2.21f, 2.53f, 2.76f, 2.80f, 2.58f,
             2.11f, 1.41f, 0.57f, -0.28f, -0.91f, -1.12f, -0.86f, -0.33f, 0.06f, -0.01f, -0.61f, -1.50f}, // UE
            {0.46f, 0.27f, 0.11f, -0.03f, -0.16f, -0.20f, -0.07f, 0.26f, 0.75f, 1.30f, 1.75f, 1.99f,
             1.89f, 1.45f, 0.76f, 0.07f, -0.26f, 0.02f, 0.84f, 1.84f, 2.48f, 2.31f, 1.30f, -0.13f}, // ER
        };
        return kTable[static_cast<unsigned>(v)];
    }
};

class VocalTract {
public:
    static constexpr unsigned kMaxSections = 164; // 29 cm at 96 kHz
    static constexpr unsigned kMaxNose = 108;
    static constexpr float kSpeedOfSound = 35000.0f; // cm/s, warm and humid
    static constexpr float kOpen = 40.0f;            // a constriction this wide does nothing
    static constexpr unsigned kStep = 8;             // samples between two small moves of the joints

    struct Pose {
        const float* logArea = nullptr; // kTractGrid values
        float length = 17.5f;           // cm
        float lips = 0.0f;              // octaves of area at the lips
        float larynx = 0.0f;            // 0..1: narrow tube above the glottis (singer's ring)
        float place = 1.0f;             // constriction: 0 glottis .. 1 lips
        float gap = kOpen;              // its area in cm2, 0 = shut
        float velum = 0.0f;             // opening to the nose in cm2
    };

    VocalTract() { reset(); }
    void prepare(float sr) { sr_ = sr; reset(); }
    void reset() {
        mouth_.clear();
        nose_.clear();
        std::fill(k_[0], k_[0] + 2 * kRow, 0.0f);
        ends_ = Ends{};
        noseLp_ = 0.0f;
        primed_ = noseOn_ = false;
        n_ = noseN_ = 0;
        clock_ = steps_ = 0;
    }

    // Control rate; the next `samples` (a multiple of kStep) move to this shape.
    void pose(const Pose& p, unsigned samples) {
        const float exact = clampf(2.0f * p.length * sr_ * (1.0f / kSpeedOfSound), 8.0f, static_cast<float>(kMaxSections) - 1.0f);
        const unsigned n = static_cast<unsigned>(exact);
        if (n != n_ || exact != exact_) resize(n, exact);

        float a[kTractGrid]; // log2 cm2
        std::copy(p.logArea, p.logArea + kTractGrid, a);
        for (unsigned i = 0; i < 5; ++i) a[19 + i] += p.lips * (0.1f + 0.2f * static_cast<float>(i));
        for (unsigned i = 0; i < 4; ++i) a[i] -= p.larynx * (2.0f - 0.5f * static_cast<float>(i));
        if (p.gap < kOpen) {
            // The tongue tip, its back or the lips make a parabolic pass.
            const int centre = static_cast<int>(clampf(p.place, 0.0f, 0.99f) * static_cast<float>(kTractGrid));
            for (int i = std::max(0, centre - 4); i <= std::min(static_cast<int>(kTractGrid) - 1, centre + 4); ++i) {
                const float d = static_cast<float>(i - centre);
                a[i] = std::min(a[i], log2Fast(p.gap + 1.0e-4f + 1.7f * d * d));
            }
            place_ = std::min(n - 1u, static_cast<unsigned>((static_cast<float>(centre) + 1.0f) * exact * (1.0f / kTractGrid)) + 1u);
        }
        // Reflection of a joint: (A - B) / (A + B) = -tanh(ln(B / A) / 2). Worked
        // out per grid cell; a joint takes its share of the one or two it covers.
        float cell[kTractGrid + 1];
        cell[0] = cell[kTractGrid] = 0.0f;
        const float invPitch = 1.0f / pitch_;
        for (unsigned i = 1; i < kTractGrid; ++i) cell[i] = reflection((a[i] - a[i - 1]) * pitch_) * invPitch;

        steps_ = primed_ ? samples / kStep : 0u;
        clock_ = 0;
        const float part = primed_ ? 1.0f / static_cast<float>(steps_) : 1.0f;
        const float lipArea = exp2Fast(a[kTractGrid - 1]);
        head(kLipArea, lipArea, part);
        head(kRadiation, mouthCoef(lipArea), part);
        head(kFraction, exact - static_cast<float>(n), part);
        head(kEntry, 1.0f / (0.15f + exp2Fast(a[0])), part); // a narrow entry turns the same flow into more pressure
        const bool wasOn = noseOn_;
        poseNose(p.velum, exp2Fast(a[10]), exp2Fast(a[11]), part);
        for (unsigned row = 0; row < 2; ++row)
            for (unsigned i = 0; i < joints_[row]; ++i) {
                const unsigned c = at_[row][i];
                const float to = cell[c] * share_[row][i] + cell[c + 1u] * (pitch_ - share_[row][i]);
                dk_[row][i] = (to - k_[row][i]) * part;
            }
        if (noseOn_) k_[0][port_] = dk_[0][port_] = 0.0f; // the three-way joint takes over here
        else if (wasOn) { k_[0][port_] += dk_[0][port_]; dk_[0][port_] = 0.0f; }
        if (!primed_) { move(); primed_ = true; }
        coefficients();
    }
    // Nothing changed since the last pose(): hold it.
    void hold() { steps_ = 0; }

    // `source`: change of the glottal flow; `hiss`: turbulence born at the
    // constriction (may be null); `glottis`: reflection at the vocal folds,
    // 0.93 shut .. 0.6 breathy. Adds into `out`.
    void render(const float* source, const float* hiss, float glottis, float* out, unsigned count) {
        while (count > 0) {
            if (steps_ > 0 && clock_ == 0) {
                move();
                coefficients();
                --steps_;
            }
            const unsigned m = std::min(count, kStep - clock_);
            clock_ = (clock_ + m) & (kStep - 1u);
            if (n_ & 1u) {
                if (noseOn_) run<true, true>(source, hiss, glottis, out, m);
                else run<false, true>(source, hiss, glottis, out, m);
            } else {
                if (noseOn_) run<true, false>(source, hiss, glottis, out, m);
                else run<false, false>(source, hiss, glottis, out, m);
            }
            source += m;
            out += m;
            if (hiss) hiss += m;
            count -= m;
        }
    }

    unsigned sections() const { return n_; }

    // log2 for x > 0, error below 0.01: enough for a tongue.
    static float log2Fast(float x) {
        std::uint32_t bits;
        std::memcpy(&bits, &x, sizeof(bits));
        const float e = static_cast<float>(static_cast<std::int32_t>(bits >> 23) - 127);
        bits = (bits & 0x007FFFFFu) | 0x3F800000u;
        float m;
        std::memcpy(&m, &bits, sizeof(m));
        return e + (m - 1.0f) * (1.0f + 0.3437f * (2.0f - m));
    }

private:
    static constexpr float kLoss = 0.98885f;     // soft walls: there and back through four sections
    static constexpr float kNoseLoss = 0.94f;    // softer, folded walls
    static constexpr float kLipReflection = 0.985f;
    static constexpr float kNostrils = 1.3f;     // cm2
    static constexpr unsigned kRow = 88;         // joints of one parity, a multiple of eight

    // Waves of a tube. Section 2i sends r[i] to the right and section 2i+1
    // sends l[i] to the left at the start of a sample. The waves stay where
    // they are and the origins move instead, until there is no room left.
    struct Tube {
        static constexpr unsigned kDrift = 32;
        float right[kRow + kDrift + 8], left[kRow + kDrift + 8];
        unsigned drift;

        void clear() {
            std::fill(right, right + kRow + kDrift + 8, 0.0f);
            std::fill(left, left + kRow + kDrift + 8, 0.0f);
            drift = 0;
        }
        float* r() { return right + kDrift - drift; }
        float* l() { return left + drift; }
        void room(unsigned samples, unsigned used) {
            if (drift + samples <= kDrift) return;
            std::memmove(right + kDrift, r(), used * sizeof(float));
            std::memmove(left, l(), used * sizeof(float));
            drift = 0;
        }
        void silence(unsigned from, unsigned to) { // new sections start empty
            // Two plain pointers: with a conditional in front of the index,
            // GCC 13's -fsanitize=undefined build writes to a wrong address.
            float* const even = r();
            float* const odd = l();
            for (unsigned c = from; c < to; ++c) {
                if (c & 1u) odd[c >> 1] = 0.0f;
                else even[c >> 1] = 0.0f;
            }
        }
    };
    enum Head : unsigned { kLipArea, kRadiation, kFraction, kEntry, kPortThroat, kPortMouth, kPortNose, kPortNext, kHeads };

    static float reflection(float octaves) {
        const float x = octaves * 0.34657359f;
        if (x < 0.5f && x > -0.5f) { const float x2 = x * x; return -x * (1.0f - x2 * (0.33333f - 0.12f * x2)); }
        return -tanhFast(x);
    }
    // Radiation of a round opening: it lets the top out from about ka = 0.75.
    float mouthCoef(float area) const {
        const float a = clampf(area, 0.02f, 12.0f);
        float s = 0.35f + 0.42f * a / (1.0f + 0.13f * a); // square root: a fair guess and two Newton steps
        s = 0.5f * (s + a / s);
        s = 0.5f * (s + a / s);
        const float g = 0.75f * kSpeedOfSound * 1.7724539f / (s * sr_);
        return g / (1.0f + g);
    }

    void head(Head i, float to, float part) { step_[i] = (to - now_[i]) * part; }

    void resize(unsigned n, float exact) {
        exact_ = exact;
        pitch_ = static_cast<float>(kTractGrid) / exact; // grid cells per section
        for (unsigned i = 0; i + 1 < n; ++i) {
            const float x = (static_cast<float>(i) + 0.5f) * pitch_ + 0.5f;
            const unsigned c = std::min(kTractGrid - 1u, static_cast<unsigned>(x));
            at_[i & 1u][i >> 1] = static_cast<std::uint8_t>(c);
            share_[i & 1u][i >> 1] = std::min(pitch_, std::max(0.0f, static_cast<float>(c) + 1.0f - x));
        }
        if (n == n_) return;
        mouth_.silence(n_, n); // longer; shorter: the rest just goes
        n_ = n;
        joints_[0] = n / 2u;
        joints_[1] = (n - 1u) / 2u;
        for (unsigned row = 0; row < 2; ++row) {
            groups_[row] = (joints_[row] + 7u) / 8u;
            std::fill(k_[row] + joints_[row], k_[row] + kRow, 0.0f);
            std::fill(dk_[row] + joints_[row], dk_[row] + kRow, 0.0f);
        }
        const unsigned port = std::max(1u, static_cast<unsigned>(0.23f * static_cast<float>(n)));
        if (port != port_ && noseOn_) k_[0][port_] = 0.0f; // the next pose() fills it in
        port_ = port;

        const unsigned nose = std::min(kMaxNose, std::max(5u, static_cast<unsigned>(0.64f * static_cast<float>(n) + 0.5f)));
        nose_.silence(noseN_, nose);
        noseN_ = nose;
        // Nasal passage: wide in the middle, narrow at the nostrils.
        auto section = [&](unsigned i) {
            const float x = static_cast<float>(i) / static_cast<float>(nose - 1u);
            return kNostrils + 13.5f * x * (1.0f - x) * (1.0f - 0.35f * x);
        };
        std::fill(noseK_[0], noseK_[0] + 2 * kNoseRow, 0.0f);
        for (unsigned i = 1; i + 1 < nose; ++i) noseK_[i & 1u][i >> 1] = (section(i) - section(i + 1)) / (section(i) + section(i + 1));
        noseGroups_[0] = (nose / 2u + 7u) / 8u;
        noseGroups_[1] = ((nose - 1u) / 2u + 7u) / 8u;
    }

    void poseNose(float velum, float left, float right, float part) {
        velum = std::max(velum, 0.0f);
        if (velum > 0.004f) noseTail_ = 0;
        else if (!noseOn_) return;
        const bool wasOn = noseOn_;
        noseOn_ = true;
        if (velum <= 0.004f && ++noseTail_ > 60u) { // rung out
            noseOn_ = false;
            nose_.clear();
            noseLp_ = 0.0f;
            return;
        }
        const float port = velum + 1.0e-4f;
        const float s = 2.0f / (left + right + port);
        const float to[4] = {left * s, right * s, port * s, (port - 1.8f) / (port + 1.8f)};
        for (unsigned i = 0; i < 4; ++i) {
            if (!wasOn) now_[kPortThroat + i] = to[i];
            head(static_cast<Head>(kPortThroat + i), to[i], part);
        }
    }

    // One small step of everything that moves.
    void move() {
        for (unsigned row = 0; row < 2; ++row) {
            float* const k = k_[row];
            const float* const dk = dk_[row];
            for (unsigned i = 0; i < groups_[row] * 8u; i += 4) {
                const float a = k[i] + dk[i], b = k[i + 1] + dk[i + 1], c = k[i + 2] + dk[i + 2], d = k[i + 3] + dk[i + 3];
                k[i] = a; k[i + 1] = b; k[i + 2] = c; k[i + 3] = d;
            }
        }
        for (unsigned i = 0; i < kHeads; ++i) now_[i] += step_[i];
    }

    // Both ends of the tube. The lips are a fraction of a section, a radiation
    // low-pass and a reflection, multiplied out into two sums of three
    // products; the folds add the source to what they reflect. Side by side
    // these are eight independent products, which the FPU does in one go.
    struct Ends {
        float low[3] = {}, air[3] = {}, entry = 0.0f;
        float h1 = 0.0f, lp = 0.0f;

        // `in` arrives at the lips, `down` at the folds. Returns the wave the
        // lips send back; `up` leaves the folds, `out` collects the sound.
        float meet(float in, float down, float source, float glottis, float& up, float& out) {
            const float x0 = low[0] * in, y0 = air[0] * in, x1 = low[1] * h1, y1 = air[1] * h1;
            const float x2 = low[2] * lp, y2 = air[2] * lp, s0 = source * entry, s1 = down * glottis;
            const float x = x0 + x1, y = y0 + y1, o = out + y2;
            up = s0 + s1;
            lp = x + x2;
            out = y + o;
            h1 = in;
            return -kLipReflection * lp;
        }
    };
    void coefficients() {
        const float g = now_[kRadiation], f = now_[kFraction], area = now_[kLipArea];
        ends_.low[0] = (1.0f - f) * g;
        ends_.low[1] = f * g;
        ends_.low[2] = 1.0f - g;
        const float back = area * kLipReflection;
        ends_.air[0] = area * (1.0f - f) + back * ends_.low[0];
        ends_.air[1] = area * f + back * ends_.low[1];
        ends_.air[2] = back * ends_.low[2];
        ends_.entry = now_[kEntry];
    }

    // Odd: an odd number of sections, the last wave reaches the lips half a
    // sample earlier.
    template <bool Nose, bool Odd>
    void run(const float* source, const float* hiss, float glottis, float* out, unsigned m) {
        mouth_.room(m, groups_[0] * 8u + 1u);
        float* r = mouth_.r();
        float* l = mouth_.l();
        mouth_.drift += m;
        float* nr = nullptr;
        float* nl = nullptr;
        if (Nose) {
            nose_.room(m, noseGroups_[0] * 8u + 1u);
            nr = nose_.r();
            nl = nose_.l();
            nose_.drift += m;
            noseK_[0][0] = now_[kPortNext];
        }
        const unsigned end = n_ / 2u, jet = place_ / 2u, even = groups_[0], odd = groups_[1];
        const float* const jetEarly = (place_ & 1u) != 0u ? hiss : nullptr;
        const float* const jetLate = (place_ & 1u) != 0u ? nullptr : hiss;
        Ends ends = ends_;
        for (unsigned s = 0; s < m; ++s) {
            float up;
            waveJoints(r, l, k_[0], even, kLoss);
            if (Nose) out[s] += port(r[port_], l[port_], nr, nl);
            if (Odd) l[end] = ends.meet(r[end], l[0], source[s], glottis, up, out[s]);
            if (jetEarly) r[jet] += jetEarly[s]; // where it travels towards the lips
            waveJoints(r, l + 1, k_[1], odd, kLoss);
            if (!Odd) l[end] = ends.meet(r[end - 1u], l[0], source[s], glottis, up, out[s]);
            *--r = up;
            ++l;
            if (jetLate) r[jet] += jetLate[s];
            if (Nose) {
                waveJoints(nr, nl, noseK_[0], noseGroups_[0], kNoseLoss);
                if (noseN_ & 1u) out[s] += nostrils(nr[noseN_ / 2u], nl[noseN_ / 2u]);
            }
        }
        ends_.h1 = ends.h1;
        ends_.lp = ends.lp;
    }

    // Throat, mouth and nose meet; then the nose does its first half step.
    float port(float& throat, float& mouth, float*& nr, float*& nl) {
        const float a = throat, b = mouth, c = nl[0];
        const float pa = now_[kPortThroat] * a, pb = now_[kPortMouth] * b, pc = now_[kPortNose] * c;
        const float p = pa + pb + pc;
        throat = p - b;
        mouth = p - a;
        const float up = p - c;
        waveJoints(nr, nl + 1, noseK_[1], noseGroups_[1], kNoseLoss);
        const float y = noseN_ & 1u ? 0.0f : nostrils(nr[noseN_ / 2u - 1u], nl[noseN_ / 2u]);
        *--nr = up;
        ++nl;
        return y;
    }

    float nostrils(float in, float& back) {
        noseLp_ += (in - noseLp_) * 0.62f;
        back = -0.96f * noseLp_;
        return (in - back) * kNostrils;
    }

    static constexpr unsigned kNoseRow = 56;
    Tube mouth_, nose_;
    float k_[2][kRow] = {}, dk_[2][kRow] = {}, share_[2][kRow] = {}; // even joints, odd joints
    float noseK_[2][kNoseRow] = {};
    std::uint8_t at_[2][kRow] = {};
    float now_[kHeads] = {}, step_[kHeads] = {};
    Ends ends_;
    float noseLp_ = 0.0f;
    float sr_ = 44100.0f, exact_ = 0.0f, pitch_ = 0.5f;
    unsigned joints_[2] = {}, groups_[2] = {}, noseGroups_[2] = {};
    unsigned n_ = 0, noseN_ = 0, port_ = 1, place_ = 1, noseTail_ = 0, steps_ = 0, clock_ = 0;
    bool primed_ = false, noseOn_ = false;
};

} // namespace zero::dsp
