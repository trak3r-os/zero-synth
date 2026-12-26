// ZERO-OS — character tests of the four sine/FM engines (sine, westcoast, fm,
// fm6): what a player would notice, measured on the rendered audio. Spectra
// are Hann-windowed DFT bins at chosen frequencies; aliasing is read from a
// full spectrum.
#include "core/engine_registry.h"
#include "engines/fm6_engine.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace zero;

namespace {

constexpr double kFs = 44100.0;
constexpr double kPi = 3.14159265358979323846;
using Patch = std::initializer_list<std::pair<ParameterId, float>>; // real units
using Audio = std::vector<float>;

double noteHz(double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }

void setReal(SynthEngine& e, ParameterId id, float real) {
    for (const auto& d : e.parameterDescriptors())
        if (d.id == id) { e.setParameter(id, mapRealToNormalized(d, real)); return; }
    ZERO_CHECK(false); // no such parameter
}

std::unique_ptr<SynthEngine> make(const char* id, Patch patch = {}) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create(id);
    ZERO_CHECK(e && e->initialize(kFs, 256));
    for (const auto& [param, value] : patch) setReal(*e, param, value);
    return e; // idle: the first block takes the values over without a ramp
}

// The next `seconds` of the left channel.
Audio run(SynthEngine& e, double seconds, unsigned block = 128) {
    Audio out(static_cast<std::size_t>(seconds * kFs)), l(block), r(block);
    for (std::size_t at = 0; at < out.size(); at += block) {
        const unsigned n = static_cast<unsigned>(std::min<std::size_t>(block, out.size() - at));
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e.process(l.data(), r.data(), n);
        std::copy_n(l.begin(), n, out.begin() + static_cast<std::ptrdiff_t>(at));
    }
    return out;
}

Audio play(SynthEngine& e, int note, float velocity, double seconds) {
    run(e, 0.1); // parameters settle while the engine idles
    e.noteOn(note, velocity);
    return run(e, seconds);
}

void control(SynthEngine& e, int cc, int value) {
    MidiEvent ev;
    ev.type = MidiEventType::ControlChange;
    ev.data1 = static_cast<std::uint8_t>(cc);
    ev.data2 = static_cast<std::uint8_t>(value);
    e.handleEvent(ev);
}

// Amplitude of the component at `hz` between two times.
double tone(const Audio& x, double from, double to, double hz) {
    const std::size_t a = static_cast<std::size_t>(from * kFs), n = static_cast<std::size_t>((to - from) * kFs);
    const double w = 2.0 * kPi * hz / kFs, v = 2.0 * kPi / static_cast<double>(n);
    double re = 0.0, im = 0.0, c = 1.0, s = 0.0, hc = 1.0, hs = 0.0;
    const double cw = std::cos(w), sw = std::sin(w), cv = std::cos(v), sv = std::sin(v);
    for (std::size_t i = 0; i < n && a + i < x.size(); ++i) {
        const double y = x[a + i] * (1.0 - hc);
        re += y * c;
        im += y * s;
        const double c2 = c * cw - s * sw, h2 = hc * cv - hs * sv;
        s = s * cw + c * sw; c = c2;
        hs = hs * cv + hc * sv; hc = h2;
    }
    return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(n);
}

double dB(double ratio) { return 20.0 * std::log10(ratio + 1e-12); }

double rms(const Audio& x, double from, double to) {
    double sum = 0.0;
    const std::size_t a = static_cast<std::size_t>(from * kFs), b = std::min(x.size(), static_cast<std::size_t>(to * kFs));
    for (std::size_t i = a; i < b; ++i) sum += static_cast<double>(x[i]) * x[i];
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(1, b - a)));
}

// Strongest frequency within +-`span` (a ratio) of `hz`.
double peakNear(const Audio& x, double from, double to, double hz, double span) {
    double best = 0.0, at = 0.0;
    for (int i = -60; i <= 60; ++i) {
        const double f = hz * (1.0 + span * i / 60.0), m = tone(x, from, to, f);
        if (m > best) { best = m; at = f; }
    }
    return at;
}

