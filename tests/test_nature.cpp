// ZERO-OS — character tests for the CRITTER and ELEMENTS simulators. They
// assert measurable facts that identify the real thing: call intervals, pulse
// rates, sweep ranges, bubble physics, Poisson statistics, how thunder darkens
// with distance, tuning in cents, and that endless sounds never repeat.
#include "dsp/nature_grains.h"
#include "engines/critter_engine.h"
#include "engines/elements_engine.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include <vector>

using namespace zero;

namespace {

constexpr double kSr = 44100.0;
using Samples = std::vector<float>;
using Settings = std::vector<std::pair<const char*, double>>;

struct Audio { Samples l, r; };

// A fresh engine with parameters set by display name, in real units.
template <typename Engine>
struct Rig {
    Engine e;
    explicit Rig(const Settings& s = {}) {
        ZERO_CHECK(e.initialize(kSr, 256));
        for (const auto& kv : s) set(kv.first, kv.second);
        e.reset();
    }
    void set(const char* name, double real) {
        for (const auto& d : e.parameterDescriptors())
            if (d.name == name && !(d.id >= 21 && d.id <= 24)) {
                e.setParameter(d.id, mapRealToNormalized(d, static_cast<float>(real)));
                return;
            }
        std::printf("  no parameter '%s'\n", name);
        ZERO_CHECK(false);
    }
    void cc(int number, int value) {
        MidiEvent m;
        m.type = MidiEventType::ControlChange;
        m.data1 = static_cast<std::uint8_t>(number);
        m.data2 = static_cast<std::uint8_t>(value);
        e.handleEvent(m);
    }
    Audio render(double seconds) {
        Audio a;
        Samples l(256), r(256);
        for (int left = static_cast<int>(seconds * kSr); left > 0; left -= 256) {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e.process(l.data(), r.data(), 256);
            a.l.insert(a.l.end(), l.begin(), l.end());
            a.r.insert(a.r.end(), r.begin(), r.end());
        }
        return a;
    }
    Audio note(int n, double seconds, float velocity = 0.8f) {
        e.noteOn(n, velocity);
        return render(seconds);
    }
};
using C = Rig<CritterEngine>;
using N = Rig<ElementsEngine>;

Settings operator+(Settings a, const Settings& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

std::size_t at(double seconds) { return static_cast<std::size_t>(seconds * kSr); }
double noteHz(double n) { return 440.0 * std::pow(2.0, (n - 69.0) / 12.0); }
double cents(double hz, double ref) { return 1200.0 * std::log2(hz / ref); }
double db(double x) { return 20.0 * std::log10(std::max(x, 1e-9)); }

double rms(const Samples& x, double from = 0.0, double to = 1e4) {
    const std::size_t a = at(from), b = std::min(x.size(), at(to));
    double s = 0.0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return b > a ? std::sqrt(s / static_cast<double>(b - a)) : 0.0;
}
float peak(const Samples& x) {
    float m = 0.0f;
    for (float v : x) m = std::max(m, std::fabs(v));
    return m;
}

// Power spectrum of `n` (power of two) samples, Hann window.
std::vector<double> spectrum(const Samples& x, double from, std::size_t n) {
    std::vector<std::complex<double>> z(n);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t k = at(from) + i;
        z[i] = k < x.size() ? x[k] * (0.5 - 0.5 * std::cos(2.0 * M_PI * i / n)) : 0.0;
    }
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(z[i], z[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> w = std::polar(1.0, -2.0 * M_PI / static_cast<double>(len));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> t = 1.0;
            for (std::size_t k = 0; k < len / 2; ++k) {
                const auto u = z[i + k], v = z[i + k + len / 2] * t;
                z[i + k] = u + v;
                z[i + k + len / 2] = u - v;
                t *= w;
            }
        }
    }
    std::vector<double> p(n / 2);
    for (std::size_t i = 0; i < p.size(); ++i) p[i] = std::norm(z[i]);
    return p;
}
double band(const std::vector<double>& p, double lo, double hi) {
    const double bin = kSr / (2.0 * static_cast<double>(p.size()));
    double s = 0.0;
    for (std::size_t i = 1; i < p.size(); ++i)
        if (i * bin >= lo && i * bin < hi) s += p[i];
    return s;
}
double centroid(const std::vector<double>& p) {
    const double bin = kSr / (2.0 * static_cast<double>(p.size()));
    double a = 0.0, b = 1e-30;
    for (std::size_t i = 1; i < p.size(); ++i) { a += i * bin * p[i]; b += p[i]; }
    return a / b;
}
double peakBin(const std::vector<double>& p, double lo, double hi) { // Hz, parabolic
    const double bin = kSr / (2.0 * static_cast<double>(p.size()));
    std::size_t best = 1;
    double level = -1.0;
    for (std::size_t i = 2; i + 2 < p.size(); ++i)
        if (i * bin >= lo && i * bin <= hi && p[i] > level) { level = p[i]; best = i; }
    const double a = std::log(p[best - 1] + 1e-30), b = std::log(p[best] + 1e-30), c = std::log(p[best + 1] + 1e-30);
    return (best + 0.5 * (a - c) / (a - 2.0 * b + c)) * bin;
}

// Pitch near `guess`: the comb of harmonics with the most magnitude.
double combPitch(const Samples& x, double from, double guess, int harmonics = 10) {
    const std::size_t n = 65536;
    const auto p = spectrum(x, from, n);
    const double bin = kSr / static_cast<double>(n);
    double best = guess, level = -1.0;
    for (double c = -120.0; c <= 120.0; c += 1.0) {
        const double f = guess * std::pow(2.0, c / 1200.0);
        double s = 0.0;
        for (int k = 1; k <= harmonics; ++k) {
            const std::size_t i = static_cast<std::size_t>(f * k / bin + 0.5);
            if (i + 1 < p.size()) s += std::sqrt(p[i]) + 0.5 * std::sqrt(p[i - 1]) + 0.5 * std::sqrt(p[i + 1]);
        }
        if (s > level) { level = s; best = f; }
    }
    return best;
}

// RMS envelope with `step` seconds per point.
std::vector<double> envelope(const Samples& x, double step) {
    std::vector<double> e;
    const std::size_t n = at(step);
    for (std::size_t i = 0; i + n <= x.size(); i += n) {
        double s = 0.0;
        for (std::size_t k = 0; k < n; ++k) s += static_cast<double>(x[i + k]) * x[i + k];
        e.push_back(std::sqrt(s / static_cast<double>(n)));
    }
    return e;
}
// Normalised autocorrelation of a zero-mean copy of v.
double autocorrelation(const std::vector<double>& v, std::size_t lag) {
    double m = 0.0;
    for (double x : v) m += x;
    m /= static_cast<double>(v.size());
    double a = 0.0, b = 1e-30, c = 1e-30;
    for (std::size_t i = 0; i + lag < v.size(); ++i) {
        a += (v[i] - m) * (v[i + lag] - m);
        b += (v[i] - m) * (v[i] - m);
        c += (v[i + lag] - m) * (v[i + lag] - m);
    }
    return a / std::sqrt(b * c);
}
// Strongest period of an envelope between two lags, in points.
std::size_t bestLag(const std::vector<double>& v, std::size_t lo, std::size_t hi) {
    std::size_t best = lo;
    double level = -2.0;
    for (std::size_t k = lo; k <= hi; ++k) {
        const double a = autocorrelation(v, k);
        if (a > level) { level = a; best = k; }
    }
    return best;
}

struct Span { double from, to; };
// Stretches louder than `floor`, joined across gaps shorter than `gap`.
std::vector<Span> sounding(const Samples& x, double floor, double gap) {
    const double step = 0.002;
    const auto e = envelope(x, step);
    std::vector<Span> s;
    for (std::size_t i = 0; i < e.size(); ++i) {
        if (e[i] < floor) continue;
        const double t = static_cast<double>(i) * step;
        if (!s.empty() && t - s.back().to < gap) s.back().to = t + step;
        else s.push_back({t, t + step});
    }
    return s;
}

// Frequency of a nearly pure tone from its zero crossings.
double toneHz(const Samples& x, double from, double seconds) {
    const std::size_t a = at(from), b = std::min(x.size(), at(from + seconds));
    double first = -1.0, last = 0.0;
    int n = 0;
    for (std::size_t i = a + 1; i < b; ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
            const double t = i - x[i] / (x[i] - x[i - 1]);
            if (first < 0.0) first = t;
            else ++n;
            last = t;
        }
    return n > 0 ? n * kSr / (last - first) : 0.0;
}

double stereoCorrelation(const Audio& a) {
    double ll = 1e-20, rr = 1e-20, lr = 0.0;
    for (std::size_t i = 0; i < a.l.size(); ++i) {
        ll += a.l[i] * a.l[i]; rr += a.r[i] * a.r[i]; lr += a.l[i] * a.r[i];
    }
    return lr / std::sqrt(ll * rr);
}

template <typename Engine>
void checkPanelRules() {
    Engine e;
    ZERO_CHECK(e.info().tagline.size() <= 21 && !e.info().tagline.empty());
    ZERO_CHECK(e.info().category == EngineCategory::Simulation);
    std::vector<std::pair<std::string, int>> groups;
    unsigned macros = 0, own = 0;
    bool volume = false;
    for (const auto& d : e.parameterDescriptors()) {
        ZERO_CHECK(d.name.size() <= 10);
        for (const auto& o : d.options) ZERO_CHECK(o.size() <= 10 && !o.empty());
        volume = volume || d.name == "VOLUME";
        if (d.id >= 21 && d.id <= 24) { ++macros; continue; }
        ++own;
        ZERO_CHECK(d.id >= 1 && d.id <= 99);
        if (groups.empty() || groups.back().first != d.group) groups.push_back({d.group, 0});
        ZERO_CHECK(++groups.back().second <= 8);
    }
    ZERO_CHECK(macros == 4 && volume && own <= 60);
    for (std::size_t i = 0; i < groups.size(); ++i)
        for (std::size_t j = i + 1; j < groups.size(); ++j) ZERO_CHECK(groups[i].first != groups[j].first);
}

const Settings kSolo = {{"VARIATION", 0}, {"CHATTER", 0}}; // one plain call
Settings species(unsigned id) { return {{"SPECIES", static_cast<double>(id)}}; }
Settings element(unsigned id) { return {{"ELEMENT", static_cast<double>(id)}}; }

} // namespace

