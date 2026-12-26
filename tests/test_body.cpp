// ZERO-OS — character tests for the body simulators BROWN and TRACT: the
// physics that makes them recognisable (self-oscillation threshold, period
// doubling, pressure run-out, formants, consonants, false folds) is measured
// on the DSP parts and on rendered audio.
#include "dsp/flap_valve.h"
#include "dsp/seat_room.h"
#include "dsp/vocal_tract.h"
#include "dsp/wave_joints.h"
#include "engines/brown_engine.h"
#include "engines/tract_engine.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace zero;
using dsp::FlapValve;
using dsp::Vowel;
using dsp::VocalTract;

namespace {

constexpr double kSr = 44100.0, kPi = 3.14159265358979323846;
using Settings = std::vector<std::pair<const char*, double>>;
using Mono = std::vector<float>;

struct Audio {
    Mono l, r;
    Mono mono() const {
        Mono m(l.size());
        for (std::size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (l[i] + r[i]);
        return m;
    }
};

struct Rig { // a fresh engine; parameters by display name in real units, enums by option name or index
    std::unique_ptr<SynthEngine> e;
    Rig(SynthEngine* engine, const Settings& s = {}) : e(engine) {
        ZERO_CHECK(e->initialize(static_cast<unsigned>(kSr), 256));
        for (const auto& kv : s) set(kv.first, kv.second);
        e->reset();
    }
    void set(const char* name, double real) {
        for (const auto& d : e->parameterDescriptors())
            if (d.name == name && !(d.id >= 21 && d.id <= 24)) {
                e->setParameter(d.id, mapRealToNormalized(d, static_cast<float>(real)));
                return;
            }
        std::printf("  no parameter '%s'\n", name);
        ZERO_CHECK(false);
    }
    void event(MidiEventType type, int data1, int data2 = 0, int bend = 0) {
        MidiEvent m;
        m.type = type;
        m.data1 = static_cast<std::uint8_t>(data1);
        m.data2 = static_cast<std::uint8_t>(data2);
        m.pitchBend = static_cast<std::int16_t>(bend);
        e->handleEvent(m);
    }
    void wheel(double x) { event(MidiEventType::ControlChange, 1, static_cast<int>(x * 127.0)); }
    Audio render(double seconds, unsigned block = 256) {
        const std::size_t n = static_cast<std::size_t>(seconds * kSr);
        Audio a;
        a.l.assign(n, 0.0f);
        a.r.assign(n, 0.0f);
        for (std::size_t i = 0; i < n; i += block)
            e->process(a.l.data() + i, a.r.data() + i, static_cast<unsigned>(std::min<std::size_t>(block, n - i)));
        return a;
    }
    Mono note(int n, double held, double after = 0.0, float velocity = 0.8f) {
        e->noteOn(n, velocity);
        Mono a = render(held).mono();
        e->noteOff(n);
        if (after > 0.0) { const Mono b = render(after).mono(); a.insert(a.end(), b.begin(), b.end()); }
        return a;
    }
};
Rig brown(const Settings& s = {}) { return Rig(new BrownEngine, s); }
Rig tract(const Settings& s = {}) { return Rig(new TractEngine, s); }

double noteHz(double n) { return 440.0 * std::pow(2.0, (n - 69.0) / 12.0); }

Mono cut(const Mono& x, double from, double to) {
    const auto at = [&](double t) { return x.begin() + static_cast<std::ptrdiff_t>(std::min<double>(static_cast<double>(x.size()), t * kSr)); };
    return Mono(at(from), at(to));
}
double rmsDb(const Mono& x) {
    double e = 1e-20;
    for (float v : x) e += static_cast<double>(v) * v;
    return 10.0 * std::log10(e / std::max<std::size_t>(1, x.size()));
}
double peakOf(const Mono& x) {
    double p = 0.0;
    for (float v : x) p = std::max(p, static_cast<double>(std::fabs(v)));
    return p;
}

void fft(std::vector<std::complex<double>>& a) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> w = std::polar(1.0, -2.0 * kPi / static_cast<double>(len));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> t = 1.0;
            for (std::size_t k = 0; k < len / 2; ++k, t *= w) {
                const auto u = a[i + k], v = a[i + k + len / 2] * t;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}

// Averaged power spectrum (Hann, half overlap).
struct Spectrum {
    std::vector<double> p;
    double binHz;
    Spectrum(const Mono& x, std::size_t size, double sr = kSr) : p(size / 2 + 1, 0.0), binHz(sr / static_cast<double>(size)) {
        std::vector<std::complex<double>> a(size);
        for (std::size_t at = 0; at == 0 || at + size <= x.size(); at += size / 2) {
            for (std::size_t i = 0; i < size; ++i)
                a[i] = at + i < x.size() ? x[at + i] * (0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(size))) : 0.0;
            fft(a);
            for (std::size_t i = 0; i < p.size(); ++i) p[i] += std::norm(a[i]);
        }
    }
    double band(double lo, double hi) const {
        double e = 1e-20;
        for (std::size_t i = 1; i < p.size(); ++i) if (static_cast<double>(i) * binHz >= lo && static_cast<double>(i) * binHz < hi) e += p[i];
        return e;
    }
    double share(double lo, double hi) const { return band(lo, hi) / band(0.0, 1e9); }
    double peakHz(double lo, double hi) const {
        std::size_t best = 1;
        double top = -1.0;
        for (std::size_t i = 1; i < p.size(); ++i) {
            const double f = static_cast<double>(i) * binHz;
            if (f >= lo && f < hi && p[i] > top) { top = p[i]; best = i; }
        }
        return static_cast<double>(best) * binHz;
    }
    double centroid(double lo = 0.0, double hi = 1e9) const {
        double e = 1e-20, m = 0.0;
        for (std::size_t i = 1; i < p.size(); ++i) {
            const double f = static_cast<double>(i) * binHz;
            if (f >= lo && f < hi) { e += p[i]; m += p[i] * f; }
        }
        return m / e;
    }
    double at(double hz) const { // strongest bin within one and a half bins
        return band(hz - 1.6 * binHz, hz + 1.6 * binHz);
    }
};

double correlation(const Mono& x, std::size_t lag) {
    double ab = 0.0, aa = 1e-20, bb = 1e-20;
    for (std::size_t i = 0; i + lag < x.size(); ++i) {
        ab += static_cast<double>(x[i]) * x[i + lag];
        aa += static_cast<double>(x[i]) * x[i];
        bb += static_cast<double>(x[i + lag]) * x[i + lag];
    }
    return ab / std::sqrt(aa * bb);
}

// Pitch near a guess: the lag of several whole periods where the signal best
// matches itself, refined with a parabola.
double pitchHz(const Mono& x, double guess, double range = 1.0, unsigned periods = 1) {
    const double centre = kSr / guess;
    std::size_t best = 0;
    double top = -2.0;
    const double k = std::pow(2.0, range / 12.0);
    for (std::size_t lag = static_cast<std::size_t>(centre / k); lag <= static_cast<std::size_t>(centre * k) + 1; ++lag) {
        const double c = correlation(x, lag);
        if (c > top) { top = c; best = lag; }
    }
    auto refine = [&](std::size_t lag) {
        const double a = correlation(x, lag - 1), b = correlation(x, lag), c = correlation(x, lag + 1);
        const double bend = a - 2.0 * b + c;
        return static_cast<double>(lag) + (bend < 0.0 ? 0.5 * (a - c) / bend : 0.0);
    };
    double period = refine(best);
    for (unsigned n = 2; n <= periods; n *= 2) { // twice as far, twice as fine
        const std::size_t at = static_cast<std::size_t>(period * n + 0.5);
        std::size_t lag = at;
        double c0 = -2.0;
        for (std::size_t q = at - 2; q <= at + 2; ++q) { const double c = correlation(x, q); if (c > c0) { c0 = c; lag = q; } }
        period = refine(lag) / n;
    }
    return kSr / period;
}
double cents(double hz, double reference) { return 1200.0 * std::log2(hz / reference); }

// Loudness contour, one value every 2 ms.
Mono contour(const Mono& x, double smoothHz = 200.0, std::size_t step = 88) {
    Mono e;
    const double c = 1.0 - std::exp(-2.0 * kPi * smoothHz / kSr);
    double y = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        y += (std::fabs(x[i]) - y) * c;
        if (i % step == step - 1) e.push_back(static_cast<float>(y));
    }
    return e;
}
constexpr double kContourRate = kSr / 88.0;

