// ZERO-OS — character tests for the machine simulators MOTOR and ROTOR. What
// makes a machine recognisable can be measured: firing rate, crank angles,
// limiter rhythm, spool-up, gear steps, blade rate, axle pattern, whistle
// chord, inverter steps, Doppler ratio. All of it is checked on rendered audio
// or against the engines' own instruments (rpm, gear, spin).
#include "dsp/machine_dsp.h"
#include "engines/motor_engine.h"
#include "engines/rotor_engine.h"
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
Settings operator+(Settings a, const Settings& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

struct Audio {
    std::vector<float> l, r;
    std::vector<float> mono() const {
        std::vector<float> m(l.size());
        for (std::size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (l[i] + r[i]);
        return m;
    }
    void append(const Audio& o) { l.insert(l.end(), o.l.begin(), o.l.end()); r.insert(r.end(), o.r.begin(), o.r.end()); }
};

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
    void midi(MidiEventType type, int a, int b) {
        MidiEvent m;
        m.type = type;
        m.data1 = static_cast<std::uint8_t>(a);
        m.data2 = static_cast<std::uint8_t>(b);
        e.handleEvent(m);
    }
    void wheel(double x) { midi(MidiEventType::ControlChange, 1, static_cast<int>(127 * x)); }
    Audio render(double seconds, unsigned block = 64) {
        Audio a;
        std::vector<float> l(block), r(block);
        for (int left = static_cast<int>(std::lround(seconds * kSr)); left > 0; left -= static_cast<int>(block)) {
            const unsigned n = std::min<unsigned>(block, static_cast<unsigned>(left));
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e.process(l.data(), r.data(), n);
            a.l.insert(a.l.end(), l.begin(), l.begin() + n);
            a.r.insert(a.r.end(), r.begin(), r.begin() + n);
        }
        return a;
    }
    Audio note(int n, double seconds, float velocity = 1.0f) { e.noteOn(n, velocity); return render(seconds); }
};
using M = Rig<MotorEngine>;
using R = Rig<RotorEngine>;

constexpr int kTypes = static_cast<int>(MotorType::Count);
// An ideal, clean engine: only the exhaust, every cycle alike.
const Settings kClean = {{"CHAOS", 0}, {"LUMP", 0}, {"TURBULENC", 0}, {"INTAKE", 0}, {"VALVES", 0}, {"KNOCK", 0}, {"POPS", 0}, {"RUMBLE", 0}, {"GRIT", 0}, {"GLUE", 0}};
const Settings kTuned = {{"KEYS", 0}, {"NOTE OFF", 0}, {"VELOCITY", 0}};

double noteHz(double n) { return 440.0 * std::pow(2.0, (n - 69.0) / 12.0); }
double db(double x) { return 20.0 * std::log10(std::max(x, 1e-9)); }
double cents(double hz, double ref) { return 1200.0 * std::log2(hz / ref); }

double tone(const std::vector<float>& x, double hz, double from, double seconds) {
    const std::size_t a = static_cast<std::size_t>(from * kSr), count = static_cast<std::size_t>(seconds * kSr);
    double re = 0.0, im = 0.0, sum = 0.0;
    for (std::size_t i = 0; i < count && a + i < x.size(); ++i) {
        const double w = 0.42 - 0.5 * std::cos(2.0 * M_PI * i / count) + 0.08 * std::cos(4.0 * M_PI * i / count);
        re += w * x[a + i] * std::cos(2.0 * M_PI * hz * i / kSr);
        im += w * x[a + i] * std::sin(2.0 * M_PI * hz * i / kSr);
        sum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / sum;
}
// Strongest tone within +-range cents of a guess.
double peakHz(const std::vector<float>& x, double guess, double range, double from, double seconds) {
    double best = guess, level = 0.0;
    for (double step : {6.0, 1.0, 0.25}) {
        const double centre = best, span = step == 6.0 ? range : step * 8.0;
        for (double c = -span; c <= span; c += step) {
            const double f = centre * std::pow(2.0, c / 1200.0), a = tone(x, f, from, seconds);
            if (a > level) { level = a; best = f; }
        }
    }
    return best;
}
double rms(const std::vector<float>& x, double from, double to) {
    const std::size_t a = static_cast<std::size_t>(from * kSr), b = std::min(x.size(), static_cast<std::size_t>(to * kSr));
    double s = 0.0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return b > a ? std::sqrt(s / static_cast<double>(b - a)) : 0.0;
}
// RMS frequency (Hz): amplitude-free brightness.
double brightness(const std::vector<float>& x, double from, double to) {
    double d = 0.0, s = 0.0;
    for (std::size_t i = static_cast<std::size_t>(from * kSr) + 1; i < std::min(x.size(), static_cast<std::size_t>(to * kSr)); ++i) {
        d += (x[i] - x[i - 1]) * (x[i] - x[i - 1]);
        s += static_cast<double>(x[i]) * x[i];
    }
    return std::sqrt(d / std::max(s, 1e-12)) * kSr / (2.0 * M_PI);
}
// Energy above `hz` (two one-pole high-passes), as RMS.
double highBand(const std::vector<float>& x, double hz, double from, double to) {
    std::vector<float> y(x.size());
    const double a = 1.0 - std::exp(-2.0 * M_PI * hz / kSr);
    double z1 = 0.0, z2 = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) { z1 += (x[i] - z1) * a; const double u = x[i] - z1; z2 += (u - z2) * a; y[i] = static_cast<float>(u - z2); }
    return rms(y, from, to);
}
// Times (s) where the signal jumps up: sharp pulse fronts, at least `gap` apart.
std::vector<double> fronts(const std::vector<float>& x, double from, double to, double gap, double part = 0.5) {
    std::vector<double> t;
    const std::size_t a = static_cast<std::size_t>(from * kSr) + 8, b = std::min(x.size(), static_cast<std::size_t>(to * kSr));
    float top = 0.0f;
    const auto rise = [&](std::size_t i) { return x[i] - x[i - 8]; };
    for (std::size_t i = a; i < b; ++i) top = std::max(top, rise(i));
    for (std::size_t i = a + 1; i + 1 < b; ++i)
        if (rise(i) > part * top && rise(i) >= rise(i - 1) && rise(i) > rise(i + 1)) {
            const double at = static_cast<double>(i) / kSr;
            if (t.empty() || at - t.back() > gap) t.push_back(at);
        }
    return t;
}
// Short-time level every 2 ms.
std::vector<double> envelope(const std::vector<float>& x, double window = 0.004) {
    std::vector<double> e;
    const std::size_t hop = static_cast<std::size_t>(0.002 * kSr), n = static_cast<std::size_t>(window * kSr);
    for (std::size_t i = 0; i + n < x.size(); i += hop) e.push_back(rms(x, static_cast<double>(i) / kSr, static_cast<double>(i + n) / kSr));
    return e;
}
// Strength of a modulation at `hz` in an envelope, relative to its mean.
double modulation(const std::vector<double>& e, double hz, double from, double to) {
    const double hop = std::floor(0.002 * kSr) / kSr;
    double re = 0, im = 0, mean = 0;
    std::size_t n = 0;
    for (std::size_t i = static_cast<std::size_t>(from / hop); i < e.size() && i * hop < to; ++i, ++n) {
        re += e[i] * std::cos(2 * M_PI * hz * i * hop);
        im += e[i] * std::sin(2 * M_PI * hz * i * hop);
        mean += e[i];
    }
    return n > 0 ? 2.0 * std::sqrt(re * re + im * im) / mean : 0.0;
}
double correlation(const Audio& a, double from) {
    double ll = 0, rr = 0, lr = 0;
    for (std::size_t i = static_cast<std::size_t>(from * kSr); i < a.l.size(); ++i) { ll += a.l[i] * a.l[i]; rr += a.r[i] * a.r[i]; lr += a.l[i] * a.r[i]; }
    return lr / std::sqrt(ll * rr + 1e-20);
}

} // namespace

