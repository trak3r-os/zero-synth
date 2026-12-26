// ZERO-OS — character tests for the three engines inspired by classic Japanese
// analog machines: chorus_poly (DCO poly with BBD chorus), jove (two-VCO
// flagship poly) and acid (bass-line machine). They measure what makes each
// instrument recognisable: pitch, spectra, filter sweeps, sync, cross
// modulation, chorus width, slide, accent, and that nothing aliases or clicks.
#include "core/engine_registry.h"
#include "engines/chorus_poly_engine.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>
#include <vector>

using namespace zero;

namespace {

constexpr double kRate = 44100.0;
constexpr std::size_t kFft = 32768; // 0.74 s, 1.35 Hz per bin
constexpr double kBin = kRate / kFft;
using Signal = std::vector<float>;

double toDb(double x) { return 20.0 * std::log10(x + 1e-12); }

// Plays one engine and records its output. Parameters are set in real units.
struct Player {
    std::unique_ptr<SynthEngine> engine;
    Signal l, r;

    explicit Player(const char* id) {
        EngineRegistry::instance().registerBuiltinEngines();
        engine = EngineRegistry::instance().create(id);
        engine->initialize(kRate, 64);
    }
    const ParameterDescriptor& descriptor(ParameterId id) const {
        for (const ParameterDescriptor& d : engine->parameterDescriptors())
            if (d.id == id) return d;
        throw std::runtime_error("no such parameter");
    }
    Player& set(ParameterId id, float real) {
        engine->setParameter(id, mapRealToNormalized(descriptor(id), real));
        return *this;
    }
    void on(int note, float velocity = 0.8f) { engine->noteOn(note, velocity); }
    void off(int note) { engine->noteOff(note); }
    void midi(MidiEventType type, int d1, int d2, int bend = 0) {
        engine->handleEvent(MidiEvent{type, 0, static_cast<std::uint8_t>(d1), static_cast<std::uint8_t>(d2), bend, 0, {}});
    }
    // Returns the position where this stretch starts.
    std::size_t run(double seconds) {
        const std::size_t from = l.size(), n = static_cast<std::size_t>(seconds * kRate);
        l.resize(from + n);
        r.resize(from + n);
        for (std::size_t i = 0; i < n; i += 64)
            engine->process(l.data() + from + i, r.data() + from + i, static_cast<unsigned>(std::min<std::size_t>(64, n - i)));
        return from;
    }
    // The usual measurement: let the note settle, then record one FFT window.
    std::size_t settle(double seconds = 0.4) { run(seconds); return run(0.8); }
};

// Hann-windowed amplitude spectrum: a sine of amplitude a reads a at its bin.
std::vector<double> spectrum(const Signal& x, std::size_t from, std::size_t n = kFft) {
    std::vector<std::complex<double>> a(n);
    for (std::size_t i = 0, j = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * static_cast<double>(i) / static_cast<double>(n));
        a[j] = from + i < x.size() ? w * x[from + i] : 0.0;
        for (std::size_t bit = n >> 1; (j ^= bit) < bit; bit >>= 1) {}
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> step = std::polar(1.0, -2.0 * M_PI / static_cast<double>(len));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> w = 1.0;
            for (std::size_t k = 0; k < len / 2; ++k, w *= step) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
    std::vector<double> m(n / 2);
    for (std::size_t i = 0; i < m.size(); ++i) m[i] = 4.0 * std::abs(a[i]) / static_cast<double>(n);
    return m;
}

struct Peak { double hz, level; };

// Strongest partial between two frequencies, interpolated between bins.
Peak peak(const std::vector<double>& s, double lo, double hi) {
    const double bin = kRate / (2.0 * static_cast<double>(s.size()));
    std::size_t best = std::max<std::size_t>(1, static_cast<std::size_t>(lo / bin));
    for (std::size_t i = best; i < s.size() - 1 && i * bin <= hi; ++i)
        if (s[i] > s[best]) best = i;
    const double a = std::log(s[best - 1] + 1e-15), b = std::log(s[best] + 1e-15), c = std::log(s[best + 1] + 1e-15);
    const double d = a - 2.0 * b + c;
    return {(static_cast<double>(best) + (std::fabs(d) > 1e-9 ? 0.5 * (a - c) / d : 0.0)) * bin, s[best]};
}

double level(const std::vector<double>& s, double hz) { return peak(s, hz - 6.0, hz + 6.0).level; }

double band(const std::vector<double>& s, double lo, double hi) {
    const double bin = kRate / (2.0 * static_cast<double>(s.size()));
    double e = 0.0;
    for (std::size_t i = static_cast<std::size_t>(lo / bin); i < s.size() && i * bin <= hi; ++i) e += s[i] * s[i];
    return std::sqrt(e);
}

double centroid(const std::vector<double>& s) {
    const double bin = kRate / (2.0 * static_cast<double>(s.size()));
    double e = 0.0, m = 0.0;
    for (std::size_t i = 1; i < s.size(); ++i) { e += s[i] * s[i]; m += s[i] * s[i] * i * bin; }
    return m / (e + 1e-15);
}

// Strongest partial that is not a harmonic of f0 (aliases, intermodulation).
Peak strayPartial(const std::vector<double>& s, double f0, double hi) {
    Peak worst{0.0, 0.0};
    for (std::size_t i = 20; i * kBin < hi; ++i) {
        const double hz = i * kBin, away = std::fabs(hz - f0 * std::round(hz / f0));
        if (away > 25.0 && s[i] > worst.level) worst = {hz, s[i]};
    }
    return worst;
}

double rms(const Signal& x, std::size_t from, std::size_t n) {
    double e = 0.0;
    for (std::size_t i = from; i < from + n && i < x.size(); ++i) e += static_cast<double>(x[i]) * x[i];
    return std::sqrt(e / static_cast<double>(n));
}

double correlation(const Signal& a, const Signal& b, std::size_t from) {
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (std::size_t i = from; i < a.size(); ++i) { ab += double(a[i]) * b[i]; aa += double(a[i]) * a[i]; bb += double(b[i]) * b[i]; }
    return ab / std::sqrt(aa * bb + 1e-30);
}

// Pitch from interpolated rising zero crossings; for near-sinusoidal signals.
double crossingHz(const Signal& x, std::size_t from, std::size_t n) {
    double first = -1.0, last = -1.0;
    int count = 0;
    for (std::size_t i = from + 1; i < from + n && i < x.size(); ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
            last = static_cast<double>(i) - x[i] / (x[i] - x[i - 1]);
            if (count++ == 0) first = last;
        }
    return count > 1 ? (count - 1) * kRate / (last - first) : 0.0;
}

// Pitch of any waveform from a short window: the best normalised autocorrelation lag.
double lagHz(const Signal& x, std::size_t from, std::size_t n, double lo, double hi) {
    double best = -1.0, hz = 0.0;
    for (std::size_t lag = static_cast<std::size_t>(kRate / hi); lag <= static_cast<std::size_t>(kRate / lo); ++lag) {
        double ab = 0.0, bb = 0.0;
        for (std::size_t i = from; i < from + n; ++i) { ab += double(x[i]) * x[i + lag]; bb += double(x[i + lag]) * x[i + lag]; }
        const double c = ab / std::sqrt(bb + 1e-15);
        if (c > best) { best = c; hz = kRate / static_cast<double>(lag); }
    }
    return hz;
}

double cents(double a, double b) { return 1200.0 * std::log2(a / b); }

// Loudest sample above ~8 kHz: a dark patch has nothing there but clicks.
double clickLevel(const Signal& x, std::size_t from, std::size_t to) {
    const double w = std::tan(M_PI * 8000.0 / kRate);
    double worst = 0.0;
    double z1[2] = {}, z2[2] = {};
    for (std::size_t i = from; i < to && i < x.size(); ++i) {
        double y = x[i];
        for (int k = 0; k < 2; ++k) { // two 2nd-order state-variable high-passes
            const double g = w, d = 1.0 / (1.0 + 1.414 * g + g * g);
            const double hp = (y - (1.414 + g) * z1[k] - z2[k]) * d;
            const double bp = g * hp + z1[k];
            z1[k] = g * hp + bp;
            const double lp = g * bp + z2[k];
            z2[k] = g * bp + lp;
            y = hp;
        }
        if (i > from + 200) worst = std::max(worst, std::fabs(y)); // skip the filter's own start
    }
    return worst;
}

using namespace chorus_param;

// Plain, dry, wide-open DCO patch.
Player dco() {
    Player p("chorus_poly");
    p.set(kSub, 0).set(kFiltEnv, 0).set(kCutoff, 12000).set(kMacroCutoff, 1).set(kResonance, 0).set(kChorus, 0).set(kSustain, 1);
    p.set(kSpread, 0).set(kVelVcf, 0);
    return p;
}

// Two VCOs without tolerance or movement.
Player vco() {
    Player p("jove");
    p.set(49, 0).set(48, 0).set(20, 0).set(17, 16000).set(18, 0).set(27, 0).set(32, 0).set(25, 0).set(35, 1);
    return p;
}

} // namespace