double lastSound(const Mono& x, double floorDb = -50.0) { // seconds
    const double level = std::pow(10.0, floorDb / 20.0);
    for (std::size_t i = x.size(); i-- > 0;) if (std::fabs(x[i]) > level) return static_cast<double>(i) / kSr;
    return 0.0;
}

void checkBounded(const Audio& a, const char* what) {
    bool ok = true;
    for (const Mono* c : {&a.l, &a.r}) for (float v : *c) ok = ok && std::isfinite(v) && std::fabs(v) <= 1.0f;
    if (!ok) std::printf("  out of bounds: %s\n", what);
    ZERO_CHECK(ok);
}

// Random notes, controllers and parameter jumps for a while, then silence.
void torture(SynthEngine* engine, unsigned seed) {
    Rig r(engine);
    std::uint32_t s = seed;
    auto dice = [&] { s = s * 1664525u + 1013904223u; return static_cast<double>(s >> 8) / 16777216.0; };
    for (int step = 0; step < 220; ++step) {
        for (const auto& d : r.e->parameterDescriptors()) if (dice() < 0.12) r.e->setParameter(d.id, static_cast<float>(dice()));
        const int note = static_cast<int>(dice() * 128.0);
        if (dice() < 0.6) r.e->noteOn(note, static_cast<float>(dice()));
        if (dice() < 0.4) r.e->noteOff(note);
        r.wheel(dice());
        r.event(MidiEventType::PitchBend, 0, 0, static_cast<int>(dice() * 16382.0) - 8191);
        r.event(MidiEventType::ChannelPressure, static_cast<int>(dice() * 127.0));
        checkBounded(r.render(0.02), "parameter jumps");
    }
    r.e->reset();
    ZERO_CHECK(peakOf(r.render(0.05).mono()) < 1e-6);
}

bool same(const Audio& a, const Audio& b) { return a.l == b.l && a.r == b.r; }

void checkPanelLimits(SynthEngine& e) {
    std::map<std::string, int> perSection;
    int own = 0;
    for (const auto& d : e.parameterDescriptors()) {
        ZERO_CHECK(d.name.size() <= 10);
        if (d.id >= 21 && d.id <= 24) continue;
        ++own;
        ++perSection[d.group];
    }
    ZERO_CHECK(own <= 60);
    for (const auto& s : perSection) ZERO_CHECK(s.second <= 8);
    ZERO_CHECK(e.info().name.size() <= 14); // 128 pixels at the smallest font
    ZERO_CHECK(e.info().tagline.size() <= 21);
    ZERO_CHECK(e.info().category == EngineCategory::Simulation);
}

// --- valve helpers ---

struct Flow { Mono area; };
Flow blow(const FlapValve::Shape& shape, float pressure, unsigned steps, float kick = 0.02f, float h = 0.1f) {
    FlapValve v;
    v.setShape(shape);
    v.nudge(kick);
    Flow f;
    for (unsigned i = 0; i < steps; ++i) f.area.push_back(v.step(h, pressure));
    return f;
}
double swing(const Mono& x, std::size_t from) {
    float lo = 1e9f, hi = -1e9f;
    for (std::size_t i = from; i < x.size(); ++i) { lo = std::min(lo, x[i]); hi = std::max(hi, x[i]); }
    return hi - lo;
}
std::vector<double> pulses(const Mono& area, std::size_t from) { // peak area of each opening
    std::vector<double> p;
    double top = 0.0;
    for (std::size_t i = from; i < area.size(); ++i) {
        if (area[i] > 0.0f) top = std::max(top, static_cast<double>(area[i]));
        else if (top > 0.0) { p.push_back(top); top = 0.0; }
    }
    return p;
}

// Formants of a shape: peaks of the impulse response spectrum.
std::vector<double> formants(const VocalTract::Pose& pose, float sr) {
    static VocalTract t;
    t.prepare(sr);
    t.pose(pose, 16);
    Mono in(8192, 0.0f), out(8192, 0.0f);
    in[0] = 1.0f;
    t.render(in.data(), nullptr, 0.88f, out.data(), 8192);
    const Spectrum s(out, 8192, sr);
    std::vector<double> f;
    // The Hann window of Spectrum would erase the start of an impulse
    // response, so the peaks are taken from a plain transform.
    std::vector<std::complex<double>> a(out.begin(), out.end());
    fft(a);
    for (std::size_t i = 1; static_cast<double>(i) * s.binHz < 5000.0; ++i) {
        const double y0 = std::abs(a[i - 1]), y1 = std::abs(a[i]), y2 = std::abs(a[i + 1]);
        if (y1 > y0 && y1 >= y2 && static_cast<double>(i) * s.binHz > 150.0)
            f.push_back((static_cast<double>(i) + 0.5 * (y0 - y2) / (y0 - 2.0 * y1 + y2)) * s.binHz);
    }
    return f;
}

// First two formants of the engine itself, from a whisper.
struct Heard { double f1, f2; };
Heard whisper(Settings s, double f1Lo, double f1Hi, double f2Lo, double f2Hi) {
    s.push_back({"BREATH", 1.0});
    s.push_back({"VIBRATO", 0.0});
    s.push_back({"RING", 0.0});
    Rig r = tract(s);
    const Spectrum p(cut(r.note(48, 2.5), 0.3, 2.5), 1024);
    return {p.peakHz(f1Lo, f1Hi), p.peakHz(f2Lo, f2Hi)};
}

using S = TractEngine::Sound;
double id(S s) { return static_cast<double>(static_cast<int>(s)); }
double id(Vowel v) { return static_cast<double>(static_cast<int>(v)); }

} // namespace

// === BROWN: the valve ===========================================================