// --- MOTOR -------------------------------------------------------------------

ZERO_TEST(Motor, FiringRateFollowsRpmAndCylinderCount) {
    // rpm/60 * cylinders/2 for a four-stroke, rpm/60 * cylinders for a two-stroke.
    for (int t = 0; t < kTypes; ++t) {
        if (static_cast<MotorType>(t) == MotorType::HitMiss) continue; // skips cycles on purpose
        const MotorType type = static_cast<MotorType>(t);
        M rig(kClean + Settings{{"TYPE", t}, {"UNEVEN", 0}, {"INERTIA", 0.1}});
        rig.e.noteOn(48, 1.0f); // an octave above idle
        rig.render(1.0);
        const double rpm = rig.e.rpm();
        const std::uint32_t before = rig.e.firings();
        const Audio a = rig.render(2.0);
        const double hz = rpm / 60.0 * MotorEngine::cylinders(type) / (MotorEngine::twoStroke(type) ? 1.0 : 2.0);
        const double counted = (rig.e.firings() - before) / 2.0, heard = peakHz(a.mono(), hz, 80, 0.2, 1.6);
        std::printf("  type %2d: %5.0f rpm, expected %6.1f Hz, fired %6.1f/s, heard %6.1f Hz\n", t, rpm, hz, counted, heard);
        ZERO_CHECK(std::fabs(rpm / (2.0 * MotorEngine::idleRpm(type)) - 1.0) < 0.03);
        ZERO_CHECK(std::fabs(counted / hz - 1.0) < 0.02);
        ZERO_CHECK(std::fabs(heard / hz - 1.0) < 0.015);
    }
}

ZERO_TEST(Motor, TunedKeysAreInTuneForEveryEngine) {
    double worst = 0.0;
    for (int t = 0; t < kTypes; ++t)
        for (int n : {33, 45, 57, 69, 81}) {
            if (static_cast<MotorType>(t) == MotorType::HitMiss && n > 57) continue;
            M rig(kTuned + Settings{{"TYPE", t}});
            const Audio a = rig.note(n, 1.6);
            const double c = cents(peakHz(a.mono(), noteHz(n), 90, 0.4, 1.1), noteHz(n));
            worst = std::max(worst, std::fabs(c));
            if (std::fabs(c) >= 5.0) std::printf("  type %d note %d: %+.1f cents\n", t, n, c);
            ZERO_CHECK(std::fabs(c) < 5.0);
        }
    std::printf("  worst tuning error %.1f cents\n", worst);
    // Pitch bend: +2 semitones.
    M rig(kTuned + Settings{{"TYPE", 0}});
    MidiEvent m;
    m.type = MidiEventType::PitchBend;
    m.pitchBend = 8191;
    rig.e.handleEvent(m);
    const Audio a = rig.note(57, 1.5);
    ZERO_CHECK(std::fabs(cents(peakHz(a.mono(), noteHz(59), 90, 0.4, 1.0), noteHz(59))) < 5.0);
}

ZERO_TEST(Motor, VTwinFiresAt315And405Degrees) {
    const auto shares = [](double uneven) {
        M rig(kClean + Settings{{"TYPE", 1}, {"UNEVEN", uneven}, {"MUFFLER", 0}, {"REFLECT", 0}, {"SNAP", 0.9}, {"NOTE OFF", 0}});
        rig.e.noteOn(36, 1.0f);
        const Audio a = rig.render(3.0);
        const auto t = fronts(a.mono(), 1.0, 3.0, 0.02, 0.35);
        double shorter = 0, longer = 0;
        int n = 0;
        for (std::size_t i = 2; i + 1 < t.size(); i += 2, ++n) {
            const double x = t[i] - t[i - 1], y = t[i + 1] - t[i];
            shorter += std::min(x, y);
            longer += std::max(x, y);
        }
        ZERO_CHECK(n > 5);
        return shorter / (shorter + longer);
    };
    const double real = shares(1.0), even = shares(0.0);
    std::printf("  short interval: %.1f degrees (even firing %.1f)\n", 720 * real, 720 * even);
    ZERO_CHECK(std::fabs(720 * real - 315) < 8);
    ZERO_CHECK(std::fabs(720 * even - 360) < 5);
}

ZERO_TEST(Motor, CrossPlaneV8IsUnevenPerBankAndEvenAsAWhole) {
    // Left bank: 270, 180, 90, 180 degrees. So one side alone has strong half
    // orders (cycle harmonics that are not multiples of 8), the sum has not.
    M rig(kClean + Settings{{"TYPE", 5}, {"MUFFLER", 0}, {"REFLECT", 0}, {"SPLIT", 0}, {"SNAP", 0.9}, {"WIDTH", 1}, {"RASP", 0}});
    rig.e.noteOn(40, 1.0f);
    const Audio a = rig.render(3.0);
    const double cycle = rig.e.rpm() / 120.0;
    const auto t = fronts(a.l, 1.5, 2.9, 0.1 / cycle * 0.5, 0.45);
    std::vector<int> steps;
    for (std::size_t i = 1; i < t.size(); ++i) steps.push_back(static_cast<int>(std::lround((t[i] - t[i - 1]) * cycle * 8.0)));
    std::printf("  left bank intervals (x90 degrees):");
    for (std::size_t i = 0; i < std::min<std::size_t>(8, steps.size()); ++i) std::printf(" %d", steps[i]);
    std::printf("\n");
    ZERO_CHECK(steps.size() >= 12);
    int good = 0;
    for (std::size_t i = 0; i + 3 < steps.size(); ++i) {
        std::vector<int> s(steps.begin() + static_cast<long>(i), steps.begin() + static_cast<long>(i) + 4);
        int sum = s[0] + s[1] + s[2] + s[3];
        std::sort(s.begin(), s.end());
        good += sum == 8 && s[0] == 1 && s[1] == 2 && s[2] == 2 && s[3] == 3;
    }
    ZERO_CHECK(good >= static_cast<int>(steps.size()) - 5);
}

ZERO_TEST(Motor, SpoolUpTimeIsTheInertiaKnob) {
    // Idle to 95 % of the redline at full throttle.
    for (double inertia : {0.3, 1.0, 3.0}) {
        M rig({{"TYPE", 3}, {"INERTIA", inertia}, {"BLIP", 0}});
        rig.e.noteOn(110, 1.0f);
        const double idle = MotorEngine::idleRpm(MotorType::Inline4), red = MotorEngine::redlineRpm(MotorType::Inline4);
        double t = 0.0;
        while (rig.e.rpm() < 0.95 * red && t < 10.0) { rig.render(0.005); t += 0.005; }
        const double expected = inertia * (0.95 - idle / red);
        std::printf("  inertia %.1f s: 95 %% of redline after %.2f s (torque law %.2f)\n", inertia, t, expected);
        ZERO_CHECK(std::fabs(t / expected - 1.0) < 0.15);
        ZERO_CHECK(rig.e.rpm() <= 1.001 * red);
    }
    // Velocity opens the throttle: a soft key takes longer.
    const auto time = [](float velocity) {
        M rig({{"TYPE", 3}, {"INERTIA", 1.0}, {"VELOCITY", 1}});
        rig.e.noteOn(66, velocity);
        double t = 0.0;
        while (rig.e.rpm() < 4000 && t < 10.0) { rig.render(0.005); t += 0.005; }
        return t;
    };
    ZERO_CHECK(time(0.2f) > 1.6 * time(1.0f));
}