// Level of harmonics lo..hi relative to the whole harmonic series, dB.
double harmonics(const Audio& x, double from, double to, double f0, int lo, int hi) {
    double part = 0.0, all = 0.0;
    for (int k = 1; k * f0 < 0.45 * kFs && k <= 60; ++k) {
        const double m = tone(x, from, to, k * f0), p = m * m;
        all += p;
        if (k >= lo && k <= hi) part += p;
    }
    return 10.0 * std::log10(part / (all + 1e-20) + 1e-12);
}

// Everything that is not on a multiple of f0, relative to the signal, dB
// (Blackman window, 16384 points from `from`).
double inharmonic(const Audio& x, double from, double f0) {
    constexpr std::size_t kSize = 16384;
    std::vector<std::complex<double>> a(kSize);
    const std::size_t start = static_cast<std::size_t>(from * kFs);
    for (std::size_t i = 0, j = 0; i < kSize; ++i) { // windowed, bit-reversed
        const double t = 2.0 * kPi * static_cast<double>(i) / kSize;
        a[j] = x.at(start + i) * (0.42 - 0.5 * std::cos(t) + 0.08 * std::cos(2.0 * t));
        std::size_t bit = kSize >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
    }
    for (std::size_t len = 2; len <= kSize; len <<= 1) {
        const std::complex<double> step = std::polar(1.0, -2.0 * kPi / static_cast<double>(len));
        for (std::size_t i = 0; i < kSize; i += len) {
            std::complex<double> w = 1.0;
            for (std::size_t k = 0; k < len / 2; ++k, w *= step) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
    double off = 0.0, all = 0.0;
    for (std::size_t k = 1; k < kSize / 2; ++k) {
        const double f = static_cast<double>(k) * kFs / kSize, power = std::norm(a[k]);
        const double nearest = std::max(1.0, std::round(f / f0)) * f0;
        all += power;
        if (std::fabs(f - nearest) > 12.0) off += power;
    }
    return 10.0 * std::log10(off / (all + 1e-20) + 1e-12);
}

// Rate of the pitch wobble: largest deviation in cents over 40 ms windows.
double wobbleCents(const Audio& x, double from, double to, double hz) {
    double lo = 1e9, hi = 0.0;
    for (double t = from; t + 0.04 < to; t += 0.02) {
        // zero crossings, interpolated, over the window
        const std::size_t a = static_cast<std::size_t>(t * kFs), b = a + static_cast<std::size_t>(0.04 * kFs);
        double first = -1.0, last = -1.0;
        int cycles = -1;
        for (std::size_t i = a + 1; i < b; ++i)
            if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
                last = static_cast<double>(i) - x[i] / (x[i] - x[i - 1]);
                if (first < 0.0) first = last;
                ++cycles;
            }
        if (cycles < 1) continue;
        const double f = cycles * kFs / (last - first);
        lo = std::min(lo, f);
        hi = std::max(hi, f);
    }
    (void)hz;
    return 1200.0 * std::log2(hi / lo);
}

} // namespace

// --- sine -----------------------------------------------------------------------

ZERO_TEST(FmCore, SineIsPureUntilShaped) {
    auto e = make("sine");
    const Audio x = play(*e, 57, 0.9f, 1.0);
    ZERO_CHECK(harmonics(x, 0.4, 0.9, 220.0, 2, 60) < -70.0);
    ZERO_CHECK(inharmonic(x, 0.4, 220.0) < -60.0);
    // SHAPE bends it both ways without moving the pitch.
    for (float shape : {-0.8f, 0.8f}) {
        auto s = make("sine", {{28, shape}});
        const Audio y = play(*s, 57, 0.9f, 1.0);
        ZERO_CHECK(harmonics(y, 0.4, 0.9, 220.0, 2, 60) > -25.0);
        ZERO_CHECK_NEAR(peakNear(y, 0.4, 0.9, 220.0, 0.02), 220.0, 0.4);
    }
}