// --- CRITTER -----------------------------------------------------------------

ZERO_TEST(Critter, PanelRulesAndMacroAliases) {
    checkPanelRules<CritterEngine>();
    C rig;
    rig.e.setParameter(23, 0.9f);
    ZERO_CHECK_NEAR(rig.e.getParameter(CritterEngine::kMouth), 0.9f, 1e-6f);
    ZERO_CHECK(critter::kSpeciesCount == 32);
}

ZERO_TEST(Critter, MelodyModeSingsInTune) {
    double worst = 0.0;
    for (unsigned s : {critter::Songbird, critter::Owl, critter::Crow, critter::Rooster, critter::Cat, critter::Dog, critter::Wolf,
                       critter::Cow, critter::Sheep, critter::Donkey, critter::Lion, critter::Frog, critter::Whale, critter::Dinosaur})
        for (int n : {43, 60, 77}) {
            C rig(species(s) + Settings{{"MODE", 1}, {"CHATTER", 0}});
            const double off = cents(combPitch(rig.note(n, 2.2).l, 0.6, noteHz(n)), noteHz(n));
            if (std::fabs(off) > 8.0) std::printf("  %s note %d: %.1f cents\n", critter::kBestiary[s].name, n, off);
            worst = std::max(worst, std::fabs(off));
        }
    std::printf("  worst pitch error of 14 species x 3 notes: %.1f cents\n", worst);
    ZERO_CHECK(worst <= 8.0);
}

ZERO_TEST(Critter, OwnOctaveKeepsTheNoteNameInTheAnimalsRange) {
    C bird(species(critter::Songbird) + Settings{{"MODE", 2}, {"CHATTER", 0}});
    const double hz = toneHz(bird.note(62, 1.5).l, 0.6, 0.5); // D4 played
    const double octaves = std::log2(hz / noteHz(62));
    std::printf("  D4 sung by a songbird: %.1f Hz = D4 + %.3f octaves\n", hz, octaves);
    ZERO_CHECK(hz > 1800.0 && hz < 9000.0);
    ZERO_CHECK(std::fabs(octaves - std::round(octaves)) * 1200.0 < 8.0);
}