ZERO_TEST(Motor, LimiterCutsTheSparkAtItsRate) {
    for (double rate : {8.0, 15.0}) {
        M rig({{"TYPE", 3}, {"INERTIA", 0.2}, {"LIM RATE", rate}, {"GLUE", 0}, {"POPS", 0}});
        rig.e.noteOn(100, 1.0f);
        rig.render(0.5);
        float low = 1e9f, high = 0.0f;
        const std::uint32_t before = rig.e.firings();
        const Audio a = rig.render(2.0);
        for (int i = 0; i < 200; ++i) { rig.render(0.005); low = std::min(low, rig.e.rpm()); high = std::max(high, rig.e.rpm()); }
        const auto e = envelope(a.mono(), 0.012);
        const double at = modulation(e, rate, 0, 2.0), off = modulation(e, rate * 1.41, 0, 2.0);
        const double red = MotorEngine::redlineRpm(MotorType::Inline4);
        std::printf("  %.0f Hz: envelope modulation %.2f (off-rate %.2f), rpm %.0f..%.0f\n", rate, at, off, low, high);
        ZERO_CHECK(rig.e.firings() > before);
        ZERO_CHECK(at > 0.35 && at > 4.0 * off);
        ZERO_CHECK(high <= 1.001 * red && high > 0.99 * red && low < 0.985 * red && low > 0.85 * red);
    }
}

ZERO_TEST(Motor, LoadAndRaspSharpenTheWaveAndTheMufflerRoundsIt) {
    const auto bright = [](const Settings& s) {
        M rig(kClean + kTuned + Settings{{"TYPE", 3}, {"LOAD", 1}, {"SURGE", 0}} + s);
        return brightness(rig.note(45, 1.2).mono(), 0.5, 1.2);
    };
    const double smooth = bright({{"RASP", 0}, {"MUFFLER", 0}, {"SNAP", 0.3}}), rasp = bright({{"RASP", 1}, {"MUFFLER", 0}, {"SNAP", 0.3}});
    const double light = bright({{"RASP", 1}, {"MUFFLER", 0}, {"SNAP", 0.3}, {"LOAD", 0.1}}), quiet = bright({{"RASP", 1}, {"MUFFLER", 0.9}, {"SNAP", 0.3}});
    std::printf("  brightness: linear pipe %.0f, steepened %.0f, same at low load %.0f, muffled %.0f Hz\n", smooth, rasp, light, quiet);
    ZERO_CHECK(rasp > 1.15 * smooth);
    ZERO_CHECK(rasp > 1.05 * light);
    ZERO_CHECK(quiet < 0.4 * rasp);
    // Key velocity is effort: louder and brighter.
    M soft(kTuned + Settings{{"VELOCITY", 1}, {"GLUE", 0}}), hard(kTuned + Settings{{"VELOCITY", 1}, {"GLUE", 0}});
    const auto a = soft.note(45, 1.0, 0.2f).mono(), b = hard.note(45, 1.0, 1.0f).mono();
    ZERO_CHECK(db(rms(b, 0.4, 1.0) / rms(a, 0.4, 1.0)) > 4.0);
}

ZERO_TEST(Motor, PipeLengthMovesTheResonance) {
    // Excite the pipe with a slow single: a quarter-wave tube at 480 m/s.
    const auto ring = [](double scale) {
        M rig(kClean + Settings{{"TYPE", 0}, {"PIPE", scale}, {"REFLECT", 1}, {"MUFFLER", 0}, {"RASP", 0}, {"LOAD", 0.9}, {"SPLIT", 0}});
        const auto x = rig.note(36, 3.0).mono();
        const double expected = 480.0 / (4.0 * 1.25 * scale);
        double best = 0, at = 0;
        for (double f = 0.6 * expected; f < 1.5 * expected; f *= 1.01) { const double a = tone(x, f, 1.0, 0.25) + tone(x, f, 1.3, 0.25) + tone(x, f, 1.6, 0.25); if (a > best) { best = a; at = f; } }
        std::printf("  pipe %.2f m: resonance %.0f Hz (quarter wave %.0f)\n", 1.25 * scale, at, expected);
        return at / expected;
    };
    ZERO_CHECK(std::fabs(ring(0.5) - 1.0) < 0.25);
    ZERO_CHECK(std::fabs(ring(0.25) - 1.0) < 0.25);
}

ZERO_TEST(Motor, NoteOffIdlesThenStallsOrStopsOrGates) {
    {   // IDLE: overrun down to idle, idles for IDLE TIME, then the ignition goes off.
        M rig({{"TYPE", 5}, {"NOTE OFF", 2}, {"IDLE TIME", 3.0}, {"INERTIA", 0.4}});
        rig.note(66, 1.0);
        const double high = rig.e.rpm();
        rig.e.noteOff(66);
        const Audio a = rig.render(2.5);
        const double idle = MotorEngine::idleRpm(MotorType::V8), at = rig.e.rpm();
        std::printf("  %.0f rpm, 2.5 s after the key %.0f rpm (idle %.0f)\n", high, at, idle);
        ZERO_CHECK(high > 3000 && std::fabs(at / idle - 1.0) < 0.08);
        ZERO_CHECK(rms(a.mono(), 2.0, 2.5) > 0.01);
        rig.render(3.0);
        ZERO_CHECK(rig.e.activeVoiceCount() == 0);
        ZERO_CHECK(rms(rig.render(0.3).mono(), 0.0, 0.3) == 0.0);
    }
    {   // STOP: it turns over a few more times, slower and slower.
        M rig({{"TYPE", 0}, {"NOTE OFF", 1}});
        rig.note(36, 1.0);
        rig.e.noteOff(36);
        rig.render(0.3);
        const double some = rig.e.rpm();
        ZERO_CHECK(some > 100 && some < 0.85 * MotorEngine::idleRpm(MotorType::Single));
        rig.render(2.0);
        ZERO_CHECK(rig.e.activeVoiceCount() == 0);
    }
    {   // GATE: a musical release.
        M rig(kTuned + Settings{{"RELEASE", 0.05}});
        rig.note(45, 0.5);
        rig.e.noteOff(45);
        const auto x = rig.render(0.4).mono();
        ZERO_CHECK(rms(x, 0.15, 0.2) < 0.03 * rms(x, 0.0, 0.01) + 1e-4);
    }
}

ZERO_TEST(Motor, OverrunPopsOnlyWhenAsked) {
    const auto run = [](double pops) {
        M rig({{"TYPE", 3}, {"POPS", pops}, {"INERTIA", 1.0}, {"NOTE OFF", 2}});
        rig.note(74, 1.5);
        const std::uint32_t before = rig.e.pops();
        rig.e.noteOff(74);
        const Audio a = rig.render(1.0);
        return std::pair<int, double>(static_cast<int>(rig.e.pops() - before), highBand(a.mono(), 1500, 0.1, 1.0));
    };
    const auto none = run(0.0), some = run(0.5), many = run(1.0);
    std::printf("  pops in the first second of overrun: %d / %d / %d, treble %.1f dB up\n", none.first, some.first, many.first, db(many.second / none.second));
    ZERO_CHECK(none.first == 0 && some.first >= 1 && many.first >= 6 && many.first > some.first);
    ZERO_CHECK(many.second > 2.0 * none.second);
}