// --- chorus_poly -----------------------------------------------------------

ZERO_TEST(ChorusPoly, FirstVersionParametersKeepIdRangeAndCurve) {
    struct Old { ParameterId id; const char* name; float min, max; };
    const Old old[] = {{1, "WAVE", 0, 2},        {2, "CUTOFF", 40, 12000}, {3, "RESON", 0, 0.9f},      {4, "SUB", 0, 1},
                       {5, "PW", 0.05f, 0.95f},  {6, "ATTACK", 0.001f, 2}, {7, "DECAY", 0.01f, 3},     {8, "SUSTAIN", 0, 1},
                       {9, "FILT ENV", 0, 1},    {10, "VOLUME", 0, 1},     {21, "CUTOFF", 0, 1},       {22, "PWM", 0, 1},
                       {23, "CHORUS", 0, 1},     {24, "RELEASE", 0.005f, 3}};
    Player p("chorus_poly");
    for (const Old& o : old) {
        const ParameterDescriptor& d = p.descriptor(o.id);
        ZERO_CHECK(d.name == o.name);
        ZERO_CHECK_NEAR(d.min, o.min, 1e-6f);
        ZERO_CHECK_NEAR(d.max, o.max, 1e-3f);
        ZERO_CHECK(d.curve == ParameterCurve::Linear); // songs store normalized values
    }
    // The panel handles and the macros are the same value.
    p.engine->setParameter(kMacroChorus, 0.25f);
    ZERO_CHECK_NEAR(p.engine->getParameter(kChorus), 0.25f, 1e-6f);
    p.engine->setParameter(kRelease, 0.6f);
    ZERO_CHECK_NEAR(p.engine->getParameter(kMacroRelease), 0.6f, 1e-6f);
}