ZERO_TEST(Critter, PluckRunsOutOfBreathAndOctaveMovesTheSong) {
    // Level half a second in, against the level of the first 100 ms.
    const auto drop = [](float pluck) {
        C rig(species(critter::Frog) + Settings{{"MODE", 1}, {"CHATTER", 0}, {"ONSET", 5}, {"PLUCK", pluck}});
        const Audio a = rig.note(60, 1.0);
        return db(rms(a.l, 0.5, 0.6) / rms(a.l, 0.02, 0.12));
    };
    const double held = drop(0), soft = drop(50), hard = drop(75);
    std::printf("  after 0.5 s with PLUCK 0 / 50 / 75: %.1f / %.1f / %.1f dB\n", held, soft, hard);
    ZERO_CHECK(std::fabs(held) < 3.0);
    ZERO_CHECK(soft < held - 12.0 && soft > held - 45.0);
    ZERO_CHECK(hard < soft - 15.0);
    // A plucked key that is still down gives its voice back.
    C rig(species(critter::Frog) + Settings{{"MODE", 1}, {"CHATTER", 80}, {"PLUCK", 80}});
    rig.e.noteOn(60, 0.8f);
    rig.render(1.5);
    ZERO_CHECK(rig.e.activeVoiceCount() == 0);
    for (int o : {-1, 1}) {
        C sung(species(critter::Wolf) + Settings{{"MODE", 1}, {"CHATTER", 0}, {"OCTAVE", static_cast<float>(3 + o)}});
        const double want = noteHz(60 + 12 * o);
        ZERO_CHECK(std::fabs(cents(combPitch(sung.note(60, 2.0).l, 0.6, want), want)) < 8.0);
    }
}

ZERO_TEST(Critter, CricketCarrierAndPulseRate) {
    C rig(species(critter::Cricket) + Settings{{"VARIATION", 0}, {"CHATTER", 50}, {"MOOD", 40}});
    const Audio a = rig.note(60, 4.0);
    const double carrier = peakBin(spectrum(a.l, 0.0, 131072), 2000, 9000);
    const auto chirps = sounding(a.l, 0.01, 0.06);
    const auto pulses = sounding(a.l, 0.01, 0.0035);
    // Field crickets: about 4-5 kHz, chirps of 3-5 pulses, some 30 pulses/s, 2-4 chirps/s.
    std::vector<double> gaps;
    for (std::size_t i = 1; i < pulses.size(); ++i)
        if (pulses[i].from - pulses[i - 1].from < 0.06) gaps.push_back(pulses[i].from - pulses[i - 1].from);
    std::sort(gaps.begin(), gaps.end());
    const double rate = gaps.empty() ? 0.0 : 1.0 / gaps[gaps.size() / 2];
    const double perChirp = static_cast<double>(pulses.size()) / static_cast<double>(std::max<std::size_t>(1, chirps.size()));
    std::printf("  carrier %.0f Hz, %.1f pulses/s, %.1f pulses per chirp, %.1f chirps/s\n", carrier, rate, perChirp, chirps.size() / 4.0);
    ZERO_CHECK(carrier > 4400 && carrier < 5000);
    ZERO_CHECK(rate > 27 && rate < 36);
    ZERO_CHECK(perChirp >= 3.0 && perChirp <= 5.0);
    ZERO_CHECK(chirps.size() >= 7 && chirps.size() <= 14);
}

ZERO_TEST(Critter, SongbirdSyllablesAreFastTonalSweeps) {
    C rig(species(critter::Songbird) + Settings{{"MOOD", 55}, {"CHATTER", 80}});
    const Audio a = rig.note(60, 20.0);
    const auto notes = sounding(a.l, 0.02, 0.008);
    double lo = 1e9, hi = 0.0, fastest = 0.0;
    int swept = 0;
    for (const Span& s : notes) {
        const double len = s.to - s.from;
        if (len < 0.03 || len > 0.4) continue;
        double a0 = 1e9, b0 = 0.0;
        for (double t = s.from + 0.004; t + 0.006 < s.to; t += 0.004) {
            const double f = toneHz(a.l, t, 0.006);
            if (f < 300) continue;
            a0 = std::min(a0, f); b0 = std::max(b0, f);
        }
        if (b0 <= 0.0) continue;
        lo = std::min(lo, a0); hi = std::max(hi, b0);
        const double range = 12.0 * std::log2(b0 / a0);
        if (range > 5.0) ++swept;
        fastest = std::max(fastest, range / len);
    }
    std::printf("  %zu syllables in 20 s, %d sweep more than a fourth, range %.0f-%.0f Hz, fastest %.0f semitones/s\n", notes.size(),
                swept, lo, hi, fastest);
    ZERO_CHECK(notes.size() >= 40);
    ZERO_CHECK(swept >= 12);
    ZERO_CHECK(lo > 1500 && hi > 5500 && hi < 12000);
    ZERO_CHECK(fastest > 100);
    // Tonal: nearly everything within the song band, no breath noise below it.
    const auto p = spectrum(a.l, 0.0, 262144);
    ZERO_CHECK(band(p, 1500, 12000) > 0.99 * band(p, 20, 20000));
}

ZERO_TEST(Critter, CuckooFallsAMajorThird) {
    C rig(species(critter::Cuckoo) + kSolo + Settings{{"KEY OFF", 1}});
    rig.e.noteOn(60, 0.8f);
    Audio a = rig.render(0.05);
    rig.e.noteOff(60); // a short trigger still plays the whole call
    const Audio b = rig.render(1.0);
    a.l.insert(a.l.end(), b.l.begin(), b.l.end());
    const auto s = sounding(a.l, 0.02, 0.02);
    ZERO_CHECK(s.size() == 2);
    if (s.size() != 2) return;
    const double f1 = toneHz(a.l, s[0].from + 0.04, 0.06), f2 = toneHz(a.l, s[1].from + 0.06, 0.08);
    std::printf("  %.0f Hz -> %.0f Hz: %.2f semitones\n", f1, f2, 12.0 * std::log2(f1 / f2));
    ZERO_CHECK(f1 > 600 && f1 < 720);
    ZERO_CHECK_NEAR(12.0 * std::log2(f1 / f2), 4.0, 0.5);
}

ZERO_TEST(Critter, CatPurrsAtTwentyFivePulsesAndMeowsWithAMovingMouth) {
    C calm(species(critter::Cat) + Settings{{"MOOD", 0}, {"VEL SENS", 0}});
    calm.render(0.1);
    const Audio p = calm.note(60, 3.0);
    const auto e = envelope(p.l, 0.002);
    const double rate = 1.0 / (0.002 * bestLag(e, 12, 40)); // 12.5..41 Hz
    std::printf("  purr: %.1f pulses/s\n", rate);
    ZERO_CHECK(rate > 21 && rate < 32); // domestic cats: about 25
    C meow(species(critter::Cat) + kSolo);
    const Audio m = meow.note(60, 0.75);
    const double f0 = combPitch(m.l, -0.0, noteHz(76), 6);
    const auto start = spectrum(m.l, 0.03, 4096), middle = spectrum(m.l, 0.28, 4096), end = spectrum(m.l, 0.62, 4096);
    std::printf("  meow: f0 about %.0f Hz, centroid closed %.0f, open %.0f, closing %.0f Hz\n", f0, centroid(start), centroid(middle),
                centroid(end));
    ZERO_CHECK(centroid(middle) > 1.3 * centroid(start) && centroid(middle) > 1.08 * centroid(end));
}