ZERO_TEST(Motor, TurboSpoolsWhistlesAndBlowsOff) {
    const Settings base = {{"TYPE", 3}, {"TURBO", 1}, {"SPOOL", 0.4}, {"INERTIA", 0.2}, {"POPS", 0}, {"NOTE OFF", 2}};
    M rig(base);
    rig.e.noteOn(66, 1.0f);
    rig.render(0.15);
    const double early = rig.e.boost();
    rig.render(1.5);
    const double late = rig.e.boost();
    const Audio hold = rig.render(0.5);
    const double whistle = 1700.0 + 8200.0 * late, heard = peakHz(hold.mono(), whistle, 160, 0.05, 0.3);
    std::printf("  boost %.2f after 0.15 s, %.2f settled, whistle %.0f Hz\n", early, late, heard);
    ZERO_CHECK(early < 0.4 && late > 0.5);
    ZERO_CHECK(tone(hold.mono(), heard, 0.05, 0.3) > 0.003);
    rig.e.noteOff(66);
    const double puff = highBand(rig.render(0.4).mono(), 1500, 0.02, 0.2);
    M dry(base + Settings{{"BLOW OFF", 0}});
    dry.note(66, 2.15);
    dry.e.noteOff(66);
    const double without = highBand(dry.render(0.4).mono(), 1500, 0.02, 0.2);
    std::printf("  blow-off adds %.1f dB above 1.5 kHz\n", db(puff / without));
    ZERO_CHECK(puff > 2.0 * without);
}

ZERO_TEST(Motor, DriveModeRunsThroughTheGears) {
    M rig({{"TYPE", 3}, {"KEYS", 2}, {"GEARS", 4}, {"INERTIA", 0.5}, {"SHIFT", 0.1}});
    rig.e.noteOn(90, 1.0f);
    std::vector<double> top, bottom;
    unsigned gear = 1;
    double peak = 0.0, low = 1e9;
    for (int i = 0; i < 2000 && (gear < 5 || i < 100); ++i) {
        rig.render(0.005);
        if (rig.e.gear() != gear) { top.push_back(peak); bottom.push_back(rig.e.rpm()); gear = rig.e.gear(); peak = 0; }
        peak = std::max(peak, static_cast<double>(rig.e.rpm()));
        low = std::min(low, static_cast<double>(rig.e.rpm()));
    }
    std::printf("  shifts:");
    for (std::size_t i = 0; i < top.size(); ++i) std::printf(" %.0f>%.0f", top[i], bottom[i]);
    std::printf("\n");
    ZERO_CHECK(top.size() == 3); // four gears
    for (std::size_t i = 0; i < top.size(); ++i) {
        ZERO_CHECK(top[i] > 0.97 * MotorEngine::redlineRpm(MotorType::Inline4));
        ZERO_CHECK(std::fabs(top[i] / bottom[i] / 1.42 - 1.0) < 0.06); // the step between two gears
    }
    // Off the key it brakes through the gearbox back to first.
    rig.e.noteOff(90);
    for (int i = 0; i < 2000 && rig.e.gear() > 1; ++i) rig.render(0.005);
    ZERO_CHECK(rig.e.gear() == 1);
}

ZERO_TEST(Motor, StarterCranksThenTheEngineCatches) {
    M rig({{"TYPE", 0}, {"STARTER", 0.8}, {"BLOCK", 0}, {"RUMBLE", 0}});
    rig.e.noteOn(36, 1.0f);
    rig.render(0.3);
    double mean = 0, low = 1e9, high = 0;
    for (int i = 0; i < 80; ++i) { rig.render(0.005); const double r = rig.e.rpm(); mean += r / 80; low = std::min(low, r); high = std::max(high, r); }
    std::printf("  cranking at %.0f rpm (%.0f..%.0f)\n", mean, low, high);
    ZERO_CHECK(mean > 90 && mean < 260);
    ZERO_CHECK(low < 0.6 * high); // compression strokes hold it back
    rig.render(0.8);
    ZERO_CHECK(rig.e.rpm() > 0.9 * MotorEngine::idleRpm(MotorType::Single));
}

// A sequencer may change the preset and play a note on the same step: what the
// note latches (decay, swoop, starter, spin-up) must not come from the old patch.
ZERO_TEST(Motor, NoteRightAfterAPresetChangeUsesTheNewValues) {
    M rig;
    for (const auto& kv : kTuned + Settings{{"TYPE", 3}, {"DECAY", 0.2}, {"SWOOP", 24}, {"GLIDE", 0.1}}) rig.set(kv.first, kv.second);
    rig.e.noteOn(48, 1.0f);
    rig.render(0.01);
    const double start = rig.e.rpm() / (noteHz(48) * 30.0);
    const Audio a = rig.render(1.0);
    std::printf("  starts %.1f semitones up, %.1f dB after 0.6 s\n", 12.0 * std::log2(start), db(rms(a.mono(), 0.6, 0.8) / rms(a.mono(), 0.0, 0.05)));
    ZERO_CHECK(start > 2.0);
    ZERO_CHECK(rms(a.mono(), 0.6, 0.8) < 0.05 * rms(a.mono(), 0.0, 0.05));
    M crank;
    crank.set("STARTER", 1.0);
    crank.note(60, 0.5);
    ZERO_CHECK(crank.e.rpm() < 300.0f);
}

ZERO_TEST(Motor, HitAndMissEngineSkipsMostPowerStrokesWhenIdle) {
    const auto hits = [](double load) {
        M rig({{"TYPE", 12}, {"LUMP", 0.6}, {"LOAD", load}, {"SURGE", 0}, {"VALVES", 0}, {"KNOCK", 0}, {"INTAKE", 0}, {"RUMBLE", 0}, {"GLUE", 0}, {"VELOCITY", 0}, {"MUFFLER", 0}});
        rig.e.noteOn(48, 1.0f);
        const std::uint32_t before = rig.e.firings();
        const auto x = rig.render(6.0).mono();
        const double cycles = rig.e.firings() - before;
        return static_cast<double>(fronts(x, 0.5, 6.0, 0.04, 0.35).size()) / cycles;
    };
    const double light = hits(0.15), heavy = hits(1.0);
    std::printf("  power strokes per cycle: %.2f idle, %.2f loaded\n", light, heavy);
    ZERO_CHECK(light < 0.4 && heavy > 0.7);
}

ZERO_TEST(Motor, ModWheelRevsLoadsOrStutters) {
    M rig({{"TYPE", 3}, {"INERTIA", 0.1}});
    rig.note(48, 0.8);
    const double before = rig.e.rpm();
    rig.wheel(1.0);
    rig.render(0.8);
    ZERO_CHECK(std::fabs(rig.e.rpm() / before - 2.0) < 0.06); // one octave of revs
    M cut(kTuned + Settings{{"WHEEL", 2}, {"LIM RATE", 10}, {"GLUE", 0}, {"POPS", 0}});
    cut.wheel(1.0);
    const auto e = envelope(cut.note(45, 2.0).mono(), 0.012);
    std::printf("  limiter on the wheel: modulation %.2f\n", modulation(e, 10.0, 0.5, 2.0));
    ZERO_CHECK(modulation(e, 10.0, 0.5, 2.0) > 0.35);
    // BLIP moves the throttle of a held note by itself.
    M blip(kTuned + Settings{{"BLIP", 1}, {"BLIP RATE", 4}, {"GLUE", 0}});
    const auto b = envelope(blip.note(45, 2.5).mono(), 0.012);
    std::printf("  blip at 4 Hz: modulation %.2f\n", modulation(b, 4.0, 0.5, 2.5));
    ZERO_CHECK(modulation(b, 4.0, 0.5, 2.5) > 0.45);
}