ZERO_TEST(BrownValve, OscillatesByItselfOnlyAboveTheThresholdPressure) {
    for (const auto& c : {std::pair<float, float>{0.2f, 0.6f}, {0.35f, 0.6f}, {0.2f, 0.9f}}) {
        FlapValve::Shape s;
        s.rest = 0.5f;
        s.damping = c.first;
        s.wave = c.second;
        const double predicted = s.damping * s.rest / (4.0 * s.wave);
        double lo = 0.2 * predicted, hi = 5.0 * predicted;
        for (int i = 0; i < 12; ++i) {
            const double mid = 0.5 * (lo + hi);
            const Flow f = blow(s, static_cast<float>(mid), 30000);
            (swing(f.area, 25000) > 0.02 * s.rest ? hi : lo) = mid;
        }
        std::printf("  damping %.2f wave %.2f: threshold %.4f, theory %.4f\n", s.damping, s.wave, hi, predicted);
        ZERO_CHECK(hi > 0.7 * predicted && hi < 1.5 * predicted);
    }
}

ZERO_TEST(BrownValve, PressedShutItPopsOpenAtThePredictedPressure) {
    FlapValve v;
    FlapValve::Shape s;
    s.rest = -0.4f;
    v.setShape(s);
    for (int i = 0; i < 4000; ++i) v.step(0.1f, 0.0f); // settle
    const double predicted = FlapValve::openingPressure(s.rest);
    double opened = 0.0;
    for (int i = 0; i < 40000 && opened == 0.0; ++i) { // the pressure creeps up
        const double pressure = 2.0 * predicted * i / 40000.0;
        if (v.step(0.1f, static_cast<float>(pressure)) > 0.0f) opened = pressure;
    }
    std::printf("  opens at %.3f, predicted %.3f\n", opened, predicted);
    ZERO_CHECK(opened > 0.9 * predicted && opened < 1.1 * predicted);
    // Once it flaps it keeps going below that pressure: the reason why the
    // end of a long note flutters instead of stopping dead.
    auto flaps = [&](double pressure) {
        double open = 0.0;
        for (int i = 0; i < 8000; ++i) { const double a = v.step(0.1f, static_cast<float>(pressure)); if (i > 4000) open += a; }
        return open > 0.0;
    };
    ZERO_CHECK(flaps(1.3 * predicted));
    ZERO_CHECK(flaps(0.8 * predicted));
    ZERO_CHECK(!flaps(0.1 * predicted));
}

ZERO_TEST(BrownValve, UnequalFlapsFallIntoPeriodDoublingAndChaos) {
    struct Result { double openings, alternation; };
    auto flap = [](float skew, float damping) {
        FlapValve::Shape s;
        s.rest = -0.15f;
        s.skew = skew;
        s.damping = damping;
        const std::vector<double> p = pulses(blow(s, 1.0f, 80000).area, 40000);
        double d = 0.0, m = 1e-9;
        for (std::size_t i = 1; i < p.size(); ++i) { d += std::fabs(p[i] - p[i - 1]); m += p[i]; }
        return Result{static_cast<double>(p.size()), d / m};
    };
    const Result equal = flap(0.0f, 0.2f), unequal = flap(0.6f, 0.2f), loose = flap(0.6f, 0.06f);
    std::printf("  openings: equal %.0f, unequal %.0f; neighbours differ by %.3f, %.3f, loose and unequal %.3f\n", equal.openings,
                unequal.openings, equal.alternation, unequal.alternation, loose.alternation);
    ZERO_CHECK(equal.alternation < 0.04);
    // Every other cycle fails to open: the same flesh sounds an octave lower.
    ZERO_CHECK(unequal.openings > 0.35 * equal.openings && unequal.openings < 0.55 * equal.openings);
    // With little damping no two openings are alike any more.
    ZERO_CHECK(loose.alternation > 0.2);
}

ZERO_TEST(BrownValve, BehavesTheSameAtEveryLoudness) {
    FlapValve::Shape a, b;
    a.rest = -0.2f;
    b.rest = -0.02f;
    const Flow loud = blow(a, 1.0f, 8000, 0.02f), quiet = blow(b, 0.1f, 8000, 0.002f);
    double worst = 0.0;
    for (std::size_t i = 0; i < loud.area.size(); ++i) worst = std::max(worst, std::fabs(loud.area[i] - 10.0 * quiet.area[i]));
    ZERO_CHECK(worst < 0.02);
}

// === BROWN: the engine ==========================================================

ZERO_TEST(Brown, FitsThePanel) { BrownEngine e; checkPanelLimits(e); }

ZERO_TEST(Brown, PlaysInTuneOverTheKeyboard) {
    const Settings base = {{"SAG", 0}, {"WOBBLE", 0}, {"SPUTTER", 0}, {"TRIGGER", 2}};
    double worst = 0.0;
    for (int variant = 0; variant < 3; ++variant) {
        Settings s = base;
        if (variant == 1) s.push_back({"FLAP", 0.5});
        if (variant == 2) s.push_back({"TUBE", 0.7});
        for (int n = 24; n <= 84; n += 12) {
            Rig r = brown(s);
            const double hz = pitchHz(cut(r.note(n, 1.6), 0.6, 1.6), noteHz(n), 1.0, 8);
            worst = std::max(worst, std::fabs(cents(hz, noteHz(n))));
        }
    }
    std::printf("  worst error %.2f cents\n", worst);
    ZERO_CHECK(worst < 6.0);
}

ZERO_TEST(Brown, TheReservoirRunsOut) {
    auto endOf = [](Settings s, float velocity) {
        s.push_back({"SEAT MIX", 0});
        s.push_back({"FINALE", 3});
        Rig r = brown(s);
        return lastSound(r.note(40, 8.0, 0.0, velocity));
    };
    const double one = endOf({{"LENGTH", 1.0}}, 0.8f), three = endOf({{"LENGTH", 3.0}}, 0.8f);
    const double endless = endOf({{"LENGTH", 1.0}, {"TRIGGER", 2}}, 0.8f);
    std::printf("  LENGTH 1 s ends at %.2f s, 3 s at %.2f s, endless at %.2f s\n", one, three, endless);
    ZERO_CHECK_NEAR(one, 1.0, 0.25);
    ZERO_CHECK_NEAR(three, 3.0, 0.6);
    ZERO_CHECK(endless > 7.9);
    BrownEngine e;
    e.initialize(44100, 256);
    e.noteOn(40, 0.8f);
    float l[256], b[256];
    double last = 2.0;
    for (int i = 0; i < 300; ++i) {
        e.process(l, b, 256);
        const double air = e.reservoir();
        ZERO_CHECK(air <= last + 1e-6 && air >= 0.0);
        last = air;
    }
    ZERO_CHECK(last < 0.7);
}