ZERO_TEST(Critter, BleatAndWhinnyTremble) {
    C sheep(species(critter::Sheep) + kSolo);
    const auto e = envelope(sheep.note(60, 1.0).l, 0.004);
    const double bleat = 1.0 / (0.004 * bestLag(e, 18, 50)); // 5..14 Hz
    std::printf("  bleat: %.1f Hz\n", bleat);
    ZERO_CHECK(bleat > 7 && bleat < 11.5); // sheep: 8-10 Hz
    C horse(species(critter::Horse) + kSolo + Settings{{"KEY OFF", 1}});
    const Audio h = horse.note(60, 1.4);
    std::vector<double> f; // second harmonic of about 1200 Hz, tracked every 8 ms
    for (double t = 0.35; t < 1.2; t += 0.008) f.push_back(std::log2(peakBin(spectrum(h.l, t, 1024), 700, 1700)));
    std::vector<double> d; // detrended
    for (std::size_t i = 8; i + 8 < f.size(); ++i) {
        double m = 0.0;
        for (std::size_t k = i - 8; k <= i + 8; ++k) m += f[k];
        d.push_back(f[i] - m / 17.0);
    }
    const double whinny = 1.0 / (0.008 * bestLag(d, 7, 20));
    std::printf("  whinny: pitch shakes %.1f times a second\n", whinny);
    ZERO_CHECK(whinny > 8 && whinny < 15);
}

ZERO_TEST(Critter, RoughnessTakesTheRouteFromPeriodToChaos) {
    const auto measure = [](double knob) {
        C rig(species(critter::Cow) + Settings{{"MODE", 1}, {"CHATTER", 0}, {"VARIATION", 0}, {"BREATH", -100}, {"ROUGHNESS", knob}, {"TWIN", -100}});
        const auto p = spectrum(rig.note(57, 2.5).l, 0.8, 65536); // A3 = 220 Hz
        double on = 0.0, half = 0.0, all = band(p, 50, 3000);
        for (int k = 1; k <= 8; ++k) {
            on += band(p, 220.0 * k - 12, 220.0 * k + 12);
            half += band(p, 220.0 * (k - 0.5) - 12, 220.0 * (k - 0.5) + 12);
        }
        return std::vector<double>{10 * std::log10(half / on), 10 * std::log10((all - on - half) / all)};
    };
    const auto clean = measure(-100), split = measure(30), chaos = measure(100);
    std::printf("  half-pitch partials: clean %.1f, 30%% %.1f, 100%% %.1f dB; energy off both combs: %.1f %.1f %.1f dB\n", clean[0], split[0],
                chaos[0], clean[1], split[1], chaos[1]);
    ZERO_CHECK(clean[0] < -30);                     // regular
    ZERO_CHECK(split[0] > -16 && split[1] < -10);   // period doubling: an octave below appears, still a pitch
    ZERO_CHECK(chaos[1] > -6 && chaos[1] > split[1] + 6); // broadband
}

ZERO_TEST(Critter, BigAnimalsAreLowSlowAndDark) {
    const auto call = [](double size) {
        C rig(species(critter::Dog) + kSolo + Settings{{"SIZE", size}, {"KEY OFF", 1}});
        rig.e.noteOn(60, 0.8f);
        Audio a = rig.render(0.03);
        rig.e.noteOff(60);
        const Audio b = rig.render(1.5);
        a.l.insert(a.l.end(), b.l.begin(), b.l.end());
        const auto s = sounding(a.l, 0.01, 0.02);
        return std::vector<double>{centroid(spectrum(a.l, 0.0, 65536)), s.empty() ? 0.0 : s[0].to - s[0].from};
    };
    const auto small = call(-80), big = call(80);
    std::printf("  small dog: centroid %.0f Hz, bark %.0f ms; big dog: %.0f Hz, %.0f ms\n", small[0], small[1] * 1e3, big[0], big[1] * 1e3);
    ZERO_CHECK(small[0] > 2.0 * big[0]);
    ZERO_CHECK(big[1] > 1.5 * small[1] && small[1] > 0.05);
}

ZERO_TEST(Critter, WolfHowlIsHeldByTheKeyAndFallsAfterIt) {
    const auto length = [](double held) {
        C rig(species(critter::Wolf) + Settings{{"MODE", 1}, {"CHATTER", 0}, {"RELEASE", 900}, {"ONSET", 400}});
        rig.e.noteOn(57, 0.8f);
        Audio a = rig.render(held);
        rig.e.noteOff(57);
        const Audio b = rig.render(2.0);
        ZERO_CHECK(rig.e.activeVoiceCount() == 0);
        const double top = combPitch(a.l, held - 1.5, 220.0, 4);
        const double tail = peakBin(spectrum(b.l, 0.45, 8192), 100, 260);
        std::printf("  held %.0f s: %.0f Hz, half a second after the release %.0f Hz\n", held, top, tail);
        ZERO_CHECK(tail < 0.93 * top);
        return 0;
    };
    length(3.0);
    length(8.0);
    // The onset scoops up to the note.
    C rig(species(critter::Wolf) + Settings{{"MODE", 1}, {"CHATTER", 0}, {"ONSET", 800}});
    const Audio a = rig.note(57, 2.0);
    ZERO_CHECK(peakBin(spectrum(a.l, 0.04, 4096), 80, 300) < 0.85 * 220.0);
}

ZERO_TEST(Critter, ChatterRepeatsTheCallButNeverTheSame) {
    C rig(species(critter::Crow) + Settings{{"CHATTER", 70}});
    const Audio a = rig.note(60, 14.0);
    const auto calls = sounding(a.l, 0.01, 0.05);
    ZERO_CHECK(calls.size() >= 10);
    std::vector<double> lengths;
    for (const Span& s : calls) lengths.push_back(s.to - s.from);
    std::sort(lengths.begin(), lengths.end());
    lengths.erase(std::unique(lengths.begin(), lengths.end(), [](double x, double y) { return y - x < 1e-4; }), lengths.end());
    std::printf("  %zu caws in 14 s with %zu different lengths\n", calls.size(), lengths.size());
    ZERO_CHECK(lengths.size() >= calls.size() / 3);
    // Sample-level repetition would show as a high correlation at some lag.
    std::vector<double> x(a.l.begin(), a.l.end());
    double worst = 0.0;
    for (std::size_t lag = at(0.3); lag < at(6.0); lag += 7) {
        double num = 0.0, den = 1e-20;
        for (std::size_t i = at(6.5); i < at(7.5); i += 3) { num += x[i] * x[i - lag]; den += 0.5 * (x[i] * x[i] + x[i - lag] * x[i - lag]); }
        worst = std::max(worst, std::fabs(num / den));
    }
    std::printf("  highest waveform match with any earlier second: %.2f\n", worst);
    ZERO_CHECK(worst < 0.75);
    // Chatter 0: one phrase, then silence although the key is still down.
    C once(species(critter::Crow) + Settings{{"CHATTER", 0}});
    once.note(60, 5.0);
    ZERO_CHECK(once.e.activeVoiceCount() == 0);
}