ZERO_TEST(Motor, PackAndPolyphony) {
    M one(kTuned + Settings{{"TYPE", 9}}), pack(kTuned + Settings{{"TYPE", 9}, {"PACK", 2}, {"SPREAD", 0.8}});
    const Audio a = one.note(57, 2.0), b = pack.note(57, 2.0);
    std::printf("  stereo correlation: one %.2f, pack %.2f\n", correlation(a, 0.5), correlation(b, 0.5));
    ZERO_CHECK(correlation(b, 0.5) < correlation(a, 0.5) - 0.15);
    ZERO_CHECK(std::fabs(cents(peakHz(b.mono(), noteHz(57), 60, 0.4, 1.4), noteHz(57))) < 40.0);
    M poly(kTuned + Settings{{"TYPE", 9}, {"VOICES", 2}});
    for (int n : {45, 52, 57}) poly.e.noteOn(n, 1.0f);
    const auto x = poly.render(1.5).mono();
    ZERO_CHECK(poly.e.activeVoiceCount() == 3);
    for (int n : {45, 52, 57}) ZERO_CHECK(tone(x, noteHz(n), 0.4, 1.0) > 0.01);
    for (int n : {45, 52, 57}) poly.e.noteOff(n);
    poly.render(1.0);
    ZERO_CHECK(poly.e.activeVoiceCount() == 0);
    // Changing the voice mode while a pack sounds must not leave an engine running.
    pack.set("VOICES", 2);
    pack.render(1.0);
    ZERO_CHECK(pack.e.activeVoiceCount() == 0);
}

// --- fly-by --------------------------------------------------------------------

ZERO_TEST(Motor, PassByShiftsThePitchByTheDopplerRatio) {
    const double kmh = 200.0, v = kmh / 3.6, c = 343.0;
    M rig(kTuned + Settings{{"TYPE", 9}, {"MOVE", 1}, {"KM/H", kmh}, {"DISTANCE", 4}, {"APPROACH", 2.0}, {"CHAOS", 0}, {"GLUE", 0}});
    const Audio a = rig.note(69, 4.0);
    const auto x = a.mono();
    const double coming = peakHz(x, 440.0 * c / (c - v), 60, 0.8, 0.5), going = peakHz(x, 440.0 * c / (c + v), 60, 2.7, 0.5);
    const double expected = (c + v) / (c - v);
    std::printf("  %.1f Hz coming, %.1f Hz going: ratio %.4f (theory %.4f)\n", coming, going, coming / going, expected);
    ZERO_CHECK(std::fabs(coming / going / expected - 1.0) < 0.01);
    // Loudest at the closest point, from left to right.
    ZERO_CHECK(rms(x, 1.9, 2.1) > 4.0 * rms(x, 0.2, 0.4));
    ZERO_CHECK(rms(a.l, 1.0, 1.4) > 1.5 * rms(a.r, 1.0, 1.4));
    ZERO_CHECK(rms(a.r, 2.6, 3.0) > 1.5 * rms(a.l, 2.6, 3.0));
}

// --- ROTOR ---------------------------------------------------------------------

namespace {
enum { kHeli, kProp, kJet, kDrone, kTram, kSteam, kTrain, kPress, kDrill, kSiren };
const Settings kSteady = {{"SPIN UP", 0.005}, {"NOTE OFF", 0}, {"WEAR", 0}, {"NOISE", 0}, {"HISS", 0}, {"GRIT", 0}, {"GLUE", 0}, {"VELOCITY", 0}};
} // namespace

ZERO_TEST(Rotor, TunedKeysAreInTuneForEveryPitchedMachine) {
    const struct { int model; const char* what; Settings s; } kCases[] = {
        {kHeli, "tail rotor", {{"SECOND", 1}, {"SLAP", 0}, {"THUMP", 0}, {"WHINE", 0}}}, {kProp, "blade pass", {{"SECOND", 0}}},
        {kJet, "fan", {{"SECOND", 0}, {"WHINE", 0}, {"THUMP", 0}}}, {kDrone, "blade pass", {{"SECOND", 0}}},
        {kTram, "carrier", {{"SECOND", 0}, {"THUMP", 0}, {"WHINE", 0}, {"BODY", 0}}}, {kSteam, "whistle", {{"SECOND", 1}, {"SLAP", 0}, {"THUMP", 0}}},
        {kDrill, "flutes", {{"SECOND", 0}, {"WHINE", 0}}}, {kSiren, "ports", {{"SECOND", 0}, {"WHINE", 0}}}};
    for (const auto& k : kCases)
        for (int n : {45, 57, 69, 81}) {
            R rig(kSteady + Settings{{"MODEL", k.model}, {"KEYS", 0}} + k.s);
            const Audio a = rig.note(n, 1.6);
            const double c = cents(peakHz(a.mono(), noteHz(n), 90, 0.4, 1.1), noteHz(n));
            if (std::fabs(c) >= 8.0) std::printf("  %s (model %d) note %d: %+.1f cents\n", k.what, k.model, n, c);
            ZERO_CHECK(std::fabs(c) < 8.0);
        }
}

ZERO_TEST(Rotor, HelicopterSlapsOncePerBladeAndLocksToTheTempo) {
    R rig(kSteady + Settings{{"MODEL", kHeli}, {"THUMP", 0}, {"SECOND", 0}, {"WHINE", 0}, {"BODY", 0}, {"METAL", 0}, {"RUMBLE", 0}, {"EDGE", 0.8}});
    const Audio a = rig.note(60, 4.0);
    const auto t = fronts(a.mono(), 0.5, 4.0, 0.05, 0.4);
    ZERO_CHECK(t.size() > 20);
    const double rate = (t.size() - 1) / (t.back() - t.front());
    std::printf("  free: %.2f slaps/s (blade pass 11 Hz)\n", rate);
    ZERO_CHECK(std::fabs(rate / 11.0 - 1.0) < 0.02);
    // One octave up the keyboard: twice the speed.
    R up(kSteady + Settings{{"MODEL", kHeli}, {"THUMP", 0}, {"SECOND", 0}, {"WHINE", 0}, {"BODY", 0}, {"METAL", 0}, {"RUMBLE", 0}, {"EDGE", 0.8}});
    const auto u = fronts(up.note(72, 3.0).mono(), 0.5, 3.0, 0.02, 0.4);
    ZERO_CHECK(std::fabs((u.size() - 1) / (u.back() - u.front()) / 22.0 - 1.0) < 0.02);
    // 1/8 at 140 bpm: every slap on the grid, the first one with the key.
    R sync(kSteady + Settings{{"MODEL", kHeli}, {"SYNC", 6}, {"TEMPO", 140}, {"THUMP", 0}, {"SECOND", 0}, {"WHINE", 0}, {"BODY", 0}, {"METAL", 0}, {"RUMBLE", 0}, {"EDGE", 0.8}});
    const auto s = fronts(sync.note(60, 4.0).mono(), 0.05, 4.0, 0.05, 0.4);
    const double grid = 60.0 / 140.0 / 2.0;
    double worst = 0.0;
    for (std::size_t i = 0; i < s.size(); ++i) worst = std::max(worst, std::fabs((s[i] - s[0]) / grid - std::round((s[i] - s[0]) / grid)) * grid);
    std::printf("  synced: %zu slaps, worst deviation %.2f ms, first grid point off by %.1f ms\n", s.size(), 1000 * worst, 1000 * std::fabs(s[0] - std::round(s[0] / grid) * grid));
    ZERO_CHECK(s.size() >= 17 && worst < 0.002);
    ZERO_CHECK(std::fabs(s[0] - std::round(s[0] / grid) * grid) < 0.012);
}