ZERO_TEST(FmCore, SineDrawbarsSoundTheirFootage) {
    // id -> frequency relative to the key
    const std::pair<ParameterId, double> bars[] = {{9, 0.5}, {10, 1.5}, {12, 2.0}, {13, 3.0}, {14, 4.0}, {15, 6.0}, {16, 8.0}};
    for (const auto& [id, ratio] : bars) {
        auto e = make("sine", {{11, 0.0f}, {id, 1.0f}});
        const Audio x = play(*e, 57, 0.9f, 0.8);
        ZERO_CHECK_NEAR(peakNear(x, 0.3, 0.8, 220.0 * ratio, 0.03), 220.0 * ratio, 0.6 * ratio + 0.4);
        ZERO_CHECK(rms(x, 0.3, 0.8) > 0.02);
        ZERO_CHECK(dB(tone(x, 0.3, 0.8, 220.0) / tone(x, 0.3, 0.8, 220.0 * ratio)) < -50.0);
    }
}

ZERO_TEST(FmCore, SineDropFallsToTheNote) {
    auto e = make("sine", {{30, 36.0f}, {32, 0.06f}});
    const Audio x = play(*e, 36, 1.0f, 1.0);
    const auto crossings = [&](double from, double to) {
        int n = 0;
        for (std::size_t i = static_cast<std::size_t>(from * kFs) + 1; i < static_cast<std::size_t>(to * kFs); ++i)
            if ((x[i - 1] < 0.0f) != (x[i] < 0.0f)) ++n;
        return n / 2.0 / (to - from);
    };
    ZERO_CHECK(crossings(0.0, 0.03) > 2.5 * noteHz(36));
    ZERO_CHECK_NEAR(crossings(0.5, 1.0), noteHz(36), 2.5);
}

// --- fm (four operators) -----------------------------------------------------------

ZERO_TEST(FmCore, FmRatioPlacesTheSideBands) {
    // Pair OP3 > OP4 alone: modulator at twice the carrier = odd harmonics only.
    const Patch pair = {{1, 4.0f}, {22, 1.5f}, {16, 1.0f}, {7, 0.0f}, {8, 1.0f}, {55, 0.0f}, {4, 2.0f}, {9, 0.0f},
                        {10, 1.0f}, {40, 0.0f}, {34, 0.0f}, {12, 3.0f}, {14, 3.0f}};
    auto e = make("fm", pair);
    const Audio x = play(*e, 45, 1.0f, 0.6);
    const double f = noteHz(45);
    ZERO_CHECK(rms(x, 0.1, 0.5) > 0.03);
    ZERO_CHECK(harmonics(x, 0.1, 0.5, f, 3, 60) > -12.0);
    for (int even = 2; even <= 8; even += 2)
        ZERO_CHECK(dB(tone(x, 0.1, 0.5, even * f) / tone(x, 0.1, 0.5, 3 * f)) < -45.0);
}

ZERO_TEST(FmCore, FmOpensWithVelocityAndClosesOverTime) {
    const auto centroid = [](const Audio& x, double from, double to, double f) {
        double sum = 0.0, all = 0.0;
        for (int k = 1; k <= 40; ++k) { const double m = tone(x, from, to, k * f); sum += k * m; all += m; }
        return sum / all;
    };
    const double f = noteHz(48);
    auto loud = make("fm"), soft = make("fm");
    const Audio a = play(*loud, 48, 1.0f, 2.0), b = play(*soft, 48, 0.25f, 2.0);
    ZERO_CHECK(centroid(a, 0.0, 0.2, f) > 1.25 * centroid(b, 0.0, 0.2, f)); // harder = brighter
    ZERO_CHECK(centroid(a, 0.0, 0.2, f) > 1.15 * centroid(a, 1.5, 2.0, f)); // and it mellows
    ZERO_CHECK(rms(a, 0.0, 0.2) > 1.5 * rms(b, 0.0, 0.2));
}