ZERO_TEST(Critter, EveryNoteDiffersButResetRepeats) {
    C rig(species(critter::Cat));
    const Audio a = rig.note(60, 1.0);
    rig.e.noteOff(60);
    rig.render(3.0);
    const Audio b = rig.note(60, 1.0);
    rig.e.reset();
    const Audio c = rig.note(60, 1.0);
    double ab = 0.0, ac = 0.0;
    for (std::size_t i = 0; i < a.l.size(); ++i) { ab += std::fabs(a.l[i] - b.l[i]); ac += std::fabs(a.l[i] - c.l[i]); }
    ZERO_CHECK(ab > 1.0);
    ZERO_CHECK(ac == 0.0);
}

ZERO_TEST(Critter, FlockSpreadsAndDetunesWithoutGettingLouder) {
    const auto run = [](double flock) {
        C rig(species(critter::Gull) + Settings{{"FLOCK", flock}, {"CHATTER", 100}, {"SPREAD", 100}});
        return rig.note(60, 8.0);
    };
    const Audio one = run(0), six = run(5);
    std::printf("  L/R correlation: one gull %.2f, six %.2f; level %.1f and %.1f dB\n", stereoCorrelation(one), stereoCorrelation(six),
                db(rms(one.l)), db(rms(six.l)));
    ZERO_CHECK(stereoCorrelation(one) > 0.99);
    ZERO_CHECK(stereoCorrelation(six) < 0.7);
    ZERO_CHECK(std::fabs(db(rms(six.l)) - db(rms(one.l))) < 6.0);
}

ZERO_TEST(Critter, ArousalByVelocityAndModWheel) {
    const auto run = [](float velocity, int wheel) {
        C rig(species(critter::Monkey) + Settings{{"MOOD", 20}, {"CHATTER", 80}});
        rig.cc(1, wheel);
        rig.render(0.2);
        const Audio a = rig.note(60, 6.0, velocity);
        return std::vector<double>{db(rms(a.l)), centroid(spectrum(a.l, 0.0, 262144))};
    };
    const auto soft = run(0.3f, 0), hard = run(1.0f, 0), wild = run(0.8f, 127);
    std::printf("  soft %.1f dB / %.0f Hz, hard %.1f dB / %.0f Hz, wheel up %.0f Hz\n", soft[0], soft[1], hard[0], hard[1], wild[1]);
    ZERO_CHECK(hard[0] > soft[0] + 6.0);
    ZERO_CHECK(wild[1] > 1.4 * soft[1]); // hoots turn into screams
}

ZERO_TEST(Critter, DolphinClicksAccelerate) {
    // The echolocation train on its own: 14 clicks/s closing in to 190.
    dsp::CreatureVoice voice;
    voice.seed(1);
    voice.begin(0.1f);
    dsp::CreatureVoice::Frame f;
    f.organ = dsp::Organ::Syrinx;
    f.hz = 9000; f.pulseHz = 50; f.pulseDepth = 1; f.pulseDuty = 0.1f; f.level = 0.2f; f.direct = 1;
    Samples x;
    for (int t = 0; t < 2756; ++t) {
        float l[16] = {}, r[16] = {};
        voice.set(f, 1.0f / 44100.0f);
        voice.render(l, r, 16);
        x.insert(x.end(), l, l + 16);
    }
    const auto clicks = sounding(x, 0.05, 0.004);
    std::printf("  50 Hz gate, 10 %% duty: %zu clicks in 1 s\n", clicks.size());
    ZERO_CHECK(clicks.size() >= 48 && clicks.size() <= 51);
    C rig(species(critter::Dolphin) + Settings{{"MOOD", 70}, {"CHATTER", 90}});
    const auto p = spectrum(rig.note(60, 6.0).l, 0.0, 262144);
    ZERO_CHECK(band(p, 2000, 16000) > 0.97 * band(p, 20, 20000));
}

ZERO_TEST(Critter, LoudnessIsEvenAcrossTheBestiary) {
    double lo = 0.0, hi = -99.0;
    for (unsigned s = 0; s < critter::kSpeciesCount; ++s) {
        C rig(species(s) + Settings{{"MODE", 1}, {"CHATTER", 0}});
        const Audio a = rig.note(60, 1.6, 0.9f);
        const double level = db(rms(a.l, 0.5));
        lo = std::min(lo, level); hi = std::max(hi, level);
        if (level < -20.0 || level > -12.0 || peak(a.l) >= 1.0f) std::printf("  %s: %.1f dB, peak %.2f\n", critter::kBestiary[s].name, level, peak(a.l));
        ZERO_CHECK(peak(a.l) < 1.0f);
    }
    std::printf("  32 species held at C4: %.1f .. %.1f dB RMS\n", lo, hi);
    ZERO_CHECK(lo > -21.0 && hi < -12.0 && hi - lo < 5.0);
}

ZERO_TEST(Critter, DistanceTakesTheHighsFirst) {
    const auto run = [](double d) {
        C rig(species(critter::Crow) + kSolo + Settings{{"DISTANCE", d}});
        return spectrum(rig.note(60, 1.5).l, 0.0, 65536);
    };
    const auto near = run(0), far = run(80);
    const double high = 10 * std::log10(band(far, 2000, 8000) / band(near, 2000, 8000));
    const double low = 10 * std::log10(band(far, 200, 700) / band(near, 200, 700));
    std::printf("  at 80 %%: 2-8 kHz %.1f dB, 200-700 Hz %.1f dB\n", high, low);
    ZERO_CHECK(high < low - 12.0);
}

ZERO_TEST(Critter, StealingAVoiceDoesNotClick) {
    // A legato phrase that restarts the only voice: the biggest sample step
    // must stay what the voice does by itself.
    const auto step = [](const Samples& x) {
        float m = 0.0f;
        for (std::size_t i = 1; i < x.size(); ++i) m = std::max(m, std::fabs(x[i] - x[i - 1]));
        return m;
    };
    const Settings s = species(critter::Owl) + Settings{{"MODE", 1}, {"VOICES", 1}, {"CHATTER", 0}};
    C held(s), restarted(s);
    const float plain = step(held.note(64, 1.5).l);
    Samples x;
    for (int n : {64, 57, 60, 64}) {
        const Audio a = restarted.note(n, 0.35);
        x.insert(x.end(), a.l.begin(), a.l.end());
    }
    std::printf("  biggest step: held %.4f, restarted %.4f\n", plain, step(x));
    ZERO_CHECK(step(x) < 2.0f * plain);
}