ZERO_TEST(ChorusPoly, PulseWidthModulationMovesTheEvenHarmonics) {
    auto swing = [](float mode, float depth) {
        Player p = dco();
        p.set(kWave, 1).set(kPwmMode, mode).set(kPwm, depth).set(kLfoRate, 0.5f);
        p.on(57);
        p.run(0.2);
        const std::size_t from = p.run(2.2);
        double lo = 1.0, hi = 0.0;
        for (int i = 0; i < 20; ++i) { // second harmonic: zero at 50 %, grows with asymmetry
            const auto s = spectrum(p.l, from + i * 4410, 4096);
            const double h2 = peak(s, 425, 455).level / peak(s, 205, 235).level;
            lo = std::min(lo, h2);
            hi = std::max(hi, h2);
        }
        return std::make_pair(lo, hi);
    };
    const auto square = swing(1, 0), moving = swing(1, 0.9f), narrow = swing(0, 0.9f);
    std::printf("  h2/h1: square %.3f..%.3f, LFO %.3f..%.3f, manual narrow %.3f..%.3f\n", square.first, square.second,
                moving.first, moving.second, narrow.first, narrow.second);
    ZERO_CHECK(square.second < 0.03);
    ZERO_CHECK(moving.first < 0.15 && moving.second > 0.5);
    ZERO_CHECK(narrow.first > 0.5 && narrow.second - narrow.first < 0.1);
}

ZERO_TEST(ChorusPoly, HighPassSwitchBoostsAndThinsTheBass) {
    double low[4], mid[4];
    for (int i = 0; i < 4; ++i) {
        Player p = dco();
        p.set(kWave, 0).set(kHpf, static_cast<float>(i));
        p.on(33); // 55 Hz
        const auto s = spectrum(p.l, p.settle());
        low[i] = toDb(level(s, 55.0));
        mid[i] = toDb(level(s, 2200.0));
    }
    std::printf("  55 Hz: %.1f %.1f %.1f %.1f dB, 2.2 kHz: %.1f %.1f %.1f %.1f dB\n", low[0], low[1], low[2], low[3], mid[0],
                mid[1], mid[2], mid[3]);
    ZERO_CHECK(low[0] > low[1] + 3.0 && low[0] < low[1] + 7.0);
    ZERO_CHECK(low[2] < low[1] - 9.0);
    ZERO_CHECK(low[3] < low[2] - 6.0);
    for (int i : {0, 2, 3}) ZERO_CHECK(std::fabs(mid[i] - mid[1]) < 1.5);
}

ZERO_TEST(ChorusPoly, FilterWhistlesAtFullResonance) {
    double at[2];
    for (int i = 0; i < 2; ++i) {
        Player p = dco();
        p.set(kWave, 0).set(kCutoff, 1500).set(kResonance, i ? 0.9f : 0.0f);
        p.on(33);
        const auto s = spectrum(p.l, p.settle());
        const Peak w = peak(s, 1000, 8000);
        at[i] = toDb(w.level / level(s, 55.0));
        std::printf("  reson %d: strongest upper partial %.0f Hz, %.1f dB re fundamental\n", i, w.hz, at[i]);
    }
    ZERO_CHECK(at[1] > at[0] + 20.0);
}