ZERO_TEST(Rotor, SirenSpinsUpInTimeAndSingsAMinorThird) {
    for (double up : {0.5, 2.0}) {
        R rig({{"MODEL", kSiren}, {"SPIN UP", up}, {"NOTE OFF", 1}});
        rig.e.noteOn(60, 1.0f);
        double t = 0.0;
        while (rig.e.spin() < 0.999 && t < 10) { rig.render(0.005); t += 0.005; }
        std::printf("  spin-up %.1f s: full speed after %.2f s\n", up, t);
        ZERO_CHECK(std::fabs(t / up - 1.0) < 0.05);
    }
    R rig(kSteady + Settings{{"MODEL", kSiren}, {"KEYS", 0}, {"SECOND", 1}, {"WHINE", 0}});
    const auto x = rig.note(69, 1.6).mono();
    const double low = peakHz(x, 440, 60, 0.4, 1.1), high = peakHz(x, 528, 60, 0.4, 1.1);
    std::printf("  rings at %.1f and %.1f Hz: ratio %.3f\n", low, high, high / low);
    ZERO_CHECK(std::fabs(high / low - 1.2) < 0.004);
    // Release: the pitch sinks and the voice ends.
    R down({{"MODEL", kSiren}, {"SPIN UP", 0.05}, {"SPIN DOWN", 1.0}, {"NOTE OFF", 1}});
    down.note(60, 0.5);
    const double before = down.e.toneHz();
    down.e.noteOff(60);
    down.render(0.5);
    const double after = down.e.toneHz();
    ZERO_CHECK(after < 0.45 * before && after > 0.1 * before);
    down.render(2.0);
    ZERO_CHECK(down.e.activeVoiceCount() == 0);
}

ZERO_TEST(Rotor, NoteRightAfterAPresetChangeUsesTheNewValues) {
    R rig;
    for (const auto& kv : Settings{{"MODEL", 9}, {"DECAY", 0.2}, {"SPIN UP", 0.005}, {"KEYS", 0}}) rig.set(kv.first, kv.second);
    rig.e.noteOn(69, 1.0f);
    rig.render(0.005);
    ZERO_CHECK(rig.e.spin() > 0.99f);
    const Audio a = rig.render(1.0);
    ZERO_CHECK(rms(a.mono(), 0.6, 0.8) < 0.05 * rms(a.mono(), 0.0, 0.1));
}

ZERO_TEST(Rotor, SteamEngineHasFourBeatsATurnAndAChimeWhistle) {
    const Settings chuff = {{"MODEL", kSteam}, {"SPIN UP", 0.005}, {"NOTE OFF", 0}, {"SECOND", 0}, {"HISS", 0}, {"NOISE", 0}, {"WHINE", 0}, {"METAL", 0}, {"THUMP", 0}, {"GLUE", 0}, {"CHOP", 0.9}, {"WEAR", 1}, {"SYNC", 5}, {"TEMPO", 150}};
    R rig(chuff);
    const auto x = rig.note(60, 9.6).mono(); // 24 beats, 0.4 s each
    ZERO_CHECK(rig.e.beats() >= 23 && rig.e.beats() <= 25);
    double level[4] = {}, spread = 0;
    for (int b = 0; b < 24; ++b) level[b % 4] += rms(x, 0.4 * b, 0.4 * b + 0.2) / 6;
    const double hi = *std::max_element(level, level + 4), lo = *std::min_element(level, level + 4);
    for (int b = 0; b < 24; ++b) spread = std::max(spread, std::fabs(rms(x, 0.4 * b, 0.4 * b + 0.2) / level[b % 4] - 1.0));
    std::printf("  beats of one turn: %.3f %.3f %.3f %.3f, turn-to-turn change up to %.0f %%\n", level[0], level[1], level[2], level[3], 100 * spread);
    ZERO_CHECK(hi > 1.25 * lo); // worn valve gear: always the same beat is weak
    // Between two beats it is quiet.
    ZERO_CHECK(rms(x, 0.4 * 8 + 0.3, 0.4 * 8 + 0.39) < 0.15 * rms(x, 0.4 * 8, 0.4 * 8 + 0.1));
    R whistle(kSteady + Settings{{"MODEL", kSteam}, {"KEYS", 0}, {"SECOND", 1}, {"SLAP", 0}, {"THUMP", 0}, {"METAL", 0}});
    const auto w = whistle.note(72, 1.8).mono();
    const double f = noteHz(72);
    for (double ratio : {1.0, 1.25, 1.4983}) ZERO_CHECK(tone(w, peakHz(w, f * ratio, 30, 0.5, 1.2), 0.5, 1.2) > 0.03);
    ZERO_CHECK(tone(w, f * 1.12, 0.5, 1.2) < 0.02);
}

ZERO_TEST(Rotor, TrainAxlesHitTheJointInBogiePairs) {
    R rig(kSteady + Settings{{"MODEL", kTrain}, {"SYNC", 3}, {"TEMPO", 120}, {"METAL", 0}, {"SECOND", 0}, {"WHINE", 0}, {"BODY", 0}, {"THUMP", 0}, {"RUMBLE", 0}, {"EDGE", 1}, {"LOAD", 1}});
    const auto x = rig.note(60, 8.0).mono();
    const auto e = envelope(x, 0.006);
    // Average level at each point of the 2 s rail length.
    const double hop = std::floor(0.002 * kSr) / kSr;
    std::vector<double> fold(200, 0.0);
    for (std::size_t i = 0; i < e.size(); ++i) { const double t = std::fmod(i * hop, 2.0); fold[std::min<std::size_t>(199, static_cast<std::size_t>(t * 100))] += e[i]; }
    std::vector<int> hits;
    const double top = *std::max_element(fold.begin(), fold.end());
    for (int i = 0; i < 200; ++i) if (fold[i] > 0.2 * top && fold[i] >= fold[(i + 199) % 200] && fold[i] > fold[(i + 1) % 200] && (hits.empty() || i - hits.back() > 8)) hits.push_back(i < 196 ? i : i - 200);
    std::sort(hits.begin(), hits.end());
    std::printf("  joints at");
    for (int h : hits) std::printf(" %.2f", h / 200.0);
    std::printf(" of a rail length\n");
    ZERO_CHECK(hits.size() == 4);
    if (hits.size() == 4) {
        const double at[4] = {0.0, 0.13, 0.38, 0.51};
        for (int i = 0; i < 4; ++i) ZERO_CHECK(std::fabs(hits[static_cast<std::size_t>(i)] / 200.0 - at[i]) < 0.015);
    }
}