// --- ELEMENTS ----------------------------------------------------------------

ZERO_TEST(Elements, PanelRulesAndMacroAliases) {
    checkPanelRules<ElementsEngine>();
    N rig;
    rig.e.setParameter(24, 0.8f);
    ZERO_CHECK_NEAR(rig.e.getParameter(ElementsEngine::kTune), 0.8f, 1e-6f);
    ZERO_CHECK(elements::kElementCount == 24);
}

ZERO_TEST(Elements, WaitingTimesArePoisson) {
    dsp::NoiseGen rng;
    rng.seed(3);
    double worstLog = 0.0;
    for (float x = 1e-6f; x < 1.0f; x *= 1.07f) worstLog = std::max(worstLog, std::fabs(static_cast<double>(dsp::lnFast(x)) - std::log(x)));
    ZERO_CHECK(worstLog < 3e-4);
    dsp::PoissonClock clock;
    clock.reset(rng);
    const double dt = 16.0 / kSr, rate = 40.0;
    double last = 0.0, sum = 0.0, sq = 0.0;
    int n = 0, beyond = 0;
    for (int i = 0; i < 500 * 2756; ++i) // 500 s of control ticks
        for (unsigned k = clock.count(static_cast<float>(rate * dt), rng); k > 0; --k) {
            const double t = i * dt, gap = t - last;
            last = t; ++n; sum += gap; sq += gap * gap;
            if (gap > 2.0 / rate) ++beyond;
        }
    const double mean = sum / n, cv = std::sqrt(sq / n - mean * mean) / mean;
    std::printf("  40 drops/s asked: %.1f/s, coefficient of variation %.3f, %.1f %% wait twice the mean (theory 13.5)\n", 1.0 / mean, cv,
                100.0 * beyond / n);
    ZERO_CHECK_NEAR(1.0 / mean, rate, 1.5);
    ZERO_CHECK_NEAR(cv, 1.0, 0.04);
    ZERO_CHECK_NEAR(100.0 * beyond / n, 13.5, 1.2);
}

ZERO_TEST(Elements, DropletsOfTheRenderedRainArriveAtRandom) {
    // Single strikes on the window pane, picked out of the finished audio.
    N rig(element(elements::Window) + Settings{{"BED", 0}, {"DENSITY", 22}, {"MOTION", 0}, {"RING", 0.4}, {"IMPACT", 0}});
    const auto drops = sounding(rig.note(60, 60.0).l, 0.004, 0.003);
    std::vector<double> gap;
    for (std::size_t i = 1; i < drops.size(); ++i) gap.push_back(drops[i].from - drops[i - 1].from);
    double mean = 0.0, sq = 0.0;
    for (double g : gap) { mean += g / gap.size(); sq += g * g / gap.size(); }
    const double cv = std::sqrt(sq - mean * mean) / mean;
    std::printf("  %zu audible drops in 60 s, coefficient of variation %.2f\n", drops.size(), cv);
    ZERO_CHECK(drops.size() > 150);
    ZERO_CHECK(cv > 0.8 && cv < 1.2);
}

ZERO_TEST(Elements, BubblesRiseAndRingAsTheirSizeSays) {
    ZERO_CHECK_NEAR(dsp::bubbleDamping(1000.0f), 87.2f, 1.0f); // 3 mm radius
    const auto drop = [](int key) {
        dsp::GrainPool pool;
        dsp::NoiseGen rng;
        pool.setSampleRate(44100.0f);
        dsp::GrainSpec g;
        g.kind = dsp::GrainKind::Bubble;
        g.hz = static_cast<float>(noteHz(key));
        g.seconds = 6.9f / dsp::bubbleDamping(g.hz);
        g.slide = 0.13f;
        g.level = 0.5f;
        g.panL = g.panR = 1.0f;
        pool.start(g, rng);
        Samples x(at(0.6), 0.0f), y(x.size(), 0.0f);
        for (std::size_t i = 0; i + 16 <= x.size(); i += 16) pool.render(&x[i], &y[i], 16);
        ZERO_CHECK(!pool.active());
        return x;
    };
    for (int key : {60, 72, 84}) {
        const Samples x = drop(key);
        const double f0 = noteHz(key), d = dsp::bubbleDamping(static_cast<float>(f0)), t = 1.0 / d; // one time constant
        const double w = 4.0 / f0;
        const double early = toneHz(x, 0.0, w), late = toneHz(x, 2.0 * t, w);
        double a0 = 0.0, a1 = 0.0;
        for (std::size_t i = 0; i < at(w); ++i) { a0 = std::max<double>(a0, std::fabs(x[i])); a1 = std::max<double>(a1, std::fabs(x[at(2.0 * t) + i])); }
        const double measured = std::log(a0 / a1) / (2.0 * t);
        std::printf("  %.0f Hz bubble: starts %.0f, after 2 time constants %.0f Hz (%+.1f st), damping %.1f/s, theory %.1f/s\n", f0, early, late,
                    12.0 * std::log2(late / early), measured, d);
        ZERO_CHECK(late > 1.10 * early && late < 1.45 * early);
        ZERO_CHECK_NEAR(measured / d, 1.0, 0.12);
    }
    ZERO_CHECK(dsp::bubbleDamping(500.0f) < 0.5f * dsp::bubbleDamping(1000.0f)); // big ones ring longer
}

ZERO_TEST(Elements, TunedElementsAreInTune) {
    double worst = 0.0;
    const auto check = [&](const char* what, double hz, int key) {
        const double off = cents(hz, noteHz(key));
        worst = std::max(worst, std::fabs(off));
        std::printf("  %s, key %d: %+.1f cents\n", what, key, off);
    };
    for (int key : {55, 72}) {
        N coil(element(elements::TeslaCoil) + Settings{{"TUNE", 100}});
        check("tesla coil", combPitch(coil.note(key, 2.5).l, 0.8, noteHz(key)), key);
        N door(element(elements::Door) + Settings{{"TUNE", 100}, {"MOTION", 40}});
        check("door hinge", combPitch(door.note(key, 2.5).l, 0.8, noteHz(key)), key);
        N wind(element(elements::Wind) + Settings{{"TUNE", 100}, {"MOTION", 30}, {"RESONANCE", 60}});
        const auto p = spectrum(wind.note(key, 7.0).l, 0.5, 262144); // a whistle in noise: the centre of its peak
        const double lo = noteHz(key - 0.7), hi = noteHz(key + 0.7), bin = kSr / 524288.0 * 2.0;
        double a = 0.0, b = 0.0;
        for (std::size_t i = 0; i < p.size(); ++i) if (i * bin > lo && i * bin < hi) { a += i * bin * p[i]; b += p[i]; }
        check("wind whistle", a / b, key);
        N drip(element(elements::Drips) + Settings{{"TUNE", 100}, {"RISE", 0}, {"TRIGGER", 1}});
        check("water drop", toneHz(drip.note(key, 0.3).l, 0.012, 0.03), key);
    }
    ZERO_CHECK(worst < 12.0);
}