ZERO_TEST(Brown, KeyUpClenchesAndShortTriggersAreOneShots) {
    const Settings dry = {{"SEAT MIX", 0}, {"SAG", 0}, {"SPUTTER", 0}, {"WOBBLE", 0}, {"WETNESS", 0}};
    Rig a = brown(dry);
    const Mono x = a.note(45, 1.0, 1.0);
    const double end = lastSound(x) - 1.0;
    const double held = pitchHz(cut(x, 0.6, 0.95), noteHz(45), 1.0, 2);
    const double gone = pitchHz(cut(x, 1.0 + 0.45 * end, 1.0 + end), noteHz(48), 9.0);
    std::printf("  silent %.0f ms after key up, last pitch %+.0f cents\n", 1000.0 * end, cents(gone, held));
    ZERO_CHECK(end > 0.02 && end < 0.4);
    ZERO_CHECK(cents(gone, held) > 80.0);
    Settings shot = dry;
    shot.push_back({"TRIGGER", 1});
    shot.push_back({"LENGTH", 1.0});
    Rig b = brown(shot);
    const double whole = lastSound(b.note(45, 0.02, 3.0));
    std::printf("  a 20 ms trigger sounds for %.2f s\n", whole);
    ZERO_CHECK(whole > 0.6 && whole < 2.2);
}

ZERO_TEST(Brown, TheLastWordIsASqueakOrAFlutter) {
    auto lastPitch = [](double finale) {
        Rig r = brown({{"LENGTH", 1.0}, {"FINALE", finale}, {"SAG", 0}, {"SPUTTER", 0}, {"WOBBLE", 0}, {"SEAT MIX", 0}, {"WETNESS", 0}, {"LEAK", 0}});
        const Mono x = r.note(45, 3.0);
        const double end = lastSound(x, -45.0);
        return cents(pitchHz(cut(x, end - 0.09, end), noteHz(45), 20.0), noteHz(45));
    };
    const double squeak = lastPitch(1), flutter = lastPitch(2);
    std::printf("  last 90 ms: squeak %+.0f cents, flutter %+.0f cents\n", squeak, flutter);
    ZERO_CHECK(squeak > 300.0);
    ZERO_CHECK(flutter < -100.0);
}

ZERO_TEST(Brown, SputterInterruptsTheFlow) {
    auto gapsPerSecond = [](double amount) {
        Rig r = brown({{"SPUTTER", amount}, {"TRIGGER", 2}, {"SEAT MIX", 0}, {"LEAK", 0}, {"WETNESS", 0}});
        const Mono e = contour(cut(r.note(48, 4.3), 0.3, 4.3), 40.0);
        const float top = *std::max_element(e.begin(), e.end());
        unsigned gaps = 0;
        bool shut = false;
        for (float v : e) {
            if (!shut && v < 0.12f * top) { shut = true; ++gaps; }
            else if (shut && v > 0.3f * top) shut = false;
        }
        return gaps / 4.0;
    };
    const double none = gapsPerSecond(0.0), much = gapsPerSecond(0.8);
    std::printf("  gaps per second: %.2f without, %.2f with sputter\n", none, much);
    ZERO_CHECK(none == 0.0);
    ZERO_CHECK(much >= 2.0 && much <= 20.0);
}

ZERO_TEST(Brown, TheModWheelSqueezesAndTheSlideGlides) {
    Rig r = brown({{"SAG", 0}, {"WOBBLE", 0}, {"SPUTTER", 0}, {"TRIGGER", 2}, {"SQUEEZE", 0}, {"SQZ PITCH", 7}});
    r.e->noteOn(45, 0.8f);
    const double open = pitchHz(cut(r.render(1.0).mono(), 0.5, 1.0), noteHz(45), 1.0, 4);
    r.wheel(1.0);
    const double tight = pitchHz(cut(r.render(1.0).mono(), 0.5, 1.0), noteHz(52), 2.0, 4);
    std::printf("  wheel up: %+.0f cents\n", cents(tight, open));
    ZERO_CHECK_NEAR(cents(tight, open), 700.0, 40.0);

    Rig g = brown({{"SAG", 0}, {"WOBBLE", 0}, {"SPUTTER", 0}, {"TRIGGER", 2}, {"PLAY", 2}, {"GLIDE", 0.4}});
    g.e->noteOn(41, 0.8f);
    g.render(0.8);
    g.e->noteOn(53, 0.8f);
    const Mono x = g.render(1.6).mono();
    const double early = cents(pitchHz(cut(x, 0.06, 0.12), noteHz(47), 8.0), noteHz(41));
    const double late = cents(pitchHz(cut(x, 1.2, 1.6), noteHz(53), 1.0, 4), noteHz(41));
    std::printf("  slide of an octave: %.0f cents after 90 ms, %.0f at the end\n", early, late);
    ZERO_CHECK(early > 150.0 && early < 1000.0);
    ZERO_CHECK_NEAR(late, 1200.0, 12.0);
}

ZERO_TEST(Brown, FlapRoughensTheTone) {
    // Subharmonics: energy halfway between the harmonics.
    auto between = [](double flap) {
        Rig r = brown({{"FLAP", flap}, {"SAG", 0}, {"WOBBLE", 0}, {"SPUTTER", 0}, {"TRIGGER", 2}, {"SEAT MIX", 0}, {"LEAK", 0}, {"WETNESS", 0}});
        const Spectrum p(cut(r.note(57, 2.4), 0.4, 2.4), 16384);
        double on = 0.0, off = 0.0;
        for (int h = 1; h <= 10; ++h) { on += p.at(220.0 * h); off += p.at(220.0 * (h - 0.5)); }
        return 10.0 * std::log10(off / on);
    };
    const double tame = between(0.0), wild = between(0.85);
    std::printf("  half harmonics %.1f dB tame, %.1f dB wild\n", tame, wild);
    ZERO_CHECK(tame < -30.0);
    ZERO_CHECK(wild > tame + 15.0);
}

ZERO_TEST(Brown, BubblesRingAtTheirMinnaertFrequency) {
    // Radius times frequency is 3.26 m/s for an air bubble in water.
    auto wet = [](double mm) {
        const Settings s = {{"BUBBLES", mm}, {"SAG", 0}, {"WOBBLE", 0}, {"SPUTTER", 0}, {"TRIGGER", 2}, {"SEAT MIX", 0}, {"LEAK", 0}, {"CHEEKS", 0.8}, {"FLESH", 0.9}};
        Settings a = s, b = s;
        a.push_back({"WETNESS", 1.0});
        b.push_back({"WETNESS", 0.0});
        Rig ra = brown(a), rb = brown(b);
        const Spectrum p(cut(ra.note(33, 3.0), 0.4, 3.0), 2048), q(cut(rb.note(33, 3.0), 0.4, 3.0), 2048);
        std::vector<double> gain; // dB in the bands of two bubble sizes
        for (double hz : {3260.0 / 1.5, 3260.0 / 7.0}) gain.push_back(10.0 * std::log10(p.band(hz * 0.75, hz * 1.4) / q.band(hz * 0.75, hz * 1.4)));
        return gain;
    };
    const auto small = wet(1.5), large = wet(7.0);
    std::printf("  1.5 mm: %+.1f dB at 2.2 kHz, 7 mm: %+.1f dB there\n", small[0], large[0]);
    ZERO_CHECK(small[0] > 6.0);
    ZERO_CHECK(small[0] > large[0] + 4.0);
}