ZERO_TEST(Rotor, PressRepeatsItsCamOnTheBar) {
    R rig(kSteady + Settings{{"MODEL", kPress}, {"SYNC", 3}, {"TEMPO", 120}, {"BLADES", 3}, {"SECOND", 0}, {"WHINE", 0}, {"LOAD", 1}});
    const auto x = rig.note(48, 8.2).mono(); // cam 3: a blow on every quarter
    ZERO_CHECK(rig.e.beats() == 5);          // one cycle per 2 s bar, the fifth has begun
    for (int b = 0; b < 16; ++b) ZERO_CHECK(rms(x, 0.5 * b, 0.5 * b + 0.06) > 3.0 * rms(x, 0.5 * b + 0.4, 0.5 * b + 0.46));
    // The metal is tuned to the key.
    R bell(kSteady + Settings{{"MODEL", kPress}, {"KEYS", 0}, {"SYNC", 3}, {"TEMPO", 120}, {"BLADES", 1}, {"METAL", 1}, {"MTL DECAY", 3}, {"THUMP", 0}, {"SLAP", 0}, {"BODY", 0}, {"SECOND", 0}, {"WHINE", 0}, {"RUMBLE", 0}});
    const auto y = bell.note(57, 1.5).mono();
    ZERO_CHECK(std::fabs(cents(peakHz(y, 220, 80, 0.2, 1.0), 220)) < 12);
}

// As a drum, the press must strike on every key, also while the last hit rings.
ZERO_TEST(Rotor, GatedPressStrikesOnEveryKey) {
    R rig({{"MODEL", 7}, {"KEYS", 0}, {"NOTE OFF", 0}, {"VOICES", 0}, {"SPEED", 0.125}, {"SPIN UP", 0.005}, {"DECAY", 0.45}, {"RELEASE", 0.25}, {"NOISE", 0}, {"WEAR", 0}, {"HISS", 0}, {"SECOND", 0}});
    double low = 1e9, high = 0.0;
    for (int k = 0; k < 5; ++k) {
        const Audio on = rig.note(60, 0.1);
        rig.e.noteOff(60);
        rig.render(0.1);
        const double level = rms(on.mono(), 0.0, 0.1);
        low = std::min(low, level);
        high = std::max(high, level);
    }
    std::printf("  hits differ by %.1f dB\n", db(high / low));
    ZERO_CHECK(low > 0.02 && high < 2.0 * low);
}

ZERO_TEST(Rotor, TramInverterStepsThroughAScaleAndHasSidebands) {
    R rig(kSteady + Settings{{"MODEL", kTram}, {"KEYS", 0}, {"STEPS", 1}, {"SPIN UP", 4.0}, {"SECOND", 0}, {"WHINE", 0}, {"THUMP", 0}, {"BODY", 0}, {"METAL", 0}});
    const auto x = rig.note(81, 4.5).mono(); // carrier ends on A5
    const double semis[8] = {-12, -10, -8, -7, -5, -3, -1, 0};
    // Instantaneous carrier every 50 ms: must sit on the scale, never between.
    int seen = 0, last = -1, off = 0, looked = 0;
    for (double t = 0.05; t < 3.9; t += 0.05) {
        double best = 0;
        int at = 0;
        for (int s = -13 * 4; s <= 4; ++s) { const double a = tone(x, noteHz(81 + s / 4.0), t, 0.05); if (a > best) { best = a; at = s; } }
        ++looked;
        int step = -1;
        for (int k = 0; k < 8; ++k) if (std::abs(at - static_cast<int>(4 * semis[k])) <= 1) step = k;
        if (step < 0) ++off;
        else if (step > last) { ++seen; last = step; }
    }
    std::printf("  %d of 8 scale steps seen, %d of %d windows between steps\n", seen, off, looked);
    ZERO_CHECK(seen >= 7 && off <= looked / 5);
    // Triangle-carrier PWM: sidebands at fc +- 2 f1, none at fc +- f1.
    R hold(kSteady + Settings{{"MODEL", kTram}, {"KEYS", 0}, {"STEPS", 0}, {"SECOND", 0}, {"WHINE", 0}, {"THUMP", 0}, {"BODY", 0}, {"METAL", 0}});
    const auto y = hold.note(81, 2.0).l;
    const double fc = noteHz(81), f1 = 0.11 * fc;
    const double two = tone(y, fc + 2 * f1, 0.4, 1.4), one = tone(y, fc + f1, 0.4, 1.4);
    std::printf("  sidebands: +2 f1 %.1f dB, +f1 %.1f dB\n", db(two), db(one));
    ZERO_CHECK(two > 8.0 * one);
}

ZERO_TEST(Rotor, JetBuzzSawAppearsWithWearAndLoad) {
    // Unequal blades repeat once per turn: harmonics of the shaft, 1/18 of the fan tone.
    const auto shaft = [](double wear) {
        R rig(kSteady + Settings{{"MODEL", kJet}, {"KEYS", 0}, {"WEAR", wear}, {"SECOND", 0}, {"WHINE", 0}, {"THUMP", 0}, {"LOAD", 1}, {"BODY", 0}, {"METAL", 0}});
        const auto x = rig.note(81, 1.6).mono();
        double sum = 0;
        for (int k = 10; k < 18; ++k) sum += std::pow(tone(x, peakHz(x, 880.0 * k / 18.0, 12, 0.4, 1.1), 0.4, 1.1), 2);
        return std::sqrt(sum) / tone(x, peakHz(x, 880, 12, 0.4, 1.1), 0.4, 1.1);
    };
    const double fresh = shaft(0.0), worn = shaft(1.0);
    std::printf("  shaft harmonics below the fan tone: %.1f dB new, %.1f dB worn\n", db(fresh), db(worn));
    ZERO_CHECK(worn > 6.0 * fresh && worn > 0.15);
}

ZERO_TEST(Rotor, ChopModulatesTheAirAndSurgeWorksTheRegulator) {
    const auto depth = [](double chop) {
        R rig({{"MODEL", kHeli}, {"SPIN UP", 0.005}, {"SLAP", 0}, {"THUMP", 0}, {"SECOND", 0}, {"WHINE", 0}, {"NOISE", 1}, {"CHOP", chop}, {"WEAR", 0}, {"GLUE", 0}, {"SYNC", 5}, {"TEMPO", 240}});
        return modulation(envelope(rig.note(60, 4.0).mono(), 0.03), 4.0, 0.5, 3.9);
    };
    const double open = depth(0.0), chopped = depth(1.0);
    std::printf("  air modulation at the blade rate: %.2f open, %.2f chopped\n", open, chopped);
    ZERO_CHECK(open < 0.2 && chopped > 0.55);
    R gate(kSteady + Settings{{"MODEL", kDrill}, {"SURGE", 1}, {"SRG SHAPE", 2}, {"SYNC", 5}, {"TEMPO", 120}});
    const auto x = gate.note(60, 4.0).mono();
    ZERO_CHECK(rms(x, 2.05, 2.2) > 8.0 * rms(x, 2.32, 2.45)); // half on, half off, every quarter
}