ZERO_TEST(Elements, GrainsFallOnTheChord) {
    const auto spread = [](double tune) { // energy at chord tones against the notes between them
        N rig(element(elements::Glass) + Settings{{"TUNE", tune}, {"CHORD", 2}, {"DENSITY", 80}, {"PACE", 3}});
        const auto p = spectrum(rig.note(60, 12.0).l, 0.0, 524288);
        double on = 0.0, off = 0.0;
        for (int n = 84; n < 120; ++n) {
            const double e = band(p, noteHz(n - 0.3), noteHz(n + 0.3));
            const int c = n % 12;
            if (c == 0 || c == 4 || c == 7) on += e / 3.0;
            else off += e / 9.0;
        }
        return 10.0 * std::log10(on / off);
    };
    const double free = spread(0), tuned = spread(100);
    std::printf("  C major glass: chord tones over the others %.1f dB, untuned %.1f dB\n", tuned, free);
    ZERO_CHECK(tuned > 12.0);
    ZERO_CHECK(std::fabs(free) < 8.0);
}

ZERO_TEST(Elements, ThunderDarkensWithDistance) {
    std::vector<double> c;
    for (double d : {0.0, 35.0, 70.0, 100.0}) {
        N rig(element(elements::Thunder) + Settings{{"DISTANCE", d}});
        const Audio a = rig.note(48, 3.0);
        c.push_back(centroid(spectrum(a.l, 0.0, 65536)));
    }
    std::printf("  centroid at 0/35/70/100 %%: %.0f %.0f %.0f %.0f Hz\n", c[0], c[1], c[2], c[3]);
    ZERO_CHECK(c[0] > 1.2 * c[1] && c[1] > 1.2 * c[2] && c[2] > 1.1 * c[3]);
    // The clap comes first and bright, the roll is deep and lasts.
    N rig(element(elements::Thunder) + Settings{{"PACE", 0.25}, {"RELEASE", 6000}});
    const Audio a = rig.note(48, 6.0);
    const double clap = centroid(spectrum(a.l, 0.0, 8192)), roll = centroid(spectrum(a.l, 2.5, 65536));
    std::printf("  clap %.0f Hz, roll %.0f Hz; level %.1f then %.1f dB\n", clap, roll, db(rms(a.l, 0, 0.5)), db(rms(a.l, 2, 4)));
    ZERO_CHECK(clap > 1.6 * roll);
    ZERO_CHECK(rms(a.l, 0, 0.5) > 1.5 * rms(a.l, 2, 4));
    ZERO_CHECK(rms(a.l, 2, 4) > 0.004);
}

ZERO_TEST(Elements, EndlessBackgroundsDoNotRepeat) {
    // 45 s each; a loop of any length up to 20 s would show as a peak of the
    // envelope's or the waveform's autocorrelation.
    for (unsigned id : {elements::Wind, elements::Rain, elements::Stream_, elements::Fire, elements::Underwater}) {
        N rig(element(id));
        const Audio a = rig.note(55, 45.0);
        const auto e = envelope(a.l, 0.02);
        double worst = 0.0;
        for (std::size_t lag = 100; lag < 1000; ++lag) worst = std::max(worst, autocorrelation(e, lag));
        double wave = 0.0;
        for (std::size_t lag = at(0.25); lag < at(20.0); lag += 37) {
            double num = 0.0, den = 1e-20;
            for (std::size_t i = at(21.0); i < at(21.4); i += 2) { num += a.l[i] * a.l[i - lag]; den += 0.5 * (a.l[i] * a.l[i] + a.l[i - lag] * a.l[i - lag]); }
            wave = std::max(wave, num / den);
        }
        std::printf("  %-10s envelope %.2f, waveform %.2f\n", elements::kAtlas[id].name, worst, wave);
        ZERO_CHECK(worst < 0.7);
        ZERO_CHECK(wave < 0.8);
        ZERO_CHECK(rms(a.l, 40, 45) > 0.2 * rms(a.l, 5, 10)); // and it is still going
    }
}

ZERO_TEST(Elements, WavesComeAndGo) {
    N rig(element(elements::Sea));
    const Audio a = rig.note(60, 60.0);
    auto e = envelope(a.l, 0.25);
    std::vector<double> crests; // local maxima well above the mean
    double mean = 0.0;
    for (double v : e) mean += v / e.size();
    for (std::size_t i = 6; i + 6 < e.size(); ++i) {
        bool top = e[i] > 1.25 * mean;
        for (std::size_t k = i - 6; k <= i + 6; ++k) top = top && e[k] <= e[i];
        if (top) crests.push_back(i * 0.25);
    }
    double shortest = 99.0, longest = 0.0;
    for (std::size_t i = 1; i < crests.size(); ++i) {
        shortest = std::min(shortest, crests[i] - crests[i - 1]);
        longest = std::max(longest, crests[i] - crests[i - 1]);
    }
    std::printf("  %zu breakers in 60 s, %.1f to %.1f s apart\n", crests.size(), shortest, longest);
    ZERO_CHECK(crests.size() >= 5 && crests.size() <= 11);
    ZERO_CHECK(shortest > 4.0 && longest < 20.0 && longest - shortest > 0.5);
    if (crests.size() < 3) return;
    const double t = crests[1];
    ZERO_CHECK(centroid(spectrum(a.l, t, 32768)) > 1.5 * centroid(spectrum(a.l, t - 2.2, 32768))); // the break is white water
}

ZERO_TEST(Elements, FootstepsKeepACadence) {
    N rig(element(elements::Gravel) + Settings{{"INTENSITY", 60}});
    const auto e = envelope(rig.note(60, 20.0).l, 0.01);
    const double period = 0.01 * bestLag(e, 35, 90);
    std::printf("  a step every %.2f s\n", period);
    ZERO_CHECK_NEAR(period, 0.55, 0.05);
    N fast(element(elements::Gravel) + Settings{{"PACE", 1.5}});
    const double run = 0.01 * bestLag(envelope(fast.note(60, 20.0).l, 0.01), 22, 60);
    ZERO_CHECK_NEAR(run, 0.55 / 1.5, 0.05);
}