ZERO_TEST(Brown, SeatsHaveTheirOwnResonancesAndTails) {
    auto play = [](double seat) {
        Rig r = brown({{"SEAT", seat}, {"SEAT MIX", 1.0}, {"FINALE", 3}, {"LEAK", 0.6}, {"LEAK TONE", 1500}});
        return r.note(40, 1.0, 2.5, 1.0f);
    };
    const Mono dry = play(0), bin = play(5), sofa = play(2), church = play(6);
    const Spectrum d(cut(dry, 0.1, 1.0), 4096), b(cut(bin, 0.1, 1.0), 4096), s(cut(sofa, 0.1, 1.0), 4096);
    unsigned ringing = 0;
    for (unsigned i = 0; i < 6; ++i) {
        const double hz = dsp::SeatRoom::modeHz(dsp::Seat::Bin, i);
        auto prominence = [hz](const Spectrum& x) { return x.at(hz) / (0.5 * (x.at(hz * 0.9) + x.at(hz * 1.1))); };
        if (prominence(b) > 2.5 * prominence(d)) ++ringing;
    }
    std::printf("  bin rings at %u of 6 modes; sofa top %.1f dB below dry\n", ringing, 10.0 * std::log10(d.band(3000, 9000) / s.band(3000, 9000)));
    ZERO_CHECK(ringing >= 4);
    ZERO_CHECK(10.0 * std::log10(d.band(3000, 9000) / s.band(3000, 9000)) > 8.0);
    const double tailDry = rmsDb(cut(dry, 1.8, 2.0)), tailChurch = rmsDb(cut(church, 1.8, 2.0));
    std::printf("  0.8 s later: dry %.0f dB, church %.0f dB\n", tailDry, tailChurch);
    ZERO_CHECK(tailDry < -80.0 && tailChurch > -60.0);
}

ZERO_TEST(Brown, VelocityIsPressureAndNoTwoNotesAreAlike) {
    Rig r = brown({{"VELOCITY", 1.0}});
    const Mono soft = r.note(45, 0.5, 1.0, 0.3f);
    const Mono one = r.note(45, 0.5, 1.0, 1.0f), two = r.note(45, 0.5, 1.0, 1.0f);
    ZERO_CHECK(rmsDb(cut(one, 0.05, 0.45)) > rmsDb(cut(soft, 0.05, 0.45)) + 4.0);
    double diff = 0.0, sum = 1e-20;
    for (std::size_t i = 0; i < one.size(); ++i) { diff += std::pow(one[i] - two[i], 2.0); sum += std::pow(one[i], 2.0); }
    ZERO_CHECK(diff / sum > 0.01);
}

ZERO_TEST(Brown, RendersRepeatAndIgnoreTheBlockSize) {
    Rig r = brown({{"SPUTTER", 0.6}, {"FLAP", 0.6}, {"WETNESS", 0.7}, {"SEAT", 3}, {"SEAT MIX", 0.7}, {"TUBE", 0.5}});
    std::vector<Audio> a;
    for (unsigned block : {256u, 256u, 37u, 1u}) {
        r.e->reset();
        r.e->noteOn(36, 0.9f);
        r.e->noteOn(43, 0.7f);
        a.push_back(r.render(0.6, block));
    }
    ZERO_CHECK(same(a[0], a[1]));
    ZERO_CHECK(same(a[0], a[2]));
    ZERO_CHECK(same(a[0], a[3]));
}

ZERO_TEST(Brown, AnyParameterJumpStaysBounded) { for (unsigned s : {1u, 77u, 4242u}) torture(new BrownEngine, s); }

// === TRACT: the tube ============================================================

ZERO_TEST(TractTube, VowelsHaveTheFormantsOfPublishedAverages) {
    // Average adult male formants. A I U EH AE ER: Peterson and Barney 1952;
    // E O: Hillenbrand et al. 1995. UH is the neutral tube (quarter waves).
    struct Row { Vowel v; const char* name; double f[3]; };
    const Row rows[] = {{Vowel::A, "A", {730, 1090, 2440}}, {Vowel::E, "E", {476, 2089, 2691}}, {Vowel::I, "I", {270, 2290, 3010}},
                        {Vowel::O, "O", {497, 910, 2459}}, {Vowel::U, "U", {300, 870, 2240}}, {Vowel::EH, "EH", {530, 1840, 2480}},
                        {Vowel::AE, "AE", {660, 1720, 2410}}, {Vowel::ER, "ER", {490, 1350, 1690}}, {Vowel::UH, "UH", {500, 1500, 2500}}};
    for (float sr : {44100.0f, 48000.0f})
        for (const Row& r : rows) {
            VocalTract::Pose p;
            p.logArea = dsp::VowelShapes::logArea(r.v);
            const std::vector<double> f = formants(p, sr);
            ZERO_CHECK(f.size() >= 3);
            for (unsigned i = 0; i < 3 && i < f.size(); ++i) {
                const double off = f[i] / r.f[i] - 1.0;
                if (std::fabs(off) > 0.05) std::printf("  %s F%u %.0f Hz, published %.0f\n", r.name, i + 1, f[i], r.f[i]);
                ZERO_CHECK(std::fabs(off) < 0.05);
            }
        }
}

ZERO_TEST(TractTube, TheFastKernelMatchesThePlainOne) {
    // Only different code on ARM; there it must give the same bits.
    std::uint32_t s = 1;
    auto dice = [&] { s = s * 1664525u + 1013904223u; return static_cast<float>(static_cast<std::int32_t>(s)) * (1.0f / 2147483648.0f); };
    for (unsigned round = 0; round < 200; ++round) {
        std::vector<float> r(96), l(96), k(88);
        for (auto* v : {&r, &l, &k}) for (float& x : *v) x = dice();
        std::vector<float> r2 = r, l2 = l;
        const unsigned groups = 1u + round % 11u;
        dsp::waveJoints(r.data() + round % 5u, l.data() + round % 7u, k.data(), groups, 0.98f);
        dsp::waveJointsPlain(r2.data() + round % 5u, l2.data() + round % 7u, k.data(), groups, 0.98f);
        ZERO_CHECK(r == r2 && l == l2);
    }
}

ZERO_TEST(TractTube, NothingComesBackLouderThanItWent) {
    // Whatever shape the tube jumps to, its energy dies away by itself.
    VocalTract t;
    t.prepare(44100.0f);
    std::uint32_t s = 5;
    auto dice = [&] { s = s * 1664525u + 1013904223u; return static_cast<float>(s >> 8) / 16777216.0f; };
    Mono silence(64, 0.0f), kick(64, 0.0f), out;
    kick[0] = 1.0f;
    double worst = 0.0;
    for (int i = 0; i < 3000; ++i) {
        VocalTract::Pose p;
        p.logArea = dsp::VowelShapes::logArea(static_cast<Vowel>(static_cast<unsigned>(dice() * 10.0f) % 10u));
        p.length = 6.0f + 22.0f * dice();
        p.velum = dice() < 0.5f ? 0.0f : dice();
        p.gap = dice() < 0.5f ? VocalTract::kOpen : 3.0f * dice();
        p.place = dice();
        p.lips = 4.0f * dice() - 2.0f;
        if (i < 2500) t.pose(p, 64);
        else t.hold();
        out.assign(64, 0.0f);
        t.render(i < 2500 && i % 10 == 0 ? kick.data() : silence.data(), nullptr, 0.93f, out.data(), 64);
        worst = std::max(worst, peakOf(out));
    }
    ZERO_CHECK(worst < 60.0);
    ZERO_CHECK(peakOf(out) < 1e-4);
}