ZERO_TEST(FmCore, FmFixedOperatorIgnoresTheKey) {
    // RANGE = FIXED: the carrier stays at RATIO x 100 Hz whatever the key.
    for (int note : {40, 64}) {
        auto e = make("fm", {{1, 7.0f}, {7, 0.0f}, {8, 0.0f}, {9, 0.0f}, {10, 1.0f}, {6, 3.0f}, {57, 3.0f}, {40, 0.0f}, {16, 1.0f}});
        const Audio x = play(*e, note, 1.0f, 0.6);
        ZERO_CHECK_NEAR(peakNear(x, 0.1, 0.6, 300.0, 0.04), 300.0, 1.0);
    }
}

ZERO_TEST(FmCore, FmFullIndexDoesNotAlias) {
    // Everything open, on a chain and on two pairs: what folds back at Nyquist
    // lands off the harmonics. (The bandwidth limiter takes the depth down.)
    for (float algorithm : {0.0f, 4.0f})
        for (int note : {60, 72, 84, 96}) {
            auto e = make("fm", {{1, algorithm}, {22, 4.0f}, {16, 1.0f}, {7, 1.0f}, {8, 1.0f}, {55, 0.0f}, {4, 1.0f},
                                 {9, 1.0f}, {10, 1.0f}, {40, 0.0f}});
            const Audio x = play(*e, note, 1.0f, 0.8);
            ZERO_CHECK(rms(x, 0.2, 0.7) > 0.01);
            ZERO_CHECK(harmonics(x, 0.2, 0.7, noteHz(note), 2, 60) > -12.0); // and it is still FM
            ZERO_CHECK(inharmonic(x, 0.2, noteHz(note)) < -28.0);
        }
}

// --- westcoast ------------------------------------------------------------------------

ZERO_TEST(FmCore, WestcoastFolderBuildsHarmonics) {
    const auto patch = [](float fold, float symmetry, float folder) {
        return make("westcoast", {{6, 0.0f}, {19, 0.0f}, {21, fold}, {8, symmetry}, {9, folder}, {2, 8000.0f}, {16, 2.0f}, {17, 1.0f}, {15, 0.0f}});
    };
    const double f = noteHz(45);
    for (float folder : {0.0f, 1.0f, 2.0f}) {
        auto low = patch(1.0f, 0.0f, folder), high = patch(7.0f, 0.0f, folder), skewed = patch(4.0f, 0.6f, folder);
        const Audio a = play(*low, 45, 0.9f, 0.8), b = play(*high, 45, 0.9f, 0.8), c = play(*skewed, 45, 0.9f, 0.8);
        ZERO_CHECK(harmonics(b, 0.3, 0.8, f, 5, 60) > harmonics(a, 0.3, 0.8, f, 5, 60) + 12.0);
        ZERO_CHECK(harmonics(b, 0.3, 0.8, f, 5, 60) > -8.0); // most of the energy is up there
        // A symmetrical fold of a sine is odd; SYMMETRY brings the even ones.
        ZERO_CHECK(dB(tone(b, 0.3, 0.8, 2 * f) / tone(b, 0.3, 0.8, 3 * f)) < -25.0);
        ZERO_CHECK(harmonics(c, 0.3, 0.8, f, 2, 2) > -25.0);
    }
    auto top = patch(8.0f, 0.0f, 0.0f);
    const Audio x = play(*top, 93, 0.9f, 0.8);
    ZERO_CHECK(inharmonic(x, 0.3, noteHz(93)) < -30.0); // oversampled and band-limited
}