ZERO_TEST(Elements, IceCracksSweepDown) {
    dsp::GrainPool pool;
    dsp::NoiseGen rng;
    pool.setSampleRate(44100.0f);
    dsp::GrainSpec g;
    g.kind = dsp::GrainKind::Chirp;
    g.hz = 4000; g.seconds = 0.19f; g.slide = 40; g.level = 0.5f; g.panL = g.panR = 1;
    pool.start(g, rng);
    Samples x(at(0.3), 0.0f), y(x.size(), 0.0f);
    for (std::size_t i = 0; i + 16 <= x.size(); i += 16) pool.render(&x[i], &y[i], 16);
    const double a = toneHz(x, 0.0005, 0.003), b = toneHz(x, 0.03, 0.01), c = toneHz(x, 0.12, 0.03);
    std::printf("  %.0f -> %.0f -> %.0f Hz\n", a, b, c);
    ZERO_CHECK(a > 3000 && b < 0.7 * a && c < 0.4 * b + 400 && c < 700);
}

ZERO_TEST(Elements, FireCracklesAndWindHowls) {
    const auto kurtosis = [](const Samples& x) {
        double m2 = 0.0, m4 = 0.0;
        for (float v : x) { const double q = static_cast<double>(v) * v; m2 += q; m4 += q * q; }
        return m4 * x.size() / (m2 * m2);
    };
    N fire(element(elements::Fire) + Settings{{"COLOR", 0}}), wind(element(elements::Wind));
    const Audio f = fire.note(60, 15.0), w = wind.note(60, 15.0);
    std::printf("  kurtosis (noise = 3): fire %.1f, wind %.1f\n", kurtosis(f.l), kurtosis(w.l));
    ZERO_CHECK(kurtosis(f.l) > 6.0 && kurtosis(w.l) < 6.0);
    // More wind, higher howl.
    const auto howl = [](double intensity) {
        N rig(element(elements::Wind) + Settings{{"INTENSITY", intensity}, {"MOTION", 20}});
        return peakBin(spectrum(rig.note(60, 7.0).l, 0.5, 262144), 200, 2500);
    };
    const double calm = howl(25), storm = howl(95);
    std::printf("  howl %.0f Hz in a breeze, %.0f Hz in a storm\n", calm, storm);
    ZERO_CHECK(storm > 1.2 * calm);
}

ZERO_TEST(Elements, OneShotsEndAndKeysMatter) {
    N rig(element(elements::Glass) + Settings{{"TRIGGER", 1}, {"LENGTH", 0.8}, {"TUNE", 100}});
    const Audio a = rig.note(60, 5.0);
    ZERO_CHECK(rig.e.activeVoiceCount() == 0); // the key is still down
    ZERO_CHECK(rms(a.l, 0.0, 0.3) > 0.03);
    // Without TUNE the key is the size of the thing: low keys are bigger and deeper.
    const auto dark = [](int key) {
        N r(element(elements::Rockslide));
        return centroid(spectrum(r.note(key, 3.2).l, 0.1, 131072));
    };
    const double low = dark(36), high = dark(84);
    std::printf("  rockslide centroid: C2 %.0f Hz, C6 %.0f Hz\n", low, high);
    ZERO_CHECK(high > 1.4 * low);
}

ZERO_TEST(Elements, TheDoorFallsShutAndTheWindSinks) {
    N door(element(elements::Door) + Settings{{"RELEASE", 60}, {"MOTION", 0}});
    door.note(60, 1.0);
    door.e.noteOff(60);
    const Audio t = door.render(1.5);
    const auto p = spectrum(t.l, 0.0, 16384);
    std::printf("  door after the key: peak %.2f, %.0f %% of it below 200 Hz\n", peak(t.l), 100 * band(p, 20, 200) / band(p, 20, 20000));
    ZERO_CHECK(peak(t.l) > 0.1f);
    ZERO_CHECK(door.e.activeVoiceCount() == 0);
    N wind(element(elements::Wind) + Settings{{"TUNE", 100}, {"MOTION", 0}, {"RELEASE", 3000}, {"RESONANCE", 50}});
    const Audio on = wind.note(72, 3.0);
    wind.e.noteOff(72);
    const Audio off = wind.render(1.5);
    const double before = peakBin(spectrum(on.l, 1.0, 65536), 400, 600), after = peakBin(spectrum(off.l, 0.7, 16384), 300, 600);
    std::printf("  whistle %.0f Hz, dying away %.0f Hz\n", before, after);
    ZERO_CHECK(after < 0.92 * before);
}

ZERO_TEST(Elements, LoudnessWidthAndRepeatability) {
    double lo = 0.0, hi = -99.0;
    for (unsigned id = 0; id < elements::kElementCount; ++id) {
        N rig(element(id));
        const Audio a = rig.note(60, 6.0, 0.9f);
        // Level of the parts that sound: sparse events are not quiet, only rare.
        const auto e = envelope(a.l, 0.02);
        double s = 0.0;
        int n = 0;
        for (double v : e) if (v > 0.01) { s += v * v; ++n; }
        const double level = db(std::sqrt(s / std::max(1, n)));
        lo = std::min(lo, level); hi = std::max(hi, level);
        if (level < -25 || level > -12) std::printf("  %s: %.1f dB, peak %.2f\n", elements::kAtlas[id].name, level, peak(a.l));
        ZERO_CHECK(peak(a.l) < 1.0f && peak(a.l) > 0.1f);
        rig.e.reset();
        const Audio b = rig.note(60, 1.0, 0.9f);
        double d = 0.0;
        for (std::size_t i = 0; i < b.l.size(); ++i) d += std::fabs(b.l[i] - a.l[i]);
        ZERO_CHECK(d == 0.0);
    }
    std::printf("  24 elements at C4: %.1f .. %.1f dB while sounding\n", lo, hi);
    ZERO_CHECK(lo > -28.0 && hi < -11.0);
    N mono(element(elements::Trees) + Settings{{"WIDTH", 0}}), wide(element(elements::Trees) + Settings{{"WIDTH", 100}});
    ZERO_CHECK(stereoCorrelation(mono.note(60, 3.0)) > 0.99);
    ZERO_CHECK(std::fabs(stereoCorrelation(wide.note(60, 3.0))) < 0.25);
}

ZERO_TEST(Elements, WheelRaisesTheStorm) {
    N rig(element(elements::Trees) + Settings{{"INTENSITY", 20}, {"MOTION", 30}});
    const Audio calm = rig.note(60, 4.0);
    rig.cc(1, 127);
    rig.render(0.5);
    const Audio storm = rig.render(4.0);
    std::printf("  wheel down %.1f dB, up %.1f dB\n", db(rms(calm.l, 1)), db(rms(storm.l)));
    ZERO_CHECK(rms(storm.l) > 2.0 * rms(calm.l, 1));
}