ZERO_TEST(TractTube, SmallerHeadsHaveHigherFormants) {
    VocalTract::Pose p;
    p.logArea = dsp::VowelShapes::logArea(Vowel::A);
    const auto man = formants(p, 44100.0f);
    p.length = 14.0f; // about a woman's
    const auto woman = formants(p, 44100.0f);
    for (unsigned i = 0; i < 3; ++i) ZERO_CHECK_NEAR(woman[i] / man[i], 17.5 / 14.0, 0.05);
}

ZERO_TEST(TractTube, LipsLowerEveryFormantAndTheNoseMurmurs) {
    VocalTract::Pose p;
    p.logArea = dsp::VowelShapes::logArea(Vowel::UH);
    const auto open = formants(p, 44100.0f);
    p.lips = -2.0f;
    const auto round = formants(p, 44100.0f);
    ZERO_CHECK(round[0] < 0.95 * open[0] && round[1] < 0.95 * open[1]);
    // Lips shut, nose open: the hum of an "m" sits around 250..350 Hz.
    p.lips = 0.0f;
    p.gap = 0.0f;
    p.place = 1.0f;
    p.velum = 0.9f;
    const auto hum = formants(p, 44100.0f);
    std::printf("  murmur at %.0f Hz\n", hum[0]);
    ZERO_CHECK(hum[0] > 200.0 && hum[0] < 380.0);
}

// === TRACT: the engine ==========================================================

ZERO_TEST(Tract, FitsThePanel) { TractEngine e; checkPanelLimits(e); }

ZERO_TEST(Tract, SingsInTuneWhateverTheThroat) {
    double worst = 0.0;
    for (double size : {9.0, 17.0, 27.0})
        for (int n : {33, 45, 57, 69, 81}) {
            Rig r = tract({{"SIZE", size}, {"VIBRATO", 0}, {"ROUGH", 0}, {"SCOOP", 0}, {"BREATH", 0}});
            const double c = cents(pitchHz(cut(r.note(n, 1.5), 0.5, 1.5), noteHz(n), 1.0, 8), noteHz(n));
            worst = std::max(worst, std::fabs(c));
        }
    std::printf("  worst error %.2f cents\n", worst);
    ZERO_CHECK(worst < 5.0);
}

ZERO_TEST(Tract, TheEngineSpeaksTheVowelsItNames) {
    const Settings size = {{"SIZE", 17.5}, {"KEY SIZE", 0}};
    auto say = [&](Vowel v, double a, double b, double c, double d) {
        Settings s = size;
        s.push_back({"VOWEL 1", id(v)});
        return whisper(s, a, b, c, d);
    };
    const Heard a = say(Vowel::A, 500, 900, 950, 1400), i = say(Vowel::I, 150, 500, 1800, 2700), u = say(Vowel::U, 150, 500, 650, 1200);
    std::printf("  A %.0f/%.0f  I %.0f/%.0f  U %.0f/%.0f\n", a.f1, a.f2, i.f1, i.f2, u.f1, u.f2);
    ZERO_CHECK_NEAR(a.f1, 730, 90);
    ZERO_CHECK_NEAR(a.f2, 1090, 130);
    ZERO_CHECK_NEAR(i.f1, 270, 90);
    ZERO_CHECK_NEAR(i.f2, 2290, 180);
    ZERO_CHECK_NEAR(u.f1, 300, 90);
    ZERO_CHECK_NEAR(u.f2, 870, 130);
}

ZERO_TEST(Tract, TongueHeightAndMorphMoveTheFormants) {
    const Settings base = {{"SIZE", 17.5}, {"KEY SIZE", 0}, {"VOWEL 1", id(Vowel::UH)}, {"VOWEL 2", id(Vowel::I)}};
    auto with = [&](const char* name, double x) { Settings s = base; s.push_back({name, x}); return whisper(s, 200, 1000, 1000, 2700); };
    const Heard back = with("TONGUE", -0.8), front = with("TONGUE", 0.8), low = with("HEIGHT", -0.8), high = with("HEIGHT", 0.8);
    std::printf("  F2 %.0f back, %.0f front; F1 %.0f low, %.0f high\n", back.f2, front.f2, low.f1, high.f1);
    ZERO_CHECK(front.f2 > 1.15 * back.f2);
    ZERO_CHECK(low.f1 > 1.15 * high.f1);
    const Heard here = with("MORPH", 0.0), there = with("MORPH", 1.0);
    ZERO_CHECK_NEAR(here.f1, 500, 90);
    ZERO_CHECK_NEAR(there.f1, 270, 90);
    ZERO_CHECK_NEAR(there.f2, 2290, 180);
}

ZERO_TEST(Tract, VibratoHasItsRateAndDepth) {
    Rig r = tract({{"VIBRATO", 80}, {"VIB RATE", 6}, {"VIB DELAY", 0}, {"ROUGH", 0}, {"SCOOP", 0}});
    const Mono x = r.note(57, 3.0);
    std::vector<double> track;
    for (double t = 1.0; t < 2.9; t += 0.01) track.push_back(cents(pitchHz(cut(x, t, t + 0.025), noteHz(57), 2.0), noteHz(57)));
    double lo = 1e9, hi = -1e9;
    unsigned turns = 0;
    for (std::size_t i = 0; i < track.size(); ++i) {
        lo = std::min(lo, track[i]);
        hi = std::max(hi, track[i]);
        if (i > 0 && track[i - 1] < 0.0 && track[i] >= 0.0) ++turns;
    }
    std::printf("  %.1f turns per second, %.0f..%+.0f cents\n", turns / 1.9, lo, hi);
    ZERO_CHECK_NEAR(turns / 1.9, 6.0, 0.8);
    ZERO_CHECK_NEAR(hi - lo, 160.0, 35.0);
}