ZERO_TEST(FmCore, WestcoastGateClosesLikeAVactrol) {
    // One struck note gets darker as it gets quieter; a softer strike opens
    // the gate less.
    const Patch struck = {{6, 0.0f}, {19, 0.0f}, {21, 5.0f}, {2, 500.0f}, {24, 0.25f}, {23, 1.0f}, {18, 0.3f}};
    const double f = noteHz(45);
    auto hard = make("westcoast", struck), soft = make("westcoast", struck);
    const Audio x = play(*hard, 45, 1.0f, 1.5), y = play(*soft, 45, 0.3f, 1.5);
    const double times[] = {0.02, 0.12, 0.25, 0.4, 0.6};
    for (int i = 1; i < 5; ++i) {
        ZERO_CHECK(rms(x, times[i], times[i] + 0.05) < 0.75 * rms(x, times[i - 1], times[i - 1] + 0.05));
        ZERO_CHECK(harmonics(x, times[i], times[i] + 0.07, f, 4, 60) < harmonics(x, times[i - 1], times[i - 1] + 0.07, f, 4, 60));
    }
    ZERO_CHECK(harmonics(x, 0.4, 0.47, f, 4, 60) < harmonics(x, 0.02, 0.09, f, 4, 60) - 9.0);
    ZERO_CHECK(rms(y, 0.02, 0.07) < 0.6 * rms(x, 0.02, 0.07));
    ZERO_CHECK(harmonics(y, 0.02, 0.09, f, 4, 60) < harmonics(x, 0.02, 0.09, f, 4, 60) - 1.0);
}

ZERO_TEST(FmCore, WestcoastFunctionGeneratorCycles) {
    // CYCLE with rise + fall = 0.25 s: the timbre comes back four times a second.
    auto e = make("westcoast", {{6, 0.0f}, {19, 0.0f}, {21, 1.5f}, {28, 1.0f}, {27, 2.0f}, {25, 0.05f}, {26, 0.2f},
                                {16, 2.0f}, {17, 1.0f}, {2, 8000.0f}});
    const Audio x = play(*e, 57, 0.9f, 2.6);
    std::vector<double> bright; // share of the upper harmonics, every 10 ms
    for (double t = 0.5; t < 2.5; t += 0.01) {
        const double h5 = tone(x, t, t + 0.03, 5 * 220.0), h1 = tone(x, t, t + 0.03, 220.0);
        bright.push_back(h5 / (h1 + h5 + 1e-9));
    }
    // The curve repeats after one period and not after half of one.
    const auto unlike = [&](std::size_t shift) {
        double d = 0.0;
        for (std::size_t i = 0; i + shift < bright.size(); ++i) d += std::fabs(bright[i + shift] - bright[i]);
        return d / static_cast<double>(bright.size() - shift);
    };
    const auto [lo, hi] = std::minmax_element(bright.begin(), bright.end());
    ZERO_CHECK(*hi > *lo + 0.15);
    double best = 1e9;
    std::size_t period = 0;
    for (std::size_t shift = 10; shift < 40; ++shift)
        if (unlike(shift) < best) { best = unlike(shift); period = shift; }
    ZERO_CHECK(period >= 23 && period <= 27);
    ZERO_CHECK(unlike(12) > 2.0 * best);
}

ZERO_TEST(FmCore, WestcoastPlaysChords) {
    auto e = make("westcoast", {{6, 0.0f}, {19, 0.0f}, {17, 1.0f}});
    for (int n : {48, 55, 64, 71}) e->noteOn(n, 0.8f);
    const Audio x = run(*e, 0.8);
    ZERO_CHECK(e->activeVoiceCount() == 4);
    for (int n : {48, 55, 64, 71}) ZERO_CHECK(tone(x, 0.3, 0.8, noteHz(n)) > 0.02);
}

// --- fm6 --------------------------------------------------------------------------------

namespace {
using namespace fm6_param;
// Only operator `op` sounds, held, on algorithm 32 (all carriers).
std::unique_ptr<SynthEngine> soloOperator(int op, Patch extra = {}) {
    auto e = make("fm6", {{kAlg, 31.0f}, {kFeedback, 0.0f}});
    for (int k = 0; k < 6; ++k) {
        setReal(*e, opParam(k, kOpLevel), k == op ? 1.0f : 0.0f);
        setReal(*e, opParam(k, kOpSustain), 1.0f);
    }
    for (const auto& [id, value] : extra) setReal(*e, id, value);
    return e;
}
} // namespace

