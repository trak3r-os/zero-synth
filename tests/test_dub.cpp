// ZERO-OS — facts about the DUB SIREN and GIZMO engines, measured on rendered
// audio: chords and tuning of the horns, what the timer chip does to the duty
// cycle, echo spacing and darkening, bounded self-oscillation, the dispersion
// of the spring; and for the gadgets the published numbers of the real things
// (tone pairs, cadences, sweep rates, counting statistics, Morse timing).
#include "engines/dubsiren_engine.h"
#include "engines/gizmo_engine.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace zero;

namespace {

constexpr double kSr = 44100.0;
using Settings = std::vector<std::pair<const char*, double>>;
using Wave = std::vector<float>;
struct Audio { Wave l, r; };

// A fresh engine with parameters set by display name, in real units.
template <typename Engine>
struct Rig {
    Engine e;
    unsigned block = 256;
    explicit Rig(const Settings& s = {}) {
        ZERO_CHECK(e.initialize(kSr, 256));
        set(s);
        e.reset(); // parameters are where the knobs are, not on their way there
    }
    void set(const Settings& s) { for (const auto& kv : s) set(kv.first, kv.second); }
    void set(const char* name, double real) {
        for (const auto& d : e.parameterDescriptors())
            if (d.name == name && !(d.id >= 21 && d.id <= 24)) {
                e.setParameter(d.id, mapRealToNormalized(d, static_cast<float>(real)));
                return;
            }
        std::printf("  no parameter '%s'\n", name);
        ZERO_CHECK(false);
    }
    void wheel(int value) {
        MidiEvent m;
        m.type = MidiEventType::ControlChange;
        m.data1 = 1;
        m.data2 = static_cast<std::uint8_t>(value);
        e.handleEvent(m);
    }
    Audio render(double seconds) {
        Audio a;
        Wave l(block), r(block);
        for (int left = static_cast<int>(seconds * kSr); left > 0; left -= static_cast<int>(block)) {
            const unsigned n = std::min(block, static_cast<unsigned>(left));
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e.process(l.data(), r.data(), n);
            a.l.insert(a.l.end(), l.begin(), l.begin() + n);
            a.r.insert(a.r.end(), r.begin(), r.begin() + n);
        }
        return a;
    }
    // Key down for `held` seconds, then `tail` more.
    Audio note(int n, double held, double tail = 0.0, float velocity = 1.0f) {
        e.noteOn(n, velocity);
        Audio a = render(held);
        e.noteOff(n);
        if (tail > 0.0) {
            const Audio b = render(tail);
            a.l.insert(a.l.end(), b.l.begin(), b.l.end());
            a.r.insert(a.r.end(), b.r.begin(), b.r.end());
        }
        return a;
    }
};
using D = Rig<DubsirenEngine>;
using G = Rig<GizmoEngine>;
using Horn = DubsirenEngine::Horn;
using Shape = DubsirenEngine::Shape;
using Gadget = GizmoEngine::Gadget;

template <typename E> double num(E e) { return static_cast<double>(static_cast<int>(e)); }

Settings operator+(Settings a, const Settings& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

// The sources alone, without echo, spring and sound system.
const Settings kDry = {{"SEND", 0}, {"SPRING", 0}, {"WEIGHT", 0}, {"DRIVE", 0}, {"WIDTH", 0}, {"DRIFT", 0}, {"BOTTLE", 0}, {"VELOCITY", 0}};
const Settings kHornDry = kDry + Settings{{"SOURCE", 0}, {"DETUNE", 0}, {"BUZZ", 0}, {"AIR", 0}};
const Settings kSirenDry = kDry + Settings{{"SOURCE", 1}, {"CAP", 0}, {"TONE", 16000}, {"DECAY", 0.01}};
// A gadget through a straight wire.
const Settings kWire = {{"SPEAKER", 1}, {"HONK", 0}, {"DRIVE", 0}, {"WIDTH", 0}, {"CHAOS", 0}, {"COLOR", 18000}, {"VELOCITY", 0}, {"PHRASE", 1}};
Settings gadget(Gadget g, double complex, bool real = false) {
    return kWire + Settings{{"GADGET", num(g)}, {"COMPLEX", complex}, {"TUNING", real ? 1.0 : 0.0}};
}

double noteHz(double n) { return 440.0 * std::pow(2.0, (n - 69.0) / 12.0); }
double db(double x) { return 20.0 * std::log10(std::max(x, 1e-9)); }
double centsOff(double hz, double ref) { return 1200.0 * std::log2(hz / ref); }
std::size_t at(double seconds) { return static_cast<std::size_t>(seconds * kSr); }

// Amplitude of one frequency in a window that starts at `from` seconds.
double tone(const Wave& x, double hz, double from, double length) {
    double re = 0.0, im = 0.0, sum = 0.0;
    const std::size_t a = at(from), n = at(length);
    for (std::size_t i = 0; i < n && a + i < x.size(); ++i) {
        const double t = static_cast<double>(i), u = t / static_cast<double>(n);
        const double w = 0.42 - 0.5 * std::cos(2.0 * M_PI * u) + 0.08 * std::cos(4.0 * M_PI * u);
        const double p = 2.0 * M_PI * hz * t / kSr;
        re += w * x[a + i] * std::cos(p);
        im += w * x[a + i] * std::sin(p);
        sum += w;
    }
    return sum > 0.0 ? 2.0 * std::sqrt(re * re + im * im) / sum : 0.0;
}

// Strongest frequency near `guess`, to about half a cent.
double peakHz(const Wave& x, double guess, double from, double length, double cents = 60.0) {
    double best = guess, level = 0.0;
    for (double step : {8.0, 2.0, 0.5}) {
        const double centre = best, span = step == 8.0 ? cents : step * 8.0;
        for (double c = -span; c <= span; c += step) {
            const double f = centre * std::pow(2.0, c / 1200.0), a = tone(x, f, from, length);
            if (a > level) { level = a; best = f; }
        }
    }
    return best;
}

double rms(const Wave& x, double from, double to) {
    const std::size_t a = at(from), b = std::min(x.size(), at(to));
    double s = 0.0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return b > a ? std::sqrt(s / static_cast<double>(b - a)) : 0.0;
}
double peak(const Wave& x, double from = 0.0, double to = 1e4) {
    double m = 0.0;
    for (std::size_t i = at(from); i < std::min(x.size(), at(to)); ++i) m = std::max(m, std::fabs(static_cast<double>(x[i])));
    return m;
}
double peak(const Audio& a, double from = 0.0, double to = 1e4) { return std::max(peak(a.l, from, to), peak(a.r, from, to)); }
bool finite(const Audio& a) {
    for (const Wave* w : {&a.l, &a.r})
        for (float v : *w)
            if (!std::isfinite(v)) return false;
    return true;
}

// Times of the upward zero crossings, interpolated (for pure or square tones).
std::vector<double> crossings(const Wave& x, double from, double to) {
    std::vector<double> t;
    for (std::size_t i = at(from) + 1; i < std::min(x.size(), at(to)); ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) t.push_back((static_cast<double>(i) - x[i] / (x[i] - x[i - 1])) / kSr);
    return t;
}
struct Track { std::vector<double> t, hz; };
Track pitchTrack(const Wave& x, double from, double to) {
    Track k;
    const std::vector<double> z = crossings(x, from, to);
    for (std::size_t i = 1; i < z.size(); ++i) { k.t.push_back(z[i]); k.hz.push_back(1.0 / (z[i] - z[i - 1])); }
    return k;
}
// How often the track rises through `hz`.
int risesThrough(const Track& k, double hz) {
    int n = 0;
    bool above = !k.hz.empty() && k.hz[0] > hz;
    for (double f : k.hz) {
        if (!above && f > hz * 1.03) { above = true; ++n; }
        else if (above && f < hz / 1.03) above = false;
    }
    return n;
}

// On and off times of a gated sound: level in 1 ms steps against a threshold,
// gaps shorter than `bridge` seconds do not count.
struct Mark { double on, off; };
std::vector<Mark> marks(const Wave& x, double threshold, double bridge) {
    std::vector<Mark> m;
    const std::size_t hop = at(0.001);
    for (std::size_t i = 0; i + hop <= x.size(); i += hop) {
        double p = 0.0;
        for (std::size_t k = 0; k < hop; ++k) p = std::max(p, std::fabs(static_cast<double>(x[i + k])));
        const double t = static_cast<double>(i) / kSr;
        if (p < threshold) continue;
        if (!m.empty() && t - m.back().off <= bridge) m.back().off = t + 0.001;
        else m.push_back({t, t + 0.001});
    }
    return m;
}

double difference(const Audio& a, const Audio& b) {
    if (a.l.size() != b.l.size()) return 1e9;
    double m = 0.0;
    for (std::size_t i = 0; i < a.l.size(); ++i)
        m = std::max({m, std::fabs(static_cast<double>(a.l[i]) - b.l[i]), std::fabs(static_cast<double>(a.r[i]) - b.r[i])});
    return m;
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

// Somebody turns every knob while holding keys, several times a second.
template <typename Engine>
void fuzz(unsigned seed, double seconds) {
    Rig<Engine> rig;
    std::uint32_t dice = seed;
    auto roll = [&dice](unsigned n) { dice = dice * 1664525u + 1013904223u; return (dice >> 8) % n; };
    const auto all = rig.e.parameterDescriptors();
    double loudest = 0.0;
    for (double t = 0.0; t < seconds; t += 0.02) {
        for (int k = 0; k < 3; ++k) rig.e.setParameter(all[roll(static_cast<unsigned>(all.size()))].id, static_cast<float>(roll(1001)) / 1000.0f);
        if (roll(4) == 0) rig.e.noteOn(24 + static_cast<int>(roll(84)), static_cast<float>(1 + roll(127)) / 127.0f);
        if (roll(4) == 0) rig.e.noteOff(24 + static_cast<int>(roll(84)));
        if (roll(400) == 0) rig.e.reset();
        if (roll(50) == 0) rig.wheel(static_cast<int>(roll(128)));
        const Audio a = rig.render(0.02);
        ZERO_CHECK(finite(a));
        loudest = std::max(loudest, peak(a));
    }
    ZERO_CHECK(loudest > 0.2 && loudest <= 1.0);
}

} // namespace

// --- DUB SIREN: horns ---------------------------------------------------------------

ZERO_TEST(Dubsiren, PanelRules) { checkPanelRules<DubsirenEngine>(); }

ZERO_TEST(Dubsiren, SurvivesEveryKnobAtOnce) { fuzz<DubsirenEngine>(9, 40.0); }

ZERO_TEST(Dubsiren, HornBlowsInTuneOverFiveOctaves) {
    // Nothing sets this pitch directly: a disc flaps on a pipe.
    for (int n : {36, 48, 57, 64, 72, 81, 88, 96}) {
        D rig(kHornDry + Settings{{"HORN", num(Horn::Can)}});
        const Audio a = rig.note(n, 1.6);
        const double off = centsOff(peakHz(a.l, noteHz(n), 0.8, 0.7), noteHz(n));
        if (std::fabs(off) > 6.0) std::printf("  note %d: %.1f cents\n", n, off);
        ZERO_CHECK(std::fabs(off) <= 6.0);
        const double level = db(rms(a.l, 0.8, 1.5));
        if (level < -25.0) std::printf("  note %d: %.1f dB\n", n, level);
        ZERO_CHECK(level > -25.0);
    }
}

ZERO_TEST(Dubsiren, LocomotiveChordsAreTheCastOnes) {
    // Five-chime on D#4: 311 370 415 494 622 Hz. Three-chime on C#4: 277 330 440.
    struct Case { Horn horn; int key; std::vector<double> hz; };
    const Case cases[] = {{Horn::Loco5, 63, {311.1, 370.0, 415.3, 493.9, 622.3}}, {Horn::Loco3, 61, {277.2, 329.6, 440.0}}};
    for (const Case& c : cases) {
        D rig(kHornDry + Settings{{"HORN", num(c.horn)}});
        const Audio a = rig.note(c.key, 2.4);
        double weakest = 1.0;
        for (double hz : c.hz) {
            ZERO_CHECK(std::fabs(centsOff(peakHz(a.l, hz, 1.2, 1.1, 40.0), hz)) < 6.0);
            weakest = std::min(weakest, tone(a.l, hz, 1.2, 1.1));
        }
        // Notes that are not in the chord (a tone above each bell) stay out of it.
        ZERO_CHECK(db(weakest) > db(tone(a.l, c.hz[0] * 1.06, 1.2, 1.1)) + 20.0);
    }
    ZERO_CHECK_NEAR(DubsirenEngine::bellInterval(Horn::Twin, 1), 4.0, 1e-6);  // major third
    ZERO_CHECK_NEAR(DubsirenEngine::bellInterval(Horn::Truck, 1), 3.0, 1e-6); // minor third
}

ZERO_TEST(Dubsiren, DancehallBellsBeatAgainstEachOther) {
    // Four bells a few cents apart: DETUNE spreads the partial, 0 makes it one line.
    auto spread = [](double detune) {
        D rig(kHornDry + Settings{{"HORN", num(Horn::Dancehall)}, {"DETUNE", detune}});
        const Audio a = rig.note(69, 3.0);
        double low = 1e9, high = 0.0;
        for (int i = 0; i < 80; ++i) { const double v = rms(a.l, 0.8 + 0.025 * i, 0.825 + 0.025 * i); low = std::min(low, v); high = std::max(high, v); }
        return db(high) - db(low);
    };
    const double apart = spread(0.6), together = spread(0.0);
    ZERO_CHECK(apart > together + 3.0);
}

ZERO_TEST(Dubsiren, BlastScoopsUpIntoTheNote) {
    D rig(kHornDry + Settings{{"HORN", num(Horn::Can)}, {"SCOOP", 6}});
    const Audio a = rig.note(69, 0.8, 0.5);
    double start = 0.0;
    for (const Mark& m : marks(a.l, 0.03, 0.02)) { start = m.on; break; }
    ZERO_CHECK(start < 0.01); // speaks at once
    const double first = peakHz(a.l, 420.0, start, 0.03, 400.0), steady = peakHz(a.l, 440.0, 0.5, 0.25);
    ZERO_CHECK(centsOff(first, steady) < -40.0);
    ZERO_CHECK(std::fabs(centsOff(steady, 440.0)) < 6.0);
    ZERO_CHECK(centsOff(peakHz(a.l, 420.0, 0.81, 0.04, 500.0), steady) < -30.0); // and sags when the valve shuts
}

ZERO_TEST(Dubsiren, BlareIsRichInHarmonicsAndFollowsPressure) {
    auto sound = [](double pressure, float velocity) {
        D rig(kHornDry + Settings{{"HORN", num(Horn::Can)}, {"PRESSURE", pressure}, {"VELOCITY", 1}});
        return rig.note(64, 1.2, 0.0, velocity).l;
    };
    const Wave loud = sound(0.8, 1.0f), soft = sound(0.8, 0.3f);
    const double f = noteHz(64);
    double strongest = 0.0;
    int audible = 0;
    for (int k = 1; k <= 14; ++k) strongest = std::max(strongest, tone(loud, k * f, 0.6, 0.5));
    for (int k = 1; k <= 14; ++k) audible += db(tone(loud, k * f, 0.6, 0.5)) > db(strongest) - 26.0;
    ZERO_CHECK(audible >= 10);
    ZERO_CHECK(rms(loud, 0.6, 1.1) > 1.3 * rms(soft, 0.6, 1.1));
}

ZERO_TEST(Dubsiren, BottleRunsOut) {
    auto drop = [](double bottle) {
        D rig(kHornDry + Settings{{"BOTTLE", bottle}, {"HORN", num(Horn::Can)}});
        const Audio a = rig.note(67, 6.0);
        return std::make_pair(db(rms(a.l, 5.0, 6.0)) - db(rms(a.l, 0.4, 0.9)),
                              centsOff(peakHz(a.l, noteHz(67), 5.0, 0.9, 500.0), peakHz(a.l, noteHz(67), 0.4, 0.4, 200.0)));
    };
    const auto full = drop(0.0), empty = drop(1.0);
    ZERO_CHECK(std::fabs(full.first) < 1.0 && std::fabs(full.second) < 5.0);
    ZERO_CHECK(empty.first < -2.5 && empty.second < -25.0);
}

ZERO_TEST(Dubsiren, ShortShortShortLong) {
    // 120 bpm: blasts at beats 0, 0.5, 1 and 1.5; the last one belongs to the key.
    D rig(kHornDry + Settings{{"HORN", num(Horn::Can)}, {"PATTERN", 3}, {"TEMPO", 120}});
    const Audio a = rig.note(76, 3.0, 0.6);
    const auto m = marks(a.l, 0.06, 0.03);
    ZERO_CHECK(m.size() == 4);
    if (m.size() != 4) return;
    for (int i = 1; i < 4; ++i) ZERO_CHECK_NEAR(m[i].on - m[0].on, 0.25 * i, 0.004);
    for (int i = 0; i < 3; ++i) ZERO_CHECK_NEAR(m[i].off - m[i].on, 0.18, 0.03);
    ZERO_CHECK_NEAR(m[3].off, 3.0, 0.08);
}

ZERO_TEST(Dubsiren, TapPlaysTheWholeSignalAndLettingGoStopsIt) {
    // Grade crossing: long, long, short, long; 0.5 s to the beat.
    auto blasts = [](double held) {
        D rig(kHornDry + Settings{{"HORN", num(Horn::Can)}, {"PATTERN", 5}, {"TEMPO", 120}});
        return marks(rig.note(76, held, 8.0).l, 0.06, 0.03);
    };
    const auto tap = blasts(0.1), stopped = blasts(2.0);
    ZERO_CHECK(tap.size() == 4 && stopped.size() == 2);
    if (tap.size() != 4) return;
    ZERO_CHECK(tap[0].off - tap[0].on > 1.1 && tap[2].off - tap[2].on < 0.45 && tap[3].off - tap[3].on > 1.6);
}

// --- DUB SIREN: siren box --------------------------------------------------------------

ZERO_TEST(Dubsiren, SirenSweepsItsDepthAtItsRate) {
    D rig(kSirenDry + Settings{{"WAVE", 3}, {"SHAPE", num(Shape::Triangle)}, {"DEPTH", 12}, {"RATE", 2}});
    const Audio a = rig.note(69, 4.1);
    const Track k = pitchTrack(a.l, 0.05, 4.05);
    const double low = *std::min_element(k.hz.begin(), k.hz.end()), high = *std::max_element(k.hz.begin(), k.hz.end());
    ZERO_CHECK(std::fabs(centsOff(low, 440.0)) < 15.0); // rests on the key
    ZERO_CHECK(std::fabs(centsOff(high, 880.0)) < 15.0);
    ZERO_CHECK(risesThrough(k, 622.0) == 8);
}

ZERO_TEST(Dubsiren, ModulatorShapesStayInRange) {
    for (int s = 0; s <= static_cast<int>(Shape::Chase); ++s)
        for (int i = 0; i < 1000; ++i) {
            const float v = DubsirenEngine::shapeValue(static_cast<Shape>(s), static_cast<float>(i) / 1000.0f, 0.5f);
            ZERO_CHECK(v >= -0.02f && v <= 1.02f);
        }
}

ZERO_TEST(Dubsiren, TimerChipKeepsItsLowTime) {
    // The control voltage stretches the charge of the capacitor, not the
    // discharge: at both ends of a square sweep the low part lasts equally long.
    D rig(kSirenDry + Settings{{"WAVE", 0}, {"CHIP", 1}, {"SHAPE", num(Shape::Square)}, {"DEPTH", 7}, {"RATE", 1}});
    const Audio a = rig.note(57, 1.0);
    auto lowTime = [&](double from, double to) {
        const std::vector<double> z = crossings(a.l, from, to);
        double below = 0.0;
        const std::size_t i0 = at(z.front()), i1 = at(z.back());
        for (std::size_t i = i0; i < i1; ++i) below += a.l[i] < 0.0f;
        return below / kSr / static_cast<double>(z.size() - 1);
    };
    const double fast = lowTime(0.1, 0.45), slow = lowTime(0.6, 0.95);
    ZERO_CHECK_NEAR(fast / slow, 1.0, 0.06);
    const Track k = pitchTrack(a.l, 0.1, 0.95);
    ZERO_CHECK_NEAR(centsOff(k.hz.front(), k.hz.back()), 700.0, 15.0);
}

ZERO_TEST(Dubsiren, CapacitorTurnsStepsIntoSwoops) {
    auto between = [](double cap) { // share of cycles that are on neither of the two pitches
        D rig(kSirenDry + Settings{{"WAVE", 3}, {"SHAPE", num(Shape::Square)}, {"DEPTH", 12}, {"RATE", 2}, {"CAP", cap}});
        const Track k = pitchTrack(rig.note(69, 2.0).l, 0.05, 1.95);
        double n = 0.0;
        for (double f : k.hz) n += f > 470.0 && f < 820.0;
        return n / static_cast<double>(k.hz.size());
    };
    ZERO_CHECK(between(0.0) < 0.05);
    ZERO_CHECK(between(0.7) > 0.4);
}

ZERO_TEST(Dubsiren, SubFoldsTheKeyBelowEightyHertz) {
    D rig(kSirenDry + Settings{{"SUB", 1}, {"WAVE", 3}});
    const Audio a = rig.note(69, 1.2);
    ZERO_CHECK_NEAR(peakHz(a.l, 55.0, 0.4, 0.8), 55.0, 0.3); // 440 / 8
    ZERO_CHECK(tone(a.l, 55.0, 0.4, 0.8) > 0.08);
}

// --- DUB SIREN: echo, spring, system ------------------------------------------------------

namespace {
// One short siren blip into the echo.
const Settings kBlip = kSirenDry + Settings{{"WAVE", 0}, {"SEND", 0.8}, {"TIME", 0.3}, {"FEEDBACK", 0.75}, {"WOW", 0}, {"LOW CUT", 60}, {"ECHO TONE", 2500}};
} // namespace

ZERO_TEST(Dubsiren, EchoRepeatsOnTimeAndGetsDarker) {
    D rig(kBlip);
    const Audio a = rig.note(72, 0.06, 2.4);
    const auto m = marks(a.l, 0.01, 0.02);
    ZERO_CHECK(m.size() >= 6);
    if (m.size() < 6) return;
    // Every pass costs the filter delay on top of the tape: a fraction of a millisecond.
    for (int i = 1; i < 5; ++i) ZERO_CHECK_NEAR(m[i].on - m[0].on, 0.3 * i, 0.002 + 0.001 * i);
    double level = 1e9, treble = 1e9;
    for (int i = 1; i < 6; ++i) { // the first repeat may be louder than the dry blip
        const double from = 0.3 * i, v = rms(a.l, from, from + 0.075);
        const double seventh = db(tone(a.l, 7.0 * noteHz(72), from, 0.06)) - db(tone(a.l, noteHz(72), from, 0.06));
        ZERO_CHECK(v < level);
        ZERO_CHECK(seventh < treble - 2.0); // at least 2 dB of 3.7 kHz lost on every pass
        level = v;
        treble = seventh;
    }
}

ZERO_TEST(Dubsiren, PlayHeadsSubdivideTheRepeat) {
    struct Case { int heads; std::vector<double> at; };
    for (const Case& c : {Case{1, {0.45, 0.6}}, Case{2, {0.2, 0.4, 0.6}}, Case{3, {0.15, 0.3, 0.45, 0.6}}}) {
        D rig(kBlip + Settings{{"TIME", 0.6}, {"HEADS", static_cast<double>(c.heads)}, {"FEEDBACK", 0}});
        const Audio a = rig.note(76, 0.04, 0.9);
        const auto m = marks(a.l, 0.01, 0.02);
        ZERO_CHECK(m.size() == c.at.size() + 1);
        for (std::size_t i = 0; i + 1 < m.size() && i < c.at.size(); ++i) ZERO_CHECK_NEAR(m[i + 1].on - m[0].on, c.at[i], 0.003);
    }
}

ZERO_TEST(Dubsiren, TimeKnobRepitchesTheTape) {
    // Half the time = double tape speed: what is recorded comes back an octave up.
    D rig(kSirenDry + Settings{{"WAVE", 3}, {"SEND", 1}, {"TIME", 0.8}, {"FEEDBACK", 0.95}, {"WOW", 0}, {"ECHO TONE", 8000}});
    rig.note(69, 0.7, 0.1);
    rig.set("TIME", 0.4);
    const Audio a = rig.render(1.6);
    ZERO_CHECK(tone(a.l, 880.0, 0.9, 0.3) > 4.0 * tone(a.l, 440.0, 0.9, 0.3));
    ZERO_CHECK(std::fabs(centsOff(peakHz(a.l, 880.0, 0.9, 0.3), 880.0)) < 15.0);
}

ZERO_TEST(Dubsiren, ThrowSendsOnlyTheLastWord) {
    D rig(kBlip + Settings{{"THROW", 1}, {"TIME", 0.5}, {"DECAY", 0.4}});
    const Audio a = rig.note(72, 1.5, 1.4);
    // While the key is down there is no echo at all: the level never changes.
    ZERO_CHECK_NEAR(db(rms(a.l, 0.2, 0.45)), db(rms(a.l, 1.0, 1.45)), 0.3);
    // On release the dry sound stops at once and the tape answers after TIME.
    ZERO_CHECK(rms(a.l, 1.6, 1.95) < 0.01 * rms(a.l, 1.0, 1.45));
    ZERO_CHECK(rms(a.l, 2.02, 2.15) > 0.25 * rms(a.l, 1.0, 1.45));
}

ZERO_TEST(Dubsiren, SelfOscillationIsBoundedForMinutes) {
    D rig(Settings{{"FEEDBACK", 1.2}, {"SEND", 1}, {"SPRING", 1}, {"SPR DECAY", 1}, {"WOW", 1}, {"DRIVE", 0.5}, {"WEIGHT", 1}, {"TIME", 0.2}, {"SUB", 0.5}});
    rig.wheel(127);
    rig.note(60, 1.0, 0.0);
    double first = 0.0, last = 0.0;
    for (int i = 0; i < 18; ++i) { // three minutes
        const Audio a = rig.render(10.0);
        ZERO_CHECK(finite(a));
        ZERO_CHECK(peak(a) < 1.0);
        last = rms(a.l, 0.0, 10.0);
        if (i == 0) first = last;
        if (i == 9) rig.note(55, 0.4, 0.1); // more fuel
    }
    ZERO_CHECK(last > 0.05);                           // it sings for ever
    ZERO_CHECK(std::fabs(db(last) - db(first)) < 9.0); // at the level of the tape
    rig.wheel(0);
    rig.set("FEEDBACK", 0.3);
    rig.render(9.0);
    ZERO_CHECK(peak(rig.render(1.0)) == 0.0); // and ends in real silence, not in denormals
}

ZERO_TEST(Dubsiren, WheelOpensTheEcho) {
    auto tail = [](int wheel) {
        D rig(kBlip + Settings{{"SEND", 0.1}, {"FEEDBACK", 0.2}});
        rig.wheel(wheel);
        return rms(rig.note(72, 0.1, 3.0).l, 2.0, 3.0);
    };
    ZERO_CHECK(tail(0) < 1e-4);
    ZERO_CHECK(tail(127) > 0.03);
}

ZERO_TEST(Dubsiren, SpringSmearsTrebleBehindBass) {
    // First bounce of a click: 2.5 kHz arrives clearly later than 600 Hz.
    auto arrival = [](float drip, double hz) {
        dsp::SpringTank tank;
        tank.prepare(static_cast<float>(kSr));
        tank.set(0.5f, drip, 0.3f);
        Wave out;
        float in[16] = {0.9f, 0.9f, 0.9f, 0.9f}, l[16], r[16];
        for (int b = 0; b < 400; ++b) {
            std::fill(l, l + 16, 0.0f);
            std::fill(r, r + 16, 0.0f);
            tank.process(in, l, r);
            std::fill(in, in + 16, 0.0f);
            out.insert(out.end(), l, l + 16);
        }
        double best = 0.0, when = 0.0;
        for (int ms = 0; ms < 90; ++ms) {
            const double v = tone(out, hz, 0.001 * ms, 0.008);
            if (v > best) { best = v; when = ms; }
        }
        return when;
    };
    const double strong = arrival(1.0f, 2500.0) - arrival(1.0f, 600.0), weak = arrival(0.0f, 2500.0) - arrival(0.0f, 600.0);
    ZERO_CHECK(strong > 8.0);
    ZERO_CHECK(strong > weak + 5.0);
}

ZERO_TEST(Dubsiren, SpringRingsAfterTheNoteAndCanBeKicked) {
    auto after = [](double spring, double kick) {
        D rig(kSirenDry + Settings{{"SPRING", spring}, {"SPR DECAY", 0.8}, {"KICK", kick}});
        return rms(rig.note(72, 0.1, 1.0).l, 0.3, 0.8);
    };
    ZERO_CHECK(after(0.0, 0.0) < 1e-6);
    ZERO_CHECK(after(0.8, 0.0) > 3e-3);
    const double soft = after(0.8, 0.0), kicked = after(0.8, 1.0);
    if (kicked < 1.1 * soft) std::printf("  spring %.4f, kicked %.4f\n", soft, kicked);
    ZERO_CHECK(kicked > 1.1 * soft);
}

ZERO_TEST(Dubsiren, HighPassSweepThinsAndWeightFattens) {
    auto bass = [](const Settings& s) {
        D rig(kSirenDry + Settings{{"WAVE", 0}} + s);
        return tone(rig.note(33, 1.0).l, 55.0, 0.4, 0.5);
    };
    const double flat = bass({});
    ZERO_CHECK(db(bass({{"HIGH PASS", 1000}, {"HP RESO", 0}})) < db(flat) - 35.0);
    ZERO_CHECK(db(bass({{"WEIGHT", 1}})) > db(flat) + 4.0);
}

ZERO_TEST(Dubsiren, SplitPutsHornsBelowMiddleC) {
    D rig(kSirenDry + Settings{{"SOURCE", 3}, {"WAVE", 3}, {"HORN", num(Horn::Can)}});
    const Wave low = rig.note(55, 0.8, 0.5).l, high = rig.note(67, 0.8).l;
    auto thirdHarmonic = [](const Wave& x, int n) { return tone(x, 3.0 * noteHz(n), 0.4, 0.35) / tone(x, noteHz(n), 0.4, 0.35); };
    ZERO_CHECK(thirdHarmonic(low, 55) > 0.3);   // blare
    ZERO_CHECK(thirdHarmonic(high, 67) < 0.03); // sine
}

ZERO_TEST(Dubsiren, RepeatableAfterResetButNeverTwiceTheSameBlast) {
    const Settings s = {{"HORN", num(Horn::Dancehall)}, {"PATTERN", 3}, {"SPRING", 0.5}, {"KICK", 0.5}, {"WOW", 0.8}};
    D rig(s);
    rig.e.reset();
    const Audio a = rig.note(64, 0.7, 0.6);
    rig.render(12.0); // echo and spring die, the engine goes idle
    const Audio second = rig.note(64, 0.7, 0.6);
    rig.e.reset();
    const Audio again = rig.note(64, 0.7, 0.6);
    ZERO_CHECK(difference(a, again) == 0.0);
    ZERO_CHECK(difference(a, second) > 0.02);
    D other(s); // and the host block size is inaudible
    other.block = 37;
    other.e.reset();
    ZERO_CHECK(difference(a, other.note(64, 0.7, 0.6)) < 1e-6);
}

ZERO_TEST(Dubsiren, EverySourceIsLoudCleanAndEnds) {
    for (int source = 0; source < 3; ++source)
        for (int k = 0; k < 11; ++k) {
            if (source == 0 && k > 7) continue;
            D rig(Settings{{"SOURCE", static_cast<double>(source)}, {"HORN", static_cast<double>(k % 8)}, {"SHAPE", static_cast<double>(k)},
                           {"PATTERN", static_cast<double>(k)}, {"DEPTH", 12}, {"WAVE", static_cast<double>(k % 6)}});
            const Audio a = rig.note(55, 2.5, 0.2, 0.9f);
            ZERO_CHECK(finite(a) && peak(a) < 1.0);
            double loudest = 0.0;
            for (int i = 0; i < 20; ++i) loudest = std::max(loudest, rms(a.l, 0.1 * i, 0.1 * i + 0.4));
            if (db(loudest) < -24.0 || db(loudest) > -8.0) std::printf("  source %d variant %d: %.1f dB\n", source, k, db(loudest));
            ZERO_CHECK(db(loudest) > -24.0 && db(loudest) < -8.0);
            rig.render(20.0);
            ZERO_CHECK(peak(rig.render(0.5)) == 0.0);
        }
}

// --- GIZMO: telephone ----------------------------------------------------------------------

ZERO_TEST(Gizmo, PanelRules) { checkPanelRules<GizmoEngine>(); }

ZERO_TEST(Gizmo, SurvivesEveryKnobAtOnce) { fuzz<GizmoEngine>(5, 60.0); }

ZERO_TEST(Gizmo, KeypadSendsTheRealTonePairs) {
    const double rows[4] = {697, 770, 852, 941}, columns[3] = {1209, 1336, 1477};
    for (int key = 0; key < 12; ++key) { // C4 = 1 ... A4 = 0, B4 = #
        G rig(gadget(Gadget::Keypad, 0.0));
        const Wave x = rig.note(60 + key, 0.5).l;
        const double row = rows[key / 3], column = columns[key % 3];
        const double low = tone(x, row, 0.05, 0.4), high = tone(x, column, 0.05, 0.4);
        ZERO_CHECK(std::fabs(centsOff(peakHz(x, row, 0.05, 0.4), row)) < 3.0);
        ZERO_CHECK(std::fabs(centsOff(peakHz(x, column, 0.05, 0.4), column)) < 3.0);
        ZERO_CHECK_NEAR(db(high) - db(low), 2.0, 1.0); // the twist of the standard
        for (double f : rows) if (f != row) ZERO_CHECK(tone(x, f, 0.05, 0.4) < 0.01 * low);
        for (double f : columns) if (f != column) ZERO_CHECK(tone(x, f, 0.05, 0.4) < 0.01 * low);
    }
}

ZERO_TEST(Gizmo, CallProgressTonesAndCadences) {
    const Wave dial = G(gadget(Gadget::DialTone, 0.5, true)).note(50, 1.0).l;
    ZERO_CHECK_NEAR(peakHz(dial, 350.0, 0.1, 0.8), 350.0, 0.5);
    ZERO_CHECK_NEAR(peakHz(dial, 440.0, 0.1, 0.8), 440.0, 0.5);

    const Wave busy = G(gadget(Gadget::Busy, 0.5, true)).note(50, 3.2).l;
    ZERO_CHECK_NEAR(peakHz(busy, 480.0, 0.05, 0.4), 480.0, 1.0);
    ZERO_CHECK_NEAR(peakHz(busy, 620.0, 0.05, 0.4), 620.0, 1.0);
    const auto m = marks(busy, 0.02, 0.02);
    ZERO_CHECK(m.size() == 4);
    for (std::size_t i = 0; i < std::min<std::size_t>(m.size(), 3); ++i) {
        ZERO_CHECK_NEAR(m[i].on, static_cast<double>(i), 0.005);
        ZERO_CHECK_NEAR(m[i].off - m[i].on, 0.5, 0.01);
    }

    // Special information tones: three times a third of a second.
    const Wave sit = G(gadget(Gadget::NoService, 0.5, true)).note(50, 1.2).l;
    const double hz[3] = {950.0, 1400.0, 1800.0};
    for (int i = 0; i < 3; ++i) ZERO_CHECK_NEAR(peakHz(sit, hz[i], 0.33 * i + 0.03, 0.27), hz[i], 1.5);
    ZERO_CHECK(rms(sit, 1.02, 1.2) < 1e-3);

    // On a key the interval stays and the lower tone is the key.
    const Wave keyed = G(gadget(Gadget::DialTone, 0.5)).note(64, 1.0).l;
    ZERO_CHECK(std::fabs(centsOff(peakHz(keyed, noteHz(64), 0.1, 0.8), noteHz(64))) < 2.0);
    ZERO_CHECK(std::fabs(centsOff(peakHz(keyed, noteHz(64) * 440.0 / 350.0, 0.1, 0.8), noteHz(64) * 440.0 / 350.0)) < 2.0);
}

ZERO_TEST(Gizmo, OldPhoneHammersTwentyTimesASecondAndRingsOut) {
    G rig(gadget(Gadget::OldPhone, 0.0, true));
    const Audio a = rig.note(60, 5.0, 1.0);
    ZERO_CHECK(rms(a.l, 1.0, 1.9) > 0.05);                    // 2 s of ringing
    ZERO_CHECK(rms(a.l, 4.0, 5.0) < 0.02 * rms(a.l, 1.0, 1.9)); // 4 s of silence
    // Both gongs, and strokes of 20 Hz: the level of one gong pulses at 10 Hz.
    ZERO_CHECK(tone(a.l, 1040.0, 0.5, 1.4) > 0.02 && tone(a.l, 1040.0 * 1.19, 0.5, 1.4) > 0.02);
    G cut(gadget(Gadget::OldPhone, 0.0, true));
    const Audio b = cut.note(60, 1.0, 2.0);
    ZERO_CHECK(rms(b.l, 1.05, 1.15) > 0.1 * rms(b.l, 0.8, 1.0)); // brass does not stop with the hammer
    ZERO_CHECK(rms(b.l, 2.8, 3.0) < 1e-4);
}

ZERO_TEST(Gizmo, ModemSpeaksTheProtocol) {
    // The whole call: dial tone, digits, ringback, then the answer tone at 2.75 s.
    const Wave x = G(gadget(Gadget::Modem, 1.0)).note(60, 6.5).l;
    ZERO_CHECK_NEAR(peakHz(x, 350.0, 0.05, 0.4), 350.0, 1.0);
    ZERO_CHECK_NEAR(peakHz(x, 2100.0, 2.8, 0.36), 2100.0, 2.0);
    ZERO_CHECK(tone(x, 2100.0, 2.85, 0.3) > 0.05);
    // The phase of the answer tone turns over every 450 ms.
    auto phase = [&](double from) {
        double re = 0.0, im = 0.0;
        for (std::size_t i = at(from); i < at(from + 0.2); ++i) {
            const double p = 2.0 * M_PI * 2100.0 * static_cast<double>(i) / kSr;
            re += x[i] * std::cos(p);
            im += x[i] * std::sin(p);
        }
        return std::atan2(im, re);
    };
    ZERO_CHECK(std::cos(phase(2.85) - phase(3.3)) < -0.9);
    ZERO_CHECK(std::cos(phase(2.85) - phase(3.75)) > 0.9);
    // 300 baud: four frequencies share the line at 4.53 s.
    // Keyed that fast they are no steady lines: average the power of short windows.
    auto power = [&](double hz) {
        double sum = 0.0;
        for (int i = 0; i < 30; ++i) sum += std::pow(tone(x, hz, 4.56 + 0.027 * i, 0.027), 2.0);
        return std::sqrt(sum / 30.0);
    };
    double weakest = 1.0;
    for (double f : {980.0, 1180.0, 1650.0, 1850.0}) weakest = std::min(weakest, power(f));
    ZERO_CHECK(weakest > 0.03);
    ZERO_CHECK(weakest > 4.0 * power(1415.0));
    // A fax calls with 1100 Hz for half a second.
    const Wave fax = G(gadget(Gadget::Fax, 1.0)).note(60, 1.0).l;
    ZERO_CHECK_NEAR(peakHz(fax, 1100.0, 0.05, 0.4), 1100.0, 1.0);
    ZERO_CHECK(rms(fax, 0.55, 0.95) < 1e-3);
}

// --- GIZMO: sirens, instruments, telegraph -----------------------------------------------------

ZERO_TEST(Gizmo, EmergencySirensSweepAsInTheStreet) {
    // Wail 12 cycles a minute, yelp 180; more than an octave each.
    struct Case { Gadget g; double seconds; int cycles; };
    for (const Case& c : {Case{Gadget::Wail, 15.0, 3}, Case{Gadget::Yelp, 5.0, 15}}) {
        const Track k = pitchTrack(G(gadget(c.g, 0.0, true)).note(60, c.seconds).l, 0.02, c.seconds);
        const double low = *std::min_element(k.hz.begin(), k.hz.end()), high = *std::max_element(k.hz.begin(), k.hz.end());
        ZERO_CHECK_NEAR(low, 600.0, 20.0);
        ZERO_CHECK(high > 1250.0 && high < 1500.0);
        ZERO_CHECK(risesThrough(k, 900.0) == c.cycles);
    }
    // Two-tone horn: a fourth, 0.75 s each.
    const Wave x = G(gadget(Gadget::HiLo, 0.0, true)).note(60, 3.0).l;
    const double a = peakHz(x, 440.0, 0.1, 0.6), b = peakHz(x, 587.0, 0.85, 0.6), again = peakHz(x, 440.0, 1.6, 0.6);
    ZERO_CHECK_NEAR(a, 440.0, 1.0);
    ZERO_CHECK_NEAR(b / a, 4.0 / 3.0, 0.004);
    ZERO_CHECK_NEAR(again, a, 0.5);
}

ZERO_TEST(Gizmo, GeigerCountsLikeRadioactivity) {
    // Independent events: the variance of the counts equals their mean.
    auto counts = [](int note, double seconds) {
        G rig(gadget(Gadget::Geiger, 0.0));
        const auto m = marks(rig.note(note, seconds).l, 0.08, 0.006);
        std::vector<double> perSecond(static_cast<std::size_t>(seconds), 0.0);
        for (const Mark& k : m) if (k.on < seconds) perSecond[static_cast<std::size_t>(k.on)] += 1.0;
        return perSecond;
    };
    auto mean = [](const std::vector<double>& v) { double s = 0.0; for (double x : v) s += x; return s / static_cast<double>(v.size()); };
    const std::vector<double> slow = counts(48, 120.0);
    const double m = mean(slow);
    ZERO_CHECK_NEAR(m, 3.0, 0.5);
    double variance = 0.0;
    for (double x : slow) variance += (x - m) * (x - m) / static_cast<double>(slow.size());
    ZERO_CHECK(variance / m > 0.65 && variance / m < 1.45);
    ZERO_CHECK_NEAR(mean(counts(52, 60.0)) / m, 2.0, 0.5); // four semitones = twice the activity
}

ZERO_TEST(Gizmo, MorseKeepsTheOfficialTiming) {
    // "SOS " at 20 words a minute: dot 60 ms, dash 3 dots, gaps 1, 3 and 7.
    G rig(gadget(Gadget::Morse, 0.0));
    const auto m = marks(rig.note(72, 4.0).l, 0.04, 0.02);
    const double marksInDots[9] = {1, 1, 1, 3, 3, 3, 1, 1, 1}, gapsInDots[9] = {1, 1, 3, 1, 1, 3, 1, 1, 7};
    ZERO_CHECK(m.size() > 9);
    if (m.size() <= 9) return;
    for (int i = 0; i < 9; ++i) {
        ZERO_CHECK_NEAR(m[i].off - m[i].on, 0.06 * marksInDots[i], 0.006);
        ZERO_CHECK_NEAR(m[i + 1].on - m[i].off, 0.06 * gapsInDots[i], 0.006);
    }
}

ZERO_TEST(Gizmo, HeartBeatsAndFlatlines) {
    G rig(gadget(Gadget::Heart, 0.0, true) + Settings{{"LENGTH", 1.5}});
    const Audio a = rig.note(60, 4.0, 2.5);
    const auto m = marks(a.l, 0.04, 0.02);
    ZERO_CHECK(m.size() == 6); // five pips at 75 a minute, then one long tone
    if (m.size() != 6) return;
    for (int i = 1; i < 5; ++i) ZERO_CHECK_NEAR(m[i].on - m[i - 1].on, 0.8, 0.01);
    ZERO_CHECK_NEAR(m[5].off - m[5].on, 1.5, 0.06);
}

ZERO_TEST(Gizmo, SonarEchoesComeBack) {
    G rig(gadget(Gadget::Sonar, 0.0, true) + Settings{{"NOISE", 0}});
    const Audio a = rig.note(60, 3.2);
    const auto m = marks(a.l, 0.02, 0.05);
    ZERO_CHECK(m.size() == 2); // the ping and one target
    if (m.size() == 2) {
        ZERO_CHECK(m[1].on > 0.45);
        ZERO_CHECK_NEAR(peakHz(a.l, 1200.0, m[1].on, 0.08, 100.0), 1200.0, 12.0);
        ZERO_CHECK(peak(a.l, m[1].on, m[1].off) < 0.6 * peak(a.l, 0.0, 0.2));
    }
}

ZERO_TEST(Gizmo, StepperTurnsAroundEveryEightySteps) {
    // The key is the step rate, and the stops come every 80 steps: 1.22 s at C2.
    G rig(gadget(Gadget::Stepper, 0.0));
    const Wave x = rig.note(48, 3.0).l;
    ZERO_CHECK(std::fabs(centsOff(peakHz(x, noteHz(48), 0.1, 0.45), noteHz(48))) < 3.0);
    const double turn = 80.0 / noteHz(48);
    for (int k = 1; k <= 4; ++k)
        ZERO_CHECK(peak(x, k * turn - 0.004, k * turn + 0.012) > 1.2 * peak(x, (k - 0.5) * turn - 0.004, (k - 0.5) * turn + 0.012));
}

// --- GIZMO: playing it -------------------------------------------------------------------------

ZERO_TEST(Gizmo, TonalGadgetsPlayInTune) {
    struct Case { Gadget g; double from, length, ratio; };
    for (const Case& c : {Case{Gadget::Droid, 0.6, 0.5, 1.0}, Case{Gadget::Theremin, 0.8, 1.2, 1.0}, Case{Gadget::Morse, 0.605, 0.17, 1.0},
                          Case{Gadget::Ringer, 0.005, 0.034, 1.0}, Case{Gadget::Busy, 0.05, 0.4, 1.0}, Case{Gadget::HiLo, 0.05, 0.6, 1.0},
                          Case{Gadget::Shortwave, 1.0, 0.6, 1.0}, Case{Gadget::Coin, 0.1, 0.3, 4.0 / 3.0}})
        for (int n : {48, 60, 72}) {
            G rig(gadget(c.g, 0.0));
            const double want = noteHz(n) * c.ratio, off = centsOff(peakHz(rig.note(n, 2.2).l, want, c.from, c.length), want);
            if (std::fabs(off) > 8.0) std::printf("  %s note %d: %.1f cents\n", GizmoEngine::gadgetNames()[static_cast<int>(c.g)], n, off);
            ZERO_CHECK(std::fabs(off) <= 8.0);
        }
}

ZERO_TEST(Gizmo, PowerUpEndsTwoOctavesUp) {
    G rig(gadget(Gadget::PowerUp, 0.0));
    // The last note shakes at 9 Hz: count its cycles over three shakes.
    const auto z = crossings(rig.note(60, 1.0).l, 0.42, 0.42 + 3.0 / 9.0);
    ZERO_CHECK(std::fabs(centsOff(static_cast<double>(z.size() - 1) / (z.back() - z.front()), noteHz(84))) < 5.0);
}

ZERO_TEST(Gizmo, RobotPhraseComesHomeToTheKey) {
    for (int phrase : {1, 4, 9}) {
        G rig(gadget(Gadget::Robot, 0.2) + Settings{{"PLAY", 1}, {"PHRASE", static_cast<double>(phrase)}, {"LENGTH", 10}});
        const Wave x = rig.note(60, 4.0).l;
        const auto m = marks(x, 0.02, 0.03);
        ZERO_CHECK(!m.empty() && m.back().off < 3.5); // one phrase, then it waits
        // Whatever the last word was, it ends around the octave of the key.
        const double off = centsOff(peakHz(x, noteHz(72), m.back().off - 0.06, 0.05, 700.0), noteHz(72));
        if (std::fabs(off) > 720.0) std::printf("  phrase %d ends %.0f cents off\n", phrase, off);
        ZERO_CHECK(std::fabs(off) <= 720.0);
    }
}

ZERO_TEST(Gizmo, NumberedPhrasesRepeatNewOnesDoNot) {
    auto twoTakes = [](double phrase) {
        G rig(gadget(Gadget::Robot, 0.6) + Settings{{"PHRASE", phrase}, {"PLAY", 1}, {"LENGTH", 10}});
        const Audio a = rig.note(60, 2.5, 0.5), b = rig.note(60, 2.5, 0.5);
        double same = 0.0, energy = 0.0;
        for (double t = 0.0; t < 2.4; t += 0.02) {
            const double p = rms(a.l, t, t + 0.02), q = rms(b.l, t, t + 0.02);
            same += (p - q) * (p - q);
            energy += p * p + q * q;
        }
        return same / energy;
    };
    ZERO_CHECK(twoTakes(7.0) < 0.01);
    ZERO_CHECK(twoTakes(0.0) > 0.15);
}

ZERO_TEST(Gizmo, SaucerLeavesThePlanet) {
    G rig(gadget(Gadget::Saucer, 0.0) + Settings{{"RANGE", 0.3}});
    const Audio a = rig.note(60, 1.0, 1.5);
    const Track before = pitchTrack(a.l, 0.5, 1.0), after = pitchTrack(a.l, 1.9, 2.0);
    auto median = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
    ZERO_CHECK(median(after.hz) > 1.8 * median(before.hz));
    ZERO_CHECK(rms(a.l, 2.45, 2.5) < 1e-3);
}

ZERO_TEST(Gizmo, KitPutsOneGadgetOnEachKey) {
    // C2 is the first gadget; the phone keypad of the kit is still a keypad.
    const int key = 36 + static_cast<int>(Gadget::DialTone) - 1;
    const Wave kit = G(gadget(Gadget::Kit, 0.5)).note(key, 0.6).l, single = G(gadget(Gadget::DialTone, 0.5)).note(60, 0.6).l;
    ZERO_CHECK_NEAR(peakHz(kit, noteHz(60), 0.1, 0.4), noteHz(60), 0.5);
    ZERO_CHECK_NEAR(db(rms(kit, 0.1, 0.5)), db(rms(single, 0.1, 0.5)), 0.5);
}

ZERO_TEST(Gizmo, SmallSpeakersHaveNoBass) {
    auto balance = [](double speaker) {
        G rig(gadget(Gadget::Droid, 0.0) + Settings{{"SPEAKER", speaker}, {"WAVE", 5}});
        const Wave x = rig.note(45, 1.0).l;
        return db(tone(x, 110.0, 0.5, 0.4)) - db(tone(x, 1100.0, 0.5, 0.4));
    };
    ZERO_CHECK(balance(0.0) < balance(1.0) - 25.0);
}

ZERO_TEST(Gizmo, EmptyBatterySlowsAndSinks) {
    G fresh(gadget(Gadget::HiLo, 0.0)), tired(gadget(Gadget::HiLo, 0.0) + Settings{{"BATTERY", 0.3}});
    const Track a = pitchTrack(fresh.note(60, 6.0).l, 0.1, 6.0), b = pitchTrack(tired.note(60, 6.0).l, 0.1, 6.0);
    ZERO_CHECK(*std::min_element(b.hz.begin(), b.hz.end()) < 0.85 * *std::min_element(a.hz.begin(), a.hz.end()));
    ZERO_CHECK(risesThrough(b, noteHz(62)) < risesThrough(a, noteHz(62)));
}

ZERO_TEST(Gizmo, CrushedConverterHoldsItsSteps) {
    // 3 bit: at most 2 * 4 + 1 levels before the loudspeaker rounds them off.
    auto harsh = [](double bits, double hz) {
        G rig(gadget(Gadget::Theremin, 0.0) + Settings{{"BITS", bits}, {"CRUSH", hz}});
        const Wave x = rig.note(60, 1.0).l;
        double other = 0.0;
        for (double f : {4000.0 - noteHz(60), 4000.0 + noteHz(60), 5.0 * noteHz(60), 9.0 * noteHz(60), 15.0 * noteHz(60)})
            other = std::max(other, tone(x, f, 0.4, 0.5));
        return db(other) - db(tone(x, noteHz(60), 0.4, 0.5));
    };
    ZERO_CHECK(harsh(12, 44000) < -50.0);
    ZERO_CHECK(harsh(3, 44000) > -42.0);
    ZERO_CHECK(harsh(12, 4000) > -30.0); // images of the slow clock
}

ZERO_TEST(Gizmo, ShotsAndOnceEndByThemselves) {
    for (int g = 1; g < static_cast<int>(Gadget::Count); ++g) {
        // ONCE: silent in the end although the key stays down.
        G once(Settings{{"GADGET", static_cast<double>(g)}, {"PLAY", 1}, {"LENGTH", 0.8}});
        once.e.noteOn(60, 0.9f);
        const Audio a = once.render(1.0);
        once.render(14.0);
        const bool quiet = peak(once.render(0.3)) < 1e-4;
        if (!quiet) std::printf("  %s: ONCE never ends\n", GizmoEngine::gadgetNames()[g]);
        ZERO_CHECK(quiet && peak(a) > 0.03);
        // SHOT: a 5 ms trigger is enough for the whole gesture.
        G shot(Settings{{"GADGET", static_cast<double>(g)}, {"PLAY", 2}, {"LENGTH", 0.8}});
        const Audio b = shot.note(60, 0.005, 0.8);
        const bool speaks = rms(b.l, 0.05, 0.7) > (g == static_cast<int>(Gadget::Geiger) ? 0.004 : 0.012);
        if (!speaks) std::printf("  %s: SHOT too short\n", GizmoEngine::gadgetNames()[g]);
        ZERO_CHECK(speaks);
        shot.render(14.0);
        ZERO_CHECK(peak(shot.render(0.3)) < 1e-4);
    }
}

ZERO_TEST(Gizmo, EveryGadgetIsLoudCleanRepeatableAndEnds) {
    for (int g = 1; g < static_cast<int>(Gadget::Count); ++g) {
        const Settings s = {{"GADGET", static_cast<double>(g)}, {"CHAOS", 0.6}, {"GLITCH", 0.4}, {"COMPLEX", 0.8}, {"DOUBLE", 0.3}, {"RING", 0.2}};
        G rig(s);
        rig.e.reset();
        const Audio a = rig.note(60, 2.0, 0.5, 0.9f);
        ZERO_CHECK(finite(a) && peak(a) < 1.0);
        double loudest = 0.0;
        for (int i = 0; i < 20; ++i) loudest = std::max(loudest, std::max(rms(a.l, 0.1 * i, 0.1 * i + 0.4), rms(a.r, 0.1 * i, 0.1 * i + 0.4)));
        if (db(loudest) < -24.0 || db(loudest) > -9.0) std::printf("  %s: %.1f dB\n", GizmoEngine::gadgetNames()[g], db(loudest));
        ZERO_CHECK(db(loudest) > -24.0 && db(loudest) < -9.0);
        rig.render(9.0);
        ZERO_CHECK(peak(rig.render(0.2)) < 1e-4);
        rig.e.reset();
        ZERO_CHECK(difference(a, rig.note(60, 2.0, 0.5, 0.9f)) == 0.0);
        G other(s);
        other.block = 37;
        other.e.reset();
        const double d = difference(a, other.note(60, 2.0, 0.5, 0.9f));
        if (d > 1e-5) std::printf("  %s: block size changes %.2g\n", GizmoEngine::gadgetNames()[g], d);
        ZERO_CHECK(d <= 1e-5); // rounding of ramps split in two
    }
}