ZERO_TEST(ChorusPoly, GateModeHoldsWhileTheEnvelopeOnlyMovesTheFilter) {
    double held[2], tail[2];
    for (int i = 0; i < 2; ++i) {
        Player p = dco();
        p.set(kSustain, 0).set(kDecay, 0.1f).set(kVcaMode, static_cast<float>(i));
        p.on(57);
        p.run(0.8);
        held[i] = rms(p.l, p.run(0.2), 8000);
        p.off(57);
        p.run(0.3);
        tail[i] = rms(p.l, p.run(0.1), 4000);
    }
    std::printf("  held: ENV %.5f GATE %.5f, tail %.6f %.6f\n", held[0], held[1], tail[0], tail[1]);
    ZERO_CHECK(held[0] < 0.002 && held[1] > 0.05);
    ZERO_CHECK(tail[1] < 0.001);
}

ZERO_TEST(ChorusPoly, ChorusModesAreWideDistinctAndMonoSafe) {
    Signal wet[4];
    double corr[4], mono[4];
    for (int i = 0; i < 4; ++i) {
        Player p = dco();
        p.set(kWave, 0).set(kCutoff, 4000).set(kChorusMode, static_cast<float>(i)).set(kChorus, 1);
        for (int n : {48, 55, 60, 64}) p.on(n);
        p.run(0.3);
        const std::size_t from = p.run(2.0);
        corr[i] = correlation(p.l, p.r, from);
        Signal sum(p.l.size());
        for (std::size_t k = 0; k < sum.size(); ++k) sum[k] = 0.5f * (p.l[k] + p.r[k]);
        mono[i] = toDb(rms(sum, from, sum.size() - from));
        wet[i] = p.l;
    }
    std::printf("  L/R correlation off %.2f I %.2f II %.2f I+II %.2f, mono sum %.1f %.1f %.1f %.1f dB\n", corr[0], corr[1],
                corr[2], corr[3], mono[0], mono[1], mono[2], mono[3]);
    ZERO_CHECK(corr[0] > 0.9999);
    for (int i = 1; i < 4; ++i) {
        ZERO_CHECK(corr[i] < 0.75);
        ZERO_CHECK(std::fabs(mono[i] - mono[0]) < 4.0);
        ZERO_CHECK(correlation(wet[i], wet[i - 1], 20000) < 0.98);
    }
}

ZERO_TEST(ChorusPoly, LfoDelayFadesTheVibratoIn) {
    Player p = dco();
    p.set(kWave, 0).set(kCutoff, 200).set(kVibrato, 0.6f).set(kLfoRate, 5).set(kLfoDelay, 1.5f);
    p.on(69);
    const std::size_t from = p.run(3.0);
    auto spread = [&](double t) { // pitch range over one LFO cycle, in cents
        double lo = 1e9, hi = 0.0;
        for (int i = 0; i < 10; ++i) {
            const double hz = crossingHz(p.l, from + static_cast<std::size_t>((t + 0.02 * i) * kRate), 1000);
            lo = std::min(lo, hz);
            hi = std::max(hi, hz);
        }
        return cents(hi, lo);
    };
    const double early = spread(0.1), late = spread(2.5);
    std::printf("  vibrato: %.1f ct at 0.1 s, %.1f ct at 2.5 s\n", early, late);
    ZERO_CHECK(late > 60.0);
    ZERO_CHECK(early < 0.35 * late);
}