ZERO_TEST(FmCore, Fm6RatiosPlayAsLabelled) {
    // The old bridge turned ratios from 4 up into power-of-two steps of a
    // linear table (4 played 3, 8 played 4).
    const double f = noteHz(45);
    for (float ratio : {0.5f, 1.0f, 1.41f, 2.0f, 3.0f, 3.5f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 11.0f, 14.0f, 16.0f}) {
        auto e = soloOperator(3, {{opParam(3, kOpRatio), ratio}});
        const Audio x = play(*e, 45, 1.0f, 0.6);
        const double want = f * ratio, got = peakNear(x, 0.1, 0.6, want, 0.02);
        ZERO_CHECK_NEAR(got, want, 0.0025 * want + 0.05); // grid step 0.03 %, snapping up to 8 cents
        ZERO_CHECK(rms(x, 0.1, 0.6) > 0.05);
    }
}

ZERO_TEST(FmCore, Fm6IsAsLoudAsTheOthers) {
    // One forte note: the old default sat 30 dB lower.
    auto e = make("fm6");
    const Audio x = play(*e, 60, 0.9f, 1.0);
    ZERO_CHECK(dB(rms(x, 0.0, 0.3)) > -20.0);
    float peak = 0.0f;
    auto full = make("fm6");
    for (int n = 48; n < 58; ++n) full->noteOn(n, 1.0f);
    const Audio y = run(*full, 0.5);
    ZERO_CHECK(full->activeVoiceCount() == 10);
    for (float s : y) peak = std::max(peak, std::fabs(s));
    ZERO_CHECK(peak < 1.0f);
}

ZERO_TEST(FmCore, Fm6DecaySetsTheDecay) {
    const auto timeTo = [](float rate) { // seconds until 20 dB down
        auto e = soloOperator(0, {{opParam(0, kOpSustain), 0.0f}, {opParam(0, kOpDecay), rate}, {kKeyRate, 0.0f}});
        const Audio x = play(*e, 57, 1.0f, 4.0);
        const double top = rms(x, 0.0, 0.03);
        for (double t = 0.0; t < 3.9; t += 0.01)
            if (rms(x, t, t + 0.03) < 0.1 * top) return t;
        return 4.0;
    };
    const double slow = timeTo(45.0f), medium = timeTo(58.0f), fast = timeTo(72.0f);
    ZERO_CHECK(slow > 1.8 * medium);
    ZERO_CHECK(medium > 1.8 * fast);
    ZERO_CHECK(fast > 0.01 && slow < 3.9);
}

ZERO_TEST(FmCore, Fm6LfoReachesPitchAndLevel) {
    const float rate = 40.0f;
    auto still = soloOperator(0, {{kLfoRate, rate}});
    auto vibrato = soloOperator(0, {{kLfoRate, rate}, {kLfoDepth, 40.0f}});
    auto tremolo = soloOperator(0, {{kLfoRate, rate}, {kLfoAmd, 80.0f}});
    const Audio a = play(*still, 69, 1.0f, 1.2), b = play(*vibrato, 69, 1.0f, 1.2), c = play(*tremolo, 69, 1.0f, 1.2);
    ZERO_CHECK(wobbleCents(a, 0.2, 1.2, 440.0) < 3.0);
    ZERO_CHECK(wobbleCents(b, 0.2, 1.2, 440.0) > 15.0);
    const auto swing = [](const Audio& x) {
        double lo = 1e9, hi = 0.0;
        for (double t = 0.2; t < 1.15; t += 0.01) { const double v = rms(x, t, t + 0.02); lo = std::min(lo, v); hi = std::max(hi, v); }
        return dB(hi / lo);
    };
    ZERO_CHECK(swing(a) < 0.8);
    ZERO_CHECK(swing(c) > 3.0);
    // The wheel brings its own vibrato without any patch setting.
    auto wheel = soloOperator(0);
    control(*wheel, 1, 127);
    const Audio d = play(*wheel, 69, 1.0f, 1.2);
    ZERO_CHECK(wobbleCents(d, 0.2, 1.2, 440.0) > 25.0);
}