ZERO_TEST(Tract, ConsonantsHaveTheirOwnNoise) {
    auto onset = [](S s) {
        Rig r = tract({{"ONSET", id(s)}, {"CONS TIME", 2}, {"SCOOP", 0}, {"VIBRATO", 0}});
        return r.note(48, 1.4);
    };
    // Published: /s/ of a man peaks at 4..8 kHz and more, /sh/ at 2.5..4 kHz.
    const Spectrum s(cut(onset(S::S), 0.05, 0.2), 1024), sh(cut(onset(S::SH), 0.05, 0.2), 1024);
    std::printf("  s: centroid %.0f Hz; sh: peak %.0f Hz\n", s.centroid(), sh.peakHz(500, 12000));
    ZERO_CHECK(s.centroid() > 5000.0 && s.share(4000, 14000) > 0.6);
    ZERO_CHECK(sh.peakHz(500, 12000) > 2000.0 && sh.peakHz(500, 12000) < 4200.0);
    ZERO_CHECK(sh.share(2000, 4500) > 2.0 * s.share(2000, 4500));
    // An "m" hums through the nose: low, and weaker than the vowel it opens into.
    const Mono m = onset(S::M);
    const Spectrum hum(cut(m, 0.05, 0.16), 2048);
    ZERO_CHECK(hum.share(0, 700) > 0.6);
    ZERO_CHECK(rmsDb(cut(m, 0.8, 1.2)) > rmsDb(cut(m, 0.05, 0.16)) + 3.0);
    // A rolled r: the tongue taps about 26 times a second (13 at half speed).
    const Mono e = contour(cut(onset(S::RR), 0.0, 0.38), 25.0);
    unsigned taps = 0;
    double mean = 0.0;
    for (float v : e) mean += v / static_cast<double>(e.size());
    bool shut = true;
    for (float v : e) {
        if (shut && v > 1.15 * mean) { shut = false; ++taps; }
        else if (!shut && v < 0.85 * mean) shut = true;
    }
    std::printf("  rr: %.1f taps per second at normal speed\n", 2.0 * taps / 0.38);
    ZERO_CHECK(taps >= 3 && taps <= 6);
}

ZERO_TEST(Tract, PlosivesShutAndBurst) {
    Rig r = tract({{"ENDING", id(S::T)}, {"VIBRATO", 0}});
    const Mono x = r.note(48, 0.6, 0.6);
    const Mono e = contour(x);
    auto level = [&](double from, double to) { // loudest value in between, dB
        float top = 1e-9f;
        for (std::size_t i = static_cast<std::size_t>(from * kContourRate); i < static_cast<std::size_t>(to * kContourRate); ++i) top = std::max(top, e[i]);
        return 20.0 * std::log10(top);
    };
    const double vowel = level(0.3, 0.6), closure = level(0.675, 0.70), burst = level(0.70, 0.76);
    std::printf("  final t: vowel %.0f dB, closure %.0f dB, burst %.0f dB\n", vowel, closure, burst);
    ZERO_CHECK(closure < vowel - 18.0);
    ZERO_CHECK(burst > closure + 10.0);
    ZERO_CHECK(rmsDb(cut(x, 1.05, 1.2)) < -70.0);
    ZERO_CHECK(r.e->activeVoiceCount() == 0);
}

ZERO_TEST(Tract, SolfegeKeysSingTheirName) {
    // Only so(l) and si start with a hiss, fa with a weaker one; do re mi la do not.
    std::map<std::string, double> top;
    const std::pair<const char*, int> scale[] = {{"do", 60}, {"re", 62}, {"mi", 64}, {"fa", 65}, {"sol", 67}, {"la", 69}, {"si", 71}};
    for (const auto& k : scale) {
        Rig r = tract({{"PHRASE", 2}, {"SCOOP", 0}});
        const Spectrum p(cut(r.note(k.second, 0.4), 0.01, 0.1), 1024);
        top[k.first] = 10.0 * std::log10(p.share(4500, 16000));
    }
    std::printf("  hiss dB: do %.0f re %.0f mi %.0f fa %.0f sol %.0f la %.0f si %.0f\n", top["do"], top["re"], top["mi"], top["fa"], top["sol"], top["la"], top["si"]);
    for (const char* quiet : {"do", "re", "mi", "la"})
        for (const char* hissing : {"sol", "si"}) ZERO_CHECK(top[hissing] > top[quiet] + 8.0);
}

ZERO_TEST(Tract, FalseFoldsGrowlAndSingAnOctaveBelow) {
    auto sing = [](const char* name, double x) {
        Rig r = tract({{name, x}, {"VIBRATO", 0}, {"SCOOP", 0}, {"TENSION", 0.7}});
        return cut(r.note(57, 1.6), 0.4, 1.6);
    };
    const Spectrum clean(sing("SUBTONE", 0), 8192), monk(sing("SUBTONE", 1), 8192);
    auto below = [](const Spectrum& p) { return 10.0 * std::log10((p.at(110) + p.at(330) + p.at(550) + p.at(770)) / (p.at(220) + p.at(440) + p.at(660))); };
    std::printf("  octave below: %.0f dB clean, %.0f dB with SUBTONE\n", below(clean), below(monk));
    ZERO_CHECK(below(clean) < -28.0);
    ZERO_CHECK(below(monk) > -8.0);
    // Roughness is heard where the loudness flutters 30 to 150 times a second.
    auto flutter = [](const Mono& x) {
        Mono e = contour(x, 220.0, 16);
        double mean = 0.0;
        for (float v : e) mean += v / static_cast<double>(e.size());
        for (float& v : e) v = static_cast<float>(v / mean - 1.0);
        const Spectrum p(e, 2048, kSr / 16.0);
        return std::sqrt(p.band(30, 150)) / 2048.0;
    };
    const double calm = flutter(sing("GROWL", 0)), growl = flutter(sing("GROWL", 0.9)), scream = flutter(sing("ROUGH", 0.9));
    std::printf("  flutter 30..150 Hz: clean %.3f, growl %.3f, rough %.3f\n", calm, growl, scream);
    ZERO_CHECK(growl > 4.0 * calm);
    ZERO_CHECK(scream > 3.0 * calm);
}

ZERO_TEST(Tract, OvertoneSingingPicksOneHarmonic) {
    for (int h : {6, 9, 12}) {
        Rig r = tract({{"OVERTONE", 1}, {"HARMONIC", static_cast<double>(h)}, {"VOWEL 1", id(Vowel::U)}, {"VIBRATO", 0}, {"SCOOP", 0}, {"TENSION", 0.8}, {"ROUGH", 0}});
        const Spectrum p(cut(r.note(45, 1.5), 0.4, 1.5), 16384);
        const double lead = 10.0 * std::log10(p.at(110.0 * h) / std::max(p.at(110.0 * (h - 1)), p.at(110.0 * (h + 1))));
        std::printf("  harmonic %d stands out by %.0f dB\n", h, lead);
        ZERO_CHECK(lead > 9.0);
    }
}

ZERO_TEST(Tract, FryPairsItsPulses) {
    Rig r = tract({{"FRY", 0.8}, {"ROUGH", 0}, {"VIBRATO", 0}, {"SCOOP", 0}});
    const Mono x = r.note(40, 2.0);
    const double period = kSr / noteHz(40);
    double one = 0.0, two = 0.0; // best likeness about one and about two cycles away
    for (double t = 0.4; t < 1.85; t += 0.1) {
        const Mono w = cut(x, t, t + 0.12);
        double a = -1.0, b = -1.0;
        for (double k = 0.9; k <= 1.1; k += 0.004) {
            a = std::max(a, correlation(w, static_cast<std::size_t>(period * k)));
            b = std::max(b, correlation(w, static_cast<std::size_t>(2.0 * period * k)));
        }
        one += a / 15.0;
        two += b / 15.0;
    }
    std::printf("  likeness: next cycle %.2f, the one after %.2f\n", one, two);
    ZERO_CHECK(two > one + 0.15);
}