ZERO_TEST(ChorusPoly, LayerBeatsAgainstTheFirstOscillator) {
    double ratio[2];
    for (int i = 0; i < 2; ++i) {
        Player p = dco();
        p.set(kWave, 0).set(kCutoff, 300).set(kLayer, static_cast<float>(i)).set(kLayerDetune, 12);
        p.on(69); // 12 cents at 440 Hz = 3.06 beats per second
        p.run(0.2);
        const std::size_t from = p.run(1.0);
        double lo = 1.0, hi = 0.0;
        for (std::size_t k = 0; k < 40; ++k) {
            const double v = rms(p.l, from + k * 1000, 1000);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        ratio[i] = hi / lo;
    }
    std::printf("  level max/min: single %.2f, layered %.2f\n", ratio[0], ratio[1]);
    ZERO_CHECK(ratio[0] < 1.1);
    ZERO_CHECK(ratio[1] > 3.0);
}

// --- jove ------------------------------------------------------------------

ZERO_TEST(Jove, CrossModulationAddsSidebandsAndKeepsTheNoteInTune) {
    Peak carrier[2];
    double side[2];
    for (int i = 0; i < 2; ++i) {
        Player p = vco();
        p.set(1, 2).set(8, 3).set(12, 0).set(11, 0).set(10, 7).set(4, i ? 0.55f : 0.0f); // triangle, modulated by a sine a fifth up
        p.on(69);
        const auto s = spectrum(p.l, p.settle());
        carrier[i] = peak(s, 420, 460);
        side[i] = toDb(level(s, 440.0 + 659.26) / carrier[i].level); // first upper sideband
    }
    std::printf("  carrier %.2f -> %.2f Hz, sideband %.1f -> %.1f dB\n", carrier[0].hz, carrier[1].hz, side[0], side[1]);
    ZERO_CHECK(std::fabs(cents(carrier[0].hz, 440.0)) < 2.0);
    ZERO_CHECK(std::fabs(cents(carrier[1].hz, 440.0)) < 6.0);
    ZERO_CHECK(side[0] < -50.0 && side[1] > -15.0);
}

ZERO_TEST(Jove, HardSyncKeepsThePitchAndSweepsTheTimbre) {
    double bright[3];
    for (int i = 0; i < 3; ++i) {
        Player p = vco();
        const float semis[3] = {-9, -4, 4}; // never an integer ratio: that would hide the fundamental
        p.set(3, 0).set(12, 1).set(11, 0).set(9, 2).set(10, semis[i]).set(13, 1); // only the synced VCO 2 is heard
        p.on(57);
        const auto s = spectrum(p.l, p.settle());
        bright[i] = centroid(s);
        const Peak stray = strayPartial(s, 220.0, 18000);
        std::printf("  slave +%.0f: centroid %.0f Hz, h1 %.1f dB, strongest off the 220 Hz grid %.1f dB (%.0f Hz)\n", 12 + semis[i],
                    bright[i], toDb(level(s, 220.0)), toDb(stray.level), stray.hz);
        ZERO_CHECK(toDb(stray.level) < toDb(peak(s, 100, 10000).level) - 60.0);
        ZERO_CHECK(level(s, 220.0) > 0.01);
    }
    ZERO_CHECK(bright[1] > 1.1 * bright[0] && bright[2] > 1.1 * bright[1]);

    // ENV 1 on VCO 2 is the classic sync scream: the timbre moves while the key is held.
    Player p = vco();
    p.set(3, 0).set(12, 1).set(11, 0).set(13, 1).set(14, 1).set(28, 0.001f).set(29, 1.5f).set(30, 0);
    p.on(57);
    const std::size_t from = p.run(2.5);
    const double early = centroid(spectrum(p.l, from + 2000, 4096)), late = centroid(spectrum(p.l, from + 100000, 4096));
    std::printf("  sync sweep: centroid %.0f -> %.0f Hz\n", early, late);
    ZERO_CHECK(early > 1.5 * late);
}

ZERO_TEST(Jove, FilterSlopeSwitch) {
    double drop[2];
    for (int i = 0; i < 2; ++i) {
        Player p = vco();
        p.set(3, 0).set(12, 0).set(15, 1).set(17, 500).set(19, static_cast<float>(i)); // noise through the filter
        p.on(60);
        const auto s = spectrum(p.l, p.settle());
        drop[i] = toDb(band(s, 1700, 2300) / std::sqrt(600.0)) - toDb(band(s, 3400, 4600) / std::sqrt(1200.0));
    }
    std::printf("  2 -> 4 kHz: 24 DB mode %.1f dB, 12 DB mode %.1f dB\n", drop[0], drop[1]);
    ZERO_CHECK(drop[0] > 20.0 && drop[0] < 27.0);
    ZERO_CHECK(drop[1] > 9.0 && drop[1] < 15.0);
}

ZERO_TEST(Jove, AssignModesStackTheVoices) {
    const unsigned expected[4] = {8, 4, 1, 1};
    double wide[4];
    for (int m = 0; m < 4; ++m) {
        Player p = vco();
        p.set(45, static_cast<float>(m)).set(47, 0.5f).set(48, 1).set(12, 0).set(17, 700);
        for (int i = 0; i < 10; ++i) p.on(48 + 2 * i);
        p.run(0.1);
        ZERO_CHECK(p.engine->activeVoiceCount() == expected[m]);
        for (int i = 0; i < 10; ++i) p.off(48 + 2 * i);
        p.run(3.0);
        ZERO_CHECK(p.engine->activeVoiceCount() == 0);
        p.on(57);
        p.run(0.2);
        wide[m] = 1.0 - correlation(p.l, p.r, p.run(6.0)); // long: the stack beats slowly
    }
    std::printf("  one key, 1 - L/R correlation: poly %.3f dual %.3f unison %.3f solo %.3f\n", wide[0], wide[1], wide[2], wide[3]);
    ZERO_CHECK(wide[0] < 0.01 && wide[3] < 0.01);
    ZERO_CHECK(wide[1] > 0.1 && wide[2] > 0.1);
}

ZERO_TEST(Jove, GlideTravelsBetweenTheNotes) {
    Player p = vco();
    p.set(45, 3).set(46, 0.4f).set(12, 0).set(1, 2).set(17, 1200);
    p.on(57);
    p.run(0.4);
    p.on(69);
    const std::size_t from = p.run(1.2);
    const double start = crossingHz(p.l, from, 1000), middle = crossingHz(p.l, from + 4410, 1000),
                 end = crossingHz(p.l, from + 44100, 4000);
    std::printf("  glide 220 -> 440 Hz: %.0f, %.0f, %.1f\n", start, middle, end);
    ZERO_CHECK(start < 270.0);
    ZERO_CHECK(middle > 270.0 && middle < 432.0);
    ZERO_CHECK(std::fabs(cents(end, 440.0)) < 6.0);
}

ZERO_TEST(Jove, HighNotesStayFreeOfAliases) {
    for (int wave : {0, 1}) {
        Player p = vco();
        p.set(1, static_cast<float>(wave)).set(5, 0.3f).set(12, 0);
        p.on(97); // C#7, 2217.5 Hz
        const auto s = spectrum(p.l, p.settle());
        const double f0 = 440.0 * std::exp2(28.0 / 12.0);
        const Peak stray = strayPartial(s, f0, 16000);
        const double rel = toDb(stray.level / level(s, f0));
        std::printf("  wave %d: strongest alias below 16 kHz %.1f dB (%.0f Hz)\n", wave, rel, stray.hz);
        ZERO_CHECK(rel < -65.0);
    }
}

// --- acid ------------------------------------------------------------------

ZERO_TEST(Acid, OverlappingNotesSlideWithoutRetrigger) {
    double pitch[2][2], burst[2];
    for (int slide = 0; slide < 2; ++slide) {
        for (int bright = 0; bright < 2; ++bright) { // a still filter for the pitch, a moving one for the envelope
            Player p("acid");
            p.set(11, bright ? 0.5f : 0.0f).set(9, bright ? 330.0f : 1500.0f).set(10, bright ? 0.78f : 0.0f);
            p.set(16, 0.3f).set(25, 0).set(30, 0).set(28, 0.06f).set(13, 0).set(18, 1);
            p.on(45, 0.6f);
            p.run(0.5);
            if (!slide) p.off(45);
            p.run(0.1);
            p.on(57, 0.6f);
            const std::size_t from = p.run(0.5);
            if (bright) {
                burst[slide] = band(spectrum(p.l, from + 500, 4096), 1500, 8000); // the envelope's squelch
            } else { // 110 -> 220 Hz
                pitch[slide][0] = lagHz(p.l, from + 200, 400, 112, 300);
                pitch[slide][1] = lagHz(p.l, from + 6000, 4000, 112, 300);
            }
        }
    }
    std::printf("  start of the note: retriggered %.0f Hz, slid %.0f Hz; later %.1f / %.1f Hz; squelch %.4f / %.4f\n", pitch[0][0],
                pitch[1][0], pitch[0][1], pitch[1][1], burst[0], burst[1]);
    ZERO_CHECK(std::fabs(cents(pitch[0][0], 220.0)) < 120.0);
    ZERO_CHECK(pitch[1][0] > 115.0 && pitch[1][0] < 190.0);
    for (int i = 0; i < 2; ++i) ZERO_CHECK(std::fabs(cents(pitch[i][1], 220.0)) < 15.0);
    ZERO_CHECK(burst[0] > 4.0 * burst[1]);
}

ZERO_TEST(Acid, AccentsAreLouderAndClimb) {
    double loud[2] = {}, bright[2][4] = {};
    for (int accent = 0; accent < 2; ++accent)
        for (int key = 45; key < 49; ++key) { // averaged over four pitches
            Player p("acid");
            p.set(25, 1).set(16, 0.4f).set(30, 0).set(9, 250).set(11, 0.35f).set(13, 0);
            auto step = [&](float velocity) { // a sixteenth at 125 bpm
                p.on(key, velocity);
                const std::size_t from = p.run(0.06);
                p.off(key);
                p.run(0.06);
                return from;
            };
            step(0.6f); // one plain note first, so all four start from the same state
            for (double& b : bright[accent]) {
                const std::size_t from = step(accent ? 1.0f : 0.6f);
                loud[accent] = std::max(loud[accent], rms(p.l, from, 2600));
                b += 0.25 * centroid(spectrum(p.l, from + 300, 2048));
            }
        }
    std::printf("  rms %.3f -> accented %.3f; centroid plain %.0f %.0f %.0f %.0f Hz, accented %.0f %.0f %.0f %.0f Hz\n", loud[0],
                loud[1], bright[0][0], bright[0][1], bright[0][2], bright[0][3], bright[1][0], bright[1][1], bright[1][2], bright[1][3]);
    ZERO_CHECK(loud[1] > 1.3 * loud[0]);
    ZERO_CHECK(bright[1][0] > 1.3 * bright[0][0]);
    ZERO_CHECK(bright[1][3] > 1.15 * bright[1][0]);                 // the charge builds up ...
    ZERO_CHECK(std::fabs(bright[0][3] / bright[0][0] - 1.0) < 0.1); // ... only with accents
}

ZERO_TEST(Acid, EnvelopeSweepsAResonantPeak) {
    Player p("acid");
    p.set(10, 0.95f).set(9, 300).set(11, 0.6f).set(16, 0.5f).set(25, 0).set(30, 0).set(13, 0).set(18, 1).set(17, 10);
    p.on(33, 0.6f);
    const std::size_t from = p.run(1.6);
    double hz[3];
    const std::size_t at[3] = {300, 4000, 60000};
    for (int i = 0; i < 3; ++i) hz[i] = peak(spectrum(p.l, from + at[i], 2048), 180, 12000).hz;
    std::printf("  resonant peak %.0f -> %.0f -> %.0f Hz\n", hz[0], hz[1], hz[2]);
    ZERO_CHECK(hz[0] > 1.3 * hz[1] && hz[1] > 1.3 * hz[2]);
    ZERO_CHECK(hz[0] > 4.0 * hz[2]);
}

ZERO_TEST(Acid, FourDriveCharacters) {
    std::vector<double> shape[5];
    double loud[5];
    for (int i = 0; i < 5; ++i) { // 0 = clean
        Player p("acid");
        p.set(30, i ? 1.0f : 0.0f).set(29, static_cast<float>(i ? i - 1 : 0)).set(9, 1200).set(10, 0.5f).set(11, 0).set(25, 0);
        p.set(18, 1).set(31, 16000);
        p.on(45, 0.6f);
        const std::size_t from = p.settle();
        const auto s = spectrum(p.l, from);
        loud[i] = toDb(rms(p.l, from, 32768));
        for (int h = 1; h <= 24; ++h) shape[i].push_back(std::max(-80.0, toDb(level(s, 110.0 * h) / level(s, 110.0))));
    }
    std::printf("  level: clean %.1f, warm %.1f, bite %.1f, fuzz %.1f, fold %.1f dB\n", loud[0], loud[1], loud[2], loud[3], loud[4]);
    for (int i = 0; i < 5; ++i)
        for (int k = i + 1; k < 5; ++k) {
            double d = 0.0;
            for (int h = 0; h < 24; ++h) d += std::fabs(shape[i][h] - shape[k][h]) / 24.0;
            std::printf("  %d vs %d: mean harmonic difference %.1f dB\n", i, k, d);
            ZERO_CHECK(d > 2.0);
            ZERO_CHECK(std::fabs(loud[i] - loud[k]) < 9.0);
        }
}

ZERO_TEST(Acid, FullDriveDoesNotAlias) {
    const char* names[4] = {"warm", "bite", "fuzz", "fold"};
    const double limit[4] = {-60.0, -60.0, -42.0, -55.0};
    for (int type = 0; type < 4; ++type) {
        Player p("acid");
        p.set(30, 1).set(29, static_cast<float>(type)).set(9, 6000).set(10, 0.3f).set(11, 0).set(25, 0).set(18, 1).set(31, 16000);
        p.on(84, 0.6f); // 1046.5 Hz
        const auto s = spectrum(p.l, p.settle());
        const double f0 = 440.0 * std::exp2(15.0 / 12.0);
        const Peak stray = strayPartial(s, f0, 16000);
        const double rel = toDb(stray.level / level(s, f0));
        std::printf("  %s: strongest alias %.1f dB (%.0f Hz)\n", names[type], rel, stray.hz);
        ZERO_CHECK(rel < limit[type]);
    }
}

ZERO_TEST(Acid, SubAndSecondSaw) {
    auto line = [](float sub, float octave, float osc2, double hz) {
        Player p("acid");
        p.set(4, sub).set(5, octave).set(6, osc2).set(7, 3).set(8, 0).set(9, 3000).set(10, 0).set(11, 0).set(30, 0).set(25, 0).set(18, 1);
        p.on(57, 0.6f); // 220 Hz
        const auto s = spectrum(p.l, p.settle());
        return toDb(level(s, hz) / level(s, 220.0));
    };
    const double none = line(0, 0, 0, 110), sub1 = line(1, 0, 0, 110), sub2 = line(1, 1, 0, 55), fifth = line(0, 0, 1, 329.63);
    std::printf("  110 Hz: %.1f dB, SUB -1 %.1f dB; 55 Hz with SUB -2 %.1f dB; fifth %.1f dB\n", none, sub1, sub2, fifth);
    ZERO_CHECK(none < -60.0);
    ZERO_CHECK(sub1 > -6.0 && sub2 > -9.0 && fifth > -9.0);
}

// --- all three -------------------------------------------------------------

ZERO_TEST(JapanTrio, WheelPressureAndBendAreMusical) {
    for (const char* id : {"chorus_poly", "jove", "acid"}) {
        const bool acid = std::string(id) == "acid";
        auto play = [&](int what) {
            Player p(id);
            if (acid) p.set(18, 1).set(11, 0.2f).set(30, 0);
            if (what == 1) p.midi(MidiEventType::PitchBend, 0, 0, 8191);
            if (what == 2) p.midi(MidiEventType::ControlChange, 1, 127);
            if (what == 3) p.midi(MidiEventType::ChannelPressure, 127, 0);
            p.on(57, 0.6f);
            const std::size_t from = p.settle();
            return spectrum(p.l, from);
        };
        const auto plain = play(0), bent = play(1), wheel = play(2), press = play(3);
        const double up = cents(peak(bent, 200, 270).hz, peak(plain, 200, 270).hz);
        auto distance = [&](const std::vector<double>& s) { // mean change up to 10 kHz, dB
            double d = 0.0;
            for (int i = 0; i < 24; ++i) {
                const double lo = 200.0 + 400.0 * i;
                d += std::fabs(toDb(band(s, lo, lo + 400.0)) - toDb(band(plain, lo, lo + 400.0))) / 24.0;
            }
            return d;
        };
        std::printf("  %s: bend %.0f ct, wheel %.1f dB, pressure %.1f dB\n", id, up, distance(wheel), distance(press));
        ZERO_CHECK(std::fabs(up - 200.0) < 12.0);
        ZERO_CHECK(distance(wheel) > 1.0);
        ZERO_CHECK(distance(press) > 1.0);
    }
}

ZERO_TEST(JapanTrio, NothingClicks) {
    // A dark patch with soft edges has nothing above 8 kHz except clicks from
    // starting, stopping, stealing, sliding and switching.
    struct Case { const char* id; std::vector<std::pair<ParameterId, float>> patch, moves; };
    const std::vector<Case> cases = {
        {"chorus_poly",
         {{kCutoff, 300}, {kFiltEnv, 0}, {kAttack, 0.02f}, {kRelease, 0.1f}, {kVelVcf, 0}, {kSub, 0.5f}, {kVolume, 0.35f}},
         {{kChorusMode, 3}, {kChorusMode, 0}, {kHpf, 0}, {kHpf, 3}, {kLayer, 1}, {kPwm, 0.9f}, {kVolume, 0.1f}, {kVcaMode, 1}, {kMode, 2}}},
        {"jove",
         {{17, 300}, {20, 0}, {33, 0.02f}, {36, 0.1f}, {32, 0}, {25, 0}, {27, 0}, {38, 0.35f}},
         {{45, 1}, {45, 2}, {45, 3}, {45, 0}, {38, 0.1f}, {4, 0.5f}, {13, 1}, {15, 0.0f}, {5, 0.9f}}},
        {"acid",
         {{9, 200}, {10, 0.3f}, {11, 0}, {13, 0}, {15, 0.02f}, {19, 0.05f}, {30, 0}, {25, 0}, {18, 1}},
         {{4, 1}, {6, 1}, {7, 4}, {3, 1}, {3, 3}, {1, 1}, {37, 0.1f}, {30, 0.3f}}}};
    for (const Case& c : cases) {
        Player p(c.id);
        for (const auto& s : c.patch) p.set(s.first, s.second);
        p.run(0.05);
        std::size_t from = p.run(0.0);
        for (int i = 0; i < 14; ++i) { p.on(40 + 3 * i, 0.9f); p.run(0.05); } // more keys than voices
        for (int i = 0; i < 14; ++i) { p.off(40 + 3 * i); p.run(0.02); }
        p.run(0.5);
        // The limiter's own harmonics are not clicks, so the patches stay below its knee.
        const double notes = std::max(clickLevel(p.l, from, p.l.size()), clickLevel(p.r, from, p.r.size()));
        double worst = 0.0;
        for (const auto& m : c.moves) {
            p.on(45, 0.8f); // again each time: a new assign mode releases what sounds
            from = p.run(0.2);
            p.set(m.first, m.second);
            p.run(0.15);
            const double v = std::max(clickLevel(p.l, from, p.l.size()), clickLevel(p.r, from, p.r.size()));
            std::printf("  %s %s = %.1f: %.1f dB\n", c.id, p.descriptor(m.first).name.c_str(), m.second, toDb(v));
            worst = std::max(worst, v);
        }
        std::printf("  %s: loudest above 8 kHz: notes %.1f dB, switches %.1f dB\n", c.id, toDb(notes), toDb(worst));
        ZERO_CHECK(toDb(notes) < -60.0);
        ZERO_CHECK(toDb(worst) < -55.0);
    }
}