ZERO_TEST(Rotor, FlyByDopplerAndOrbit) {
    const double kmh = 300.0, v = kmh / 3.6, c = 343.0;
    R rig(kSteady + Settings{{"MODEL", kProp}, {"KEYS", 0}, {"SECOND", 0}, {"MOVE", 1}, {"KM/H", kmh}, {"DISTANCE", 10}, {"HEIGHT", 10}, {"APPROACH", 2}});
    const auto x = rig.note(57, 4.2).mono();
    const double coming = peakHz(x, 220.0 * c / (c - v), 50, 0.5, 0.7), going = peakHz(x, 220.0 * c / (c + v), 50, 3.0, 0.8);
    std::printf("  ratio %.4f (theory %.4f)\n", coming / going, (c + v) / (c - v));
    ZERO_CHECK(std::fabs(coming / going / ((c + v) / (c - v)) - 1.0) < 0.012);
    // Orbit: alive as long as the key is down, and it keeps turning round the listener.
    R orbit(kSteady + Settings{{"MODEL", kHeli}, {"MOVE", 3}, {"KM/H", 200}, {"DISTANCE", 5}});
    orbit.e.noteOn(60, 1.0f);
    float lo = 10, hi = 0;
    int swaps = 0, side = 0;
    for (int i = 0; i < 80; ++i) {
        const Audio a = orbit.render(0.05);
        lo = std::min(lo, orbit.e.doppler());
        hi = std::max(hi, orbit.e.doppler());
        const int now = rms(a.l, 0, 0.05) > rms(a.r, 0, 0.05) ? 1 : -1;
        if (now != side) { ++swaps; side = now; }
    }
    std::printf("  orbit: doppler %.3f..%.3f, %d side changes in 4 s\n", lo, hi, swaps);
    ZERO_CHECK(hi > 1.08f && lo < 0.93f && swaps >= 4);
}

// --- both ------------------------------------------------------------------------

namespace {
// A phrase with events at odd sample positions, rendered in blocks of `block`.
template <typename Engine>
std::vector<float> phrase(const Settings& s, unsigned block, double seconds = 2.5) {
    Rig<Engine> rig(s);
    struct Ev { unsigned at; int note; bool on; };
    const std::vector<Ev> ev = {{0, 48, true}, {9001, 55, true}, {15010, 48, false}, {30011, 55, false}, {41003, 60, true}, {70017, 60, false}};
    const unsigned total = static_cast<unsigned>(seconds * kSr);
    std::vector<float> out;
    std::vector<float> l(block), r(block);
    std::size_t next = 0;
    for (unsigned at = 0; at < total;) {
        while (next < ev.size() && ev[next].at == at) { ev[next].on ? rig.e.noteOn(ev[next].note, 0.9f) : rig.e.noteOff(ev[next].note); ++next; }
        unsigned n = std::min(block, total - at);
        if (next < ev.size()) n = std::min(n, ev[next].at - at);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        rig.e.process(l.data(), r.data(), n);
        for (unsigned i = 0; i < n; ++i) { out.push_back(l[i]); out.push_back(r[i]); }
        at += n;
    }
    return out;
}
double difference(const std::vector<float>& a, const std::vector<float>& b) {
    double d = a.size() == b.size() ? 0.0 : 1e9;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) d = std::max(d, static_cast<double>(std::fabs(a[i] - b[i])));
    return d;
}
} // namespace

ZERO_TEST(Motor, BlockSizeInstancesAndRepeatability) {
    for (int play = 0; play < 3; ++play)
        for (int voices : {1, 2}) {
            const Settings s = {{"TYPE", 5 + play}, {"KEYS", play}, {"VOICES", voices}, {"TURBO", 0.8}, {"POPS", 1}, {"STARTER", play == 1 ? 0.2 : 0.0}, {"MOVE", play == 2 ? 3 : 0}, {"PACK", 1}, {"IDLE TIME", 0.3}, {"INERTIA", 0.2}};
            const auto ref = phrase<MotorEngine>(s, 256);
            for (unsigned block : {1u, 7u, 64u, 480u}) {
                const double d = difference(ref, phrase<MotorEngine>(s, block));
                if (d >= 1.0e-5) std::printf("  keys %d voices %d block %u differs by %g\n", play, voices, block, d);
                ZERO_CHECK(d < 1.0e-5); // compilers may reorder sums in vectorised loops
            }
        }
    // Notes differ from each other, renders after reset() do not.
    M rig(kTuned + Settings{{"RELEASE", 0.02}});
    const auto one = rig.note(45, 0.5).l;
    rig.e.noteOff(45);
    rig.render(1.0);
    const auto two = rig.note(45, 0.5).l;
    rig.e.reset();
    const auto again = rig.note(45, 0.5).l;
    ZERO_CHECK(difference(one, two) > 0.01);
    ZERO_CHECK(difference(one, again) == 0.0);
}

ZERO_TEST(Rotor, BlockSizeInstancesAndRepeatability) {
    for (int model = 0; model < 10; ++model) {
        const Settings s = {{"MODEL", model}, {"KEYS", model & 1}, {"VOICES", (model >> 1) & 1 ? 2 : 1}, {"SURGE", 0.4}, {"SRG RATE", 6}, {"SRG SHAPE", model % 4}, {"MOVE", model % 4}, {"SPIN UP", 0.1}, {"SPIN DOWN", 0.3}};
        const auto ref = phrase<RotorEngine>(s, 256);
        for (unsigned block : {1u, 7u, 480u}) {
            const double d = difference(ref, phrase<RotorEngine>(s, block));
            if (d != 0.0) std::printf("  model %d block %u differs by %g\n", model, block, d);
            ZERO_CHECK(d < 1.0e-5);
        }
    }
    R rig({{"MODEL", kHeli}, {"NOTE OFF", 0}, {"RELEASE", 0.02}});
    const auto one = rig.note(45, 0.5).l;
    rig.e.noteOff(45);
    rig.render(1.0);
    const auto two = rig.note(45, 0.5).l;
    rig.e.reset();
    const auto again = rig.note(45, 0.5).l;
    ZERO_CHECK(difference(one, two) > 0.01);
    ZERO_CHECK(difference(one, again) == 0.0);
}

ZERO_TEST(Rotor, NothingClicksWhenANoteStartsOrEnds) {
    // Largest sample step just after note-on and note-off, against the loudest
    // step of the held sound.
    const auto check = [](auto& rig, const char* who, int id) {
        const auto held = rig.note(57, 1.0);
        rig.e.noteOff(57);
        const auto tail = rig.render(3.0);
        const auto step = [](const std::vector<float>& x, std::size_t a, std::size_t b) { float m = 0; for (std::size_t i = a + 1; i < std::min(b, x.size()); ++i) m = std::max(m, std::fabs(x[i] - x[i - 1])); return m; };
        const float normal = std::max(0.02f, step(held.l, 8820, held.l.size()));
        const float on = std::fabs(held.l[0]), off = step(tail.l, 0, 2205);
        const bool events = std::string(who) == "rotor" && (id == kHeli || id == kSteam || id == kTrain || id == kPress);
        if (on > 0.02f || (off > 1.3f * normal && !events)) std::printf("  %s %d: first sample %.3f, release step %.3f, held %.3f\n", who, id, on, off, normal);
        ZERO_CHECK(on <= 0.02f);
        ZERO_CHECK(events || off <= 1.3f * normal); // a slap or a joint may fall into the release
    };
    for (int model = 0; model < 10; ++model) for (int off : {0, 1}) { R rig({{"MODEL", model}, {"NOTE OFF", off}, {"SPIN UP", 0.005}, {"SPIN DOWN", 0.4}}); check(rig, "rotor", model); }
    for (int type = 0; type < kTypes; ++type) for (int off : {0, 1}) { M rig({{"TYPE", type}, {"NOTE OFF", off}, {"POPS", 0}, {"KEYS", 0}}); check(rig, "motor", type); }
}