ZERO_TEST(Tract, BeatboxKeysAreDrums) {
    auto hit = [](int key) {
        Rig r = tract({{"MODE", 4}});
        return r.note(key, 0.1, 0.9);
    };
    const Mono kick = hit(36), snare = hit(38), hat = hit(42), open = hit(46);
    const Spectrum k(kick, 4096), s(snare, 4096), h(cut(hat, 0.0, 0.1), 2048);
    std::printf("  kick below 200 Hz %.2f, snare noise %.2f, hat above 5 kHz %.2f; hats last %.0f and %.0f ms\n", k.share(20, 200),
                s.share(1500, 12000), h.share(5000, 22050), 1000 * lastSound(hat, -40), 1000 * lastSound(open, -40));
    ZERO_CHECK(k.share(20, 200) > 0.6);
    ZERO_CHECK(s.share(1500, 12000) > 0.5 && s.share(100, 400) > 0.03);
    ZERO_CHECK(h.share(5000, 22050) > 0.6);
    ZERO_CHECK(lastSound(open, -40) > 3.0 * lastSound(hat, -40));
    ZERO_CHECK(peakOf(kick) > 0.4 && peakOf(snare) > 0.4 && peakOf(hat) > 0.2);
}

ZERO_TEST(Tract, VowelsAndKeysAreEvenlyLoudButVelocityIsNot) {
    double lo = 0.0, hi = -200.0;
    for (int v = 0; v < 10; ++v)
        for (int n : {40, 47, 54, 61, 68, 75}) {
            Rig r = tract({{"VOWEL 1", static_cast<double>(v)}, {"VIBRATO", 0}});
            const double db = rmsDb(cut(r.note(n, 1.0), 0.5, 1.0));
            lo = std::min(lo, db);
            hi = std::max(hi, db);
        }
    std::printf("  60 vowels and keys between %.1f and %.1f dB\n", lo, hi);
    ZERO_CHECK(hi - lo < 8.0 && hi < -11.0 && lo > -22.0);
    Rig a = tract({{"VELOCITY", 1}}), b = tract({{"VELOCITY", 1}});
    ZERO_CHECK(rmsDb(cut(a.note(57, 1.0, 0.0, 1.0f), 0.5, 1.0)) > rmsDb(cut(b.note(57, 1.0, 0.0, 0.4f), 0.5, 1.0)) + 6.0);
}

ZERO_TEST(Tract, PolyphonyFollowsThePriceOfThePatch) {
    auto voices = [](const Settings& s) {
        Rig r = tract(s);
        for (int i = 0; i < 6; ++i) r.e->noteOn(48 + 3 * i, 0.8f);
        r.render(1.0);
        return r.e->activeVoiceCount();
    };
    ZERO_CHECK(voices({}) == 6);
    ZERO_CHECK(voices({{"MODE", 1}}) == 6);
    const unsigned moving = voices({{"MODE", 2}, {"LFO AMT", 1}});
    const unsigned everything = voices({{"MODE", 2}, {"LFO AMT", 1}, {"NASAL", 1}, {"OVERTONE", 1}, {"SIZE", 28}, {"PHRASE", 5}});
    std::printf("  moving choir %u voices, everything on %u\n", moving, everything);
    ZERO_CHECK(moving >= 4 && moving < 6);
    ZERO_CHECK(everything == 2);
}

ZERO_TEST(Tract, TheChoirIsWideAndBeats) {
    auto width = [](double mode) {
        Rig r = tract({{"MODE", mode}, {"WIDTH", 1}, {"ENSEMBLE", 0.8}});
        r.e->noteOn(57, 0.8f);
        const Audio a = r.render(2.0);
        double lr = 0, ll = 1e-20, rr = 1e-20;
        for (std::size_t i = 22050; i < a.l.size(); ++i) { lr += a.l[i] * a.r[i]; ll += a.l[i] * a.l[i]; rr += a.r[i] * a.r[i]; }
        return lr / std::sqrt(ll * rr);
    };
    const double solo = width(0), choir = width(2);
    std::printf("  left/right correlation: solo %.2f, choir %.2f\n", solo, choir);
    ZERO_CHECK(solo > 0.98 && choir < 0.8);
}

ZERO_TEST(Tract, TheRobotIsMonotone) {
    Rig r = tract({{"MODE", 3}, {"VIBRATO", 200}, {"SCOOP", 0}});
    r.event(MidiEventType::PitchBend, 0, 0, 2000); // less than half a semitone: ignored
    const Mono x = r.note(48, 1.5);
    for (double t : {0.4, 0.7, 1.0, 1.3}) ZERO_CHECK(std::fabs(cents(pitchHz(cut(x, t, t + 0.15), noteHz(48), 1.0, 4), noteHz(48))) < 4.0);
}

ZERO_TEST(Tract, FirstNoteAfterChoosingMonoIsHeld) {
    // The play mode must be in place before the note, not one tick later.
    for (int engine = 0; engine < 2; ++engine) {
        Rig r = engine == 0 ? tract() : brown({{"TRIGGER", 2}, {"SPUTTER", 0}});
        r.set("PLAY", 1);
        r.e->noteOn(48, 0.8f);
        const Mono x = r.render(1.0).mono();
        ZERO_CHECK(rmsDb(cut(x, 0.7, 1.0)) > -30.0);
        r.e->noteOn(55, 0.8f);
        r.render(0.3);
        ZERO_CHECK(r.e->activeVoiceCount() == 1);
    }
}

ZERO_TEST(Tract, RendersRepeatAndIgnoreTheBlockSize) {
    const Settings patches[] = {{{"PHRASE", 8}, {"ROUGH", 0.5}, {"BREATH", 0.4}, {"NASAL", 0.3}, {"LFO AMT", 0.8}},
                                {{"MODE", 2}, {"OVERTONE", 0.5}, {"ONSET", 17}, {"ENDING", 13}},
                                {{"MODE", 3}, {"OVERTONE", 0.5}, {"LFO AMT", 1}, {"LFO RATE", 5}},
                                {{"MODE", 4}}};
    for (const Settings& s : patches) {
        Rig r = tract(s);
        std::vector<Audio> a;
        for (unsigned block : {256u, 256u, 37u, 1u}) {
            r.e->reset();
            r.e->noteOn(48, 0.9f);
            r.e->noteOn(54, 0.7f);
            a.push_back(r.render(0.4, block));
            r.e->noteOff(48);
            const Audio b = r.render(0.3, block);
            a.back().l.insert(a.back().l.end(), b.l.begin(), b.l.end());
            a.back().r.insert(a.back().r.end(), b.r.begin(), b.r.end());
        }
        ZERO_CHECK(same(a[0], a[1]));
        // Blocks of other sizes move the key-up by some samples: compare up to it.
        for (unsigned i : {2u, 3u}) ZERO_CHECK(std::equal(a[0].l.begin(), a[0].l.begin() + 17000, a[i].l.begin()));
    }
}

ZERO_TEST(Tract, AnyParameterJumpStaysBounded) { for (unsigned s : {1u, 77u, 4242u}) torture(new TractEngine, s); }