ZERO_TEST(FmCore, Fm6InstancesDoNotDisturbEachOther) {
    // Alone, or block by block next to another instance: the same samples.
    const Patch busy = {{kAlg, 9.0f}, {kFeedback, 7.0f}, {kDual, 0.7f}, {kLfoDepth, 20.0f}};
    auto alone = make("fm6", busy), together = make("fm6", busy), other = make("fm6", {{kAlg, 20.0f}, {kDual, 0.3f}});
    alone->noteOn(50, 0.9f);
    together->noteOn(50, 0.9f);
    other->noteOn(67, 0.9f);
    bool same = true;
    for (int i = 0; i < 100; ++i) {
        const Audio x = run(*alone, 0.003);
        run(*other, 0.002);
        const Audio y = run(*together, 0.003);
        same = same && x == y;
    }
    ZERO_CHECK(same);
}

// --- factory presets --------------------------------------------------------------------

namespace {
bool readPreset(const std::filesystem::path& file, Preset& out) {
    std::ifstream in(file);
    std::stringstream text;
    text << in.rdbuf();
    std::string error;
    return presetFromJson(text.str(), out, error);
}

Audio playPreset(const Preset& preset, double seconds) {
    auto e = make(preset.engineId.c_str());
    std::string error;
    ZERO_CHECK(loadPresetIntoEngine(presetToJson(preset), *e, error));
    return play(*e, 48, 0.9f, seconds);
}
} // namespace

ZERO_TEST(FmCore, PresetsWithoutTheNewerIdsSoundTheSame) {
    // A file saved before the engines grew lists only the original ids; the
    // rest falls back to the defaults, which therefore have to be neutral.
    const std::filesystem::path root = ZERO_PRESETS_DIR;
    for (const char* file : {"fm/soft_chord_stab.json", "fm/electric_keys.json", "fm/funk_clav.json",
                             "fm6/inharmonic_bell.json", "fm6/drawbar_six.json"}) {
        Preset full;
        ZERO_CHECK(readPreset(root / file, full));
        Preset old = full;
        for (auto it = old.parameters.begin(); it != old.parameters.end();) {
            const ParameterId id = it->first;
            const bool newer = full.engineId == "fm" ? id == 18 || id == 19 || id == 20 || (id >= 25 && id <= 61)
                                                     : (id >= kBright && id <= kSpread) || id >= kPitchEnv
                                                           || (id >= kOpBase && (id - kOpBase) % 8 == kOpVelocity);
            it = newer ? old.parameters.erase(it) : std::next(it);
        }
        ZERO_CHECK(old.parameters.size() + 10 < full.parameters.size());
        const Audio a = playPreset(full, 0.5), b = playPreset(old, 0.5);
        double difference = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) difference = std::max(difference, static_cast<double>(std::fabs(a[i] - b[i])));
        if (difference > 1e-3) std::printf("  %s differs by %.4f\n", file, difference);
        ZERO_CHECK(difference < 1e-3); // stored values are rounded to six digits
    }
}

ZERO_TEST(FmCore, PresetsSpeakAtAUsableLevel) {
    unsigned item = 0;
    for (const char* folder : {"sine", "westcoast", "fm", "fm6"}) {
        for (const auto& file : std::filesystem::directory_iterator(std::filesystem::path(ZERO_PRESETS_DIR) / folder)) {
            if (file.path().extension() != ".json" || !test::shardOwns(item++)) continue;
            Preset preset;
            ZERO_CHECK(readPreset(file.path(), preset));
            ZERO_CHECK(preset.engineId == folder); // the panel hides files of another engine
            const Audio x = playPreset(preset, 1.5);
            double loudest = 0.0;
            float peak = 0.0f;
            for (double t = 0.0; t < 1.45; t += 0.05) loudest = std::max(loudest, rms(x, t, t + 0.05));
            for (float s : x) peak = std::max(peak, std::fabs(s));
            const bool good = dB(loudest) > -24.0 && dB(loudest) < -3.0 && peak < 1.0f;
            if (!good) std::printf("  %s: loudest 50 ms %.1f dBFS, peak %.2f\n", file.path().c_str(), dB(loudest), peak);
            ZERO_CHECK(good);
        }
    }
}
