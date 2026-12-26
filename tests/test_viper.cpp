// ZERO-OS — character tests for the VIPER and HYPERSAW engines: pitch, wave
// morph, hard sync, FM, filters, saturation, unison, glide, modulation, the
// saw stack and the pump are measured on rendered audio, not just "it sounds".
#include "core/engine_registry.h"
#include "dsp/shaper.h"
#include "engines/hypersaw_engine.h"
#include "engines/viper_engine.h"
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

struct Audio { std::vector<float> l, r; };

// A fresh engine with parameters set by display name, in real units.
template <typename Engine>
struct Rig {
    Engine e;
    explicit Rig(const Settings& s = {}) {
        ZERO_CHECK(e.initialize(kSr, 256));
        for (const auto& kv : s) set(kv.first, kv.second);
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
        std::vector<float> l(256), r(256);
        for (int left = static_cast<int>(seconds * kSr); left > 0; left -= 256) {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e.process(l.data(), r.data(), 256);
            a.l.insert(a.l.end(), l.begin(), l.end());
            a.r.insert(a.r.end(), r.begin(), r.end());
        }
        return a;
    }
    Audio note(int n, double seconds, float velocity = 1.0f) {
        e.noteOn(n, velocity);
        return render(seconds);
    }
};

using V = Rig<ViperEngine>;
using H = Rig<HypersawEngine>;

// Bare oscillator 2 through an open filter; tests add what they need.
const Settings kBare = {{"SUB", 0},        {"OSC BAL", 1},   {"CUTOFF", 18000}, {"RESO", 0},    {"TYPE 1", 2},
                        {"FILT BAL", 0},   {"HEAT", 0},      {"ENV>FILT", 0},   {"KEY TRACK", 0}, {"VEL>FILT", 0},
                        {"FINE 2", 0},     {"PUNCH", 0},     {"SUSTAIN", 1},    {"MODE", 1},    {"WIDTH", 0}};

Settings operator+(Settings a, const Settings& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

double noteHz(double n) { return 440.0 * std::pow(2.0, (n - 69.0) / 12.0); }

double tone(const std::vector<float>& x, double hz, std::size_t from = 11025, std::size_t count = 22050) {
    double re = 0.0, im = 0.0, sum = 0.0;
    for (std::size_t i = 0; i < count && from + i < x.size(); ++i) {
        const double w = 0.42 - 0.5 * std::cos(2.0 * M_PI * i / count) + 0.08 * std::cos(4.0 * M_PI * i / count);
        re += w * x[from + i] * std::cos(2.0 * M_PI * hz * i / kSr);
        im += w * x[from + i] * std::sin(2.0 * M_PI * hz * i / kSr);
        sum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / sum;
}

double rms(const std::vector<float>& x, double from = 0.0, double to = 1e9) {
    const std::size_t a = static_cast<std::size_t>(from * kSr), b = std::min(x.size(), static_cast<std::size_t>(std::min(to, 1e4) * kSr));
    double s = 0.0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return b > a ? std::sqrt(s / static_cast<double>(b - a)) : 0.0;
}
double db(double x) { return 20.0 * std::log10(std::max(x, 1e-9)); }

// Frequency near `guess` with the strongest tone, to about 0.5 cent.
double peakHz(const std::vector<float>& x, double guess, double cents = 60.0, std::size_t from = 11025, std::size_t count = 22050) {
    double best = guess, level = 0.0;
    for (double step : {8.0, 2.0, 0.5}) {
        const double centre = best;
        const double span = step == 8.0 ? cents : step * 8.0;
        for (double c = -span; c <= span; c += step) {
            const double f = centre * std::pow(2.0, c / 1200.0), a = tone(x, f, from, count);
            if (a > level) { level = a; best = f; }
        }
    }
    return best;
}
double centsOff(double hz, double ref) { return 1200.0 * std::log2(hz / ref); }

// Brightness: RMS of the first difference over RMS (Hz-like, amplitude free).
double brightness(const std::vector<float>& x, double from, double to) {
    const std::size_t a = static_cast<std::size_t>(from * kSr) + 1, b = std::min(x.size(), static_cast<std::size_t>(to * kSr));
    double d = 0.0, s = 0.0;
    for (std::size_t i = a; i < b; ++i) {
        const double v = x[i] - x[i - 1];
        d += v * v;
        s += static_cast<double>(x[i]) * x[i];
    }
    return std::sqrt(d / std::max(s, 1e-12)) * kSr / (2.0 * M_PI);
}

double correlation(const Audio& a, double from) {
    double ll = 0, rr = 0, lr = 0;
    for (std::size_t i = static_cast<std::size_t>(from * kSr); i < a.l.size(); ++i) {
        ll += a.l[i] * a.l[i]; rr += a.r[i] * a.r[i]; lr += a.l[i] * a.r[i];
    }
    return lr / std::sqrt(ll * rr + 1e-20);
}

float biggestStep(const std::vector<float>& x, double from, double to) {
    float m = 0.0f;
    for (std::size_t i = static_cast<std::size_t>(from * kSr) + 1; i < std::min(x.size(), static_cast<std::size_t>(to * kSr)); ++i)
        m = std::max(m, std::fabs(x[i] - x[i - 1]));
    return m;
}

template <typename Engine>
void checkPanelRules() {
    Engine e;
    ZERO_CHECK(e.info().tagline.size() <= 21 && !e.info().tagline.empty());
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
    for (std::size_t i = 0; i < groups.size(); ++i) // a page appears once
        for (std::size_t j = i + 1; j < groups.size(); ++j) ZERO_CHECK(groups[i].first != groups[j].first);
}

} // namespace

// --- VIPER -------------------------------------------------------------------

ZERO_TEST(Viper, PanelRulesAndMacroAliases) {
    checkPanelRules<ViperEngine>();
    V rig;
    rig.e.setParameter(23, 0.9f); // HEAT macro
    ZERO_CHECK_NEAR(rig.e.getParameter(ViperEngine::kHeat), 0.9f, 1e-6f);
    rig.cc(21, 127);
    ZERO_CHECK_NEAR(rig.e.getParameter(ViperEngine::kCutoff), 1.0f, 1e-6f);
}

ZERO_TEST(Viper, PitchIntervalAndFineTuning) {
    double worst = 0.0;
    for (int n : {28, 45, 69, 93}) {
        V rig(kBare);
        worst = std::max(worst, std::fabs(centsOff(peakHz(rig.note(n, 0.8).l, noteHz(n)), noteHz(n))));
    }
    std::printf("  worst pitch error %.2f cents\n", worst);
    ZERO_CHECK(worst < 2.5); // includes the +-1.4 cent analog drift
    V up(kBare + Settings{{"SEMI 2", 7}, {"FINE 2", 20}, {"WAVE 2", 0}});
    const double off = centsOff(peakHz(up.note(57, 0.8).l, noteHz(64)), noteHz(57));
    ZERO_CHECK(std::fabs(off - 720.0) < 3.0);
}

ZERO_TEST(Viper, WaveMorphGoesFromSineOverSawToPulse) {
    const auto harmonics = [](double wave, double pw) {
        V rig(kBare + Settings{{"WAVE 2", wave}, {"PW 2", pw}});
        const Audio a = rig.note(57, 0.8);
        const double f = peakHz(a.l, 220.0);
        const double h1 = tone(a.l, f);
        return std::vector<double>{tone(a.l, 2 * f) / h1, tone(a.l, 3 * f) / h1, h1};
    };
    const auto sine = harmonics(0.0, 0.0), saw = harmonics(0.5, 0.0), square = harmonics(1.0, 0.0), thin = harmonics(1.0, 0.8);
    std::printf("  h2/h1 h3/h1: sine %.4f %.4f saw %.3f %.3f square %.4f %.3f thin pulse %.3f %.3f\n", sine[0], sine[1], saw[0],
                saw[1], square[0], square[1], thin[0], thin[1]);
    ZERO_CHECK(sine[0] < 0.003 && sine[1] < 0.003);
    ZERO_CHECK_NEAR(saw[0], 0.5, 0.03);
    ZERO_CHECK_NEAR(saw[1], 1.0 / 3.0, 0.03);
    ZERO_CHECK(square[0] < 0.02);
    ZERO_CHECK_NEAR(square[1], 1.0 / 3.0, 0.03);
    ZERO_CHECK(thin[0] > 0.8); // a narrow pulse has almost flat harmonics
    // MORPH moves both waves: from the saw centre to the same extremes.
    V morph(kBare + Settings{{"MORPH", -1}});
    const Audio m = morph.note(57, 0.8);
    ZERO_CHECK(tone(m.l, 440.0) / tone(m.l, 220.0) < 0.01);
}

ZERO_TEST(Viper, HardSyncLocksToOsc1AndSweepsAFormant) {
    // Osc 2 is a tritone and a bit above: free-running it is inharmonic,
    // synced every partial falls on a multiple of osc 1.
    const auto run = [](bool sync, double semi) {
        V rig(kBare + Settings{{"SYNC", sync ? 1.0 : 0.0}, {"SEMI 2", semi}, {"FINE 2", 30}});
        return rig.note(57, 0.8).l;
    };
    const auto offGrid = [](const std::vector<float>& x) { // energy between the harmonics of 220 Hz
        double e = 0.0, on = 0.0;
        for (int k = 1; k < 40; ++k) {
            on += std::pow(tone(x, 220.0 * k), 2.0);
            for (double d : {0.3, 0.5, 0.7}) e += std::pow(tone(x, 220.0 * (k + d)), 2.0);
        }
        return 10.0 * std::log10(e / on);
    };
    const auto synced = run(true, 6);
    std::printf("  energy off the harmonic grid: synced %.1f dB, free %.1f dB\n", offGrid(synced), offGrid(run(false, 6)));
    ZERO_CHECK(offGrid(synced) < -38.0);
    // The strongest harmonic follows osc 2's own frequency.
    const auto formant = [](const std::vector<float>& x) {
        int best = 1;
        double level = 0.0;
        for (int k = 1; k < 16; ++k) if (tone(x, 220.0 * k) > level) { level = tone(x, 220.0 * k); best = k; }
        return best;
    };
    const int low = formant(run(true, 0)), high = formant(run(true, 24));
    std::printf("  strongest harmonic at 0 st: %d, at 24 st: %d\n", low, high);
    ZERO_CHECK(low == 1 && high >= 3 && high <= 5);
}

ZERO_TEST(Viper, SyncAndFmEdgesAreBandLimited) {
    // Energy of the partials folded at Nyquist, against a plain saw of the
    // same engine: the corrected edges must not alias more than a few dB worse.
    const auto alias = [](const Settings& extra) {
        V rig(kBare + extra);
        const Audio a = rig.note(93, 0.8);
        const double f = peakHz(a.l, noteHz(93), 6.0);
        double on = 0.0, folded = 0.0;
        for (int k = 1; k * f < kSr / 2; ++k) on += std::pow(tone(a.l, k * f), 2.0);
        for (int k = static_cast<int>(kSr / 2 / f) + 1; k < 40; ++k) folded += std::pow(tone(a.l, std::fabs(kSr * std::round(k * f / kSr) - k * f)), 2.0);
        return 10.0 * std::log10(folded / on);
    };
    const double saw = alias({}), sync = alias({{"SYNC", 1}, {"SEMI 2", 7}}), fm = alias({{"FM 1>2", 0.35}});
    std::printf("  folded energy: saw %.1f dB, sync %.1f dB, FM %.1f dB\n", saw, sync, fm);
    ZERO_CHECK(saw < -30.0 && sync < saw + 6.0 && fm < saw + 8.0);
}

ZERO_TEST(Viper, FmAddsSidebandsAndKeepsThePitch) {
    const auto h3 = [](double amount) {
        V rig(kBare + Settings{{"WAVE 2", 0}, {"SEMI 2", 0}, {"FM 1>2", amount}});
        const Audio a = rig.note(57, 0.8);
        ZERO_CHECK(std::fabs(centsOff(peakHz(a.l, 220.0), 220.0)) < 2.5);
        double s = 0.0;
        for (int k = 3; k < 12; ++k) s += std::pow(tone(a.l, 220.0 * k), 2.0);
        return 10.0 * std::log10(s / std::pow(tone(a.l, 220.0), 2.0));
    };
    const double low = h3(0.1), high = h3(0.5);
    std::printf("  harmonics 3..11 over the fundamental: FM 0.1 %.1f dB, FM 0.5 %.1f dB\n", low, high);
    ZERO_CHECK(high > low + 20.0);
}

ZERO_TEST(Viper, FilterTypesHaveTheirSlopesAndTrackTheKey) {
    // White-ish source: a narrow pulse at 55 Hz. Attenuation of 1.76 kHz with
    // the cutoff at 440 Hz (two octaves), relative to an open filter.
    const auto level = [](double type, double cutoff, double hz) {
        V rig(kBare + Settings{{"WAVE 2", 1}, {"PW 2", 0.9}, {"TYPE 1", type}, {"CUTOFF", cutoff}});
        return tone(rig.note(33, 0.8).l, hz);
    };
    const double open = level(2, 18000, 1760.0);
    const double ladder = db(level(0, 440, 1760.0) / open), lp12 = db(level(2, 440, 1760.0) / open);
    const double hp12 = db(level(4, 1760, 440.0) / level(2, 18000, 440.0));
    std::printf("  two octaves out: ladder %.1f dB, LP12 %.1f dB, HP12 %.1f dB\n", ladder, lp12, hp12);
    ZERO_CHECK(ladder < -40.0 && ladder > -56.0);
    ZERO_CHECK(lp12 < -20.0 && lp12 > -30.0);
    ZERO_CHECK(hp12 < -20.0 && hp12 > -30.0);
    // Key tracking at 100 %: the same harmonic balance two octaves higher.
    const auto ratio = [](double track, int note) {
        V rig(kBare + Settings{{"TYPE 1", 0}, {"CUTOFF", 880}, {"KEY TRACK", track}});
        const Audio a = rig.note(note, 0.8);
        const double f = peakHz(a.l, noteHz(note));
        return db(tone(a.l, 4 * f) / tone(a.l, f));
    };
    ZERO_CHECK(std::fabs(ratio(1.0, 48) - ratio(1.0, 72)) < 1.5);
    ZERO_CHECK(ratio(0.0, 48) > ratio(0.0, 72) + 20.0);
}

ZERO_TEST(Viper, FilterEnvelopeSweepsAndSustainSlopeDrifts) {
    const auto at = [](double slope, double t, double window = 0.2) {
        V rig(kBare + Settings{{"TYPE 1", 0}, {"CUTOFF", 200}, {"ENV>FILT", 0.6}, {"F.DECAY", 0.2}, {"F.SUSTAIN", 0.5}, {"F.SLOPE", slope}});
        const Audio a = rig.note(45, 3.0);
        return brightness(a.l, t, t + window);
    };
    const double early = at(0.0, 0.0, 0.05), hold = at(0.0, 1.0), late = at(0.0, 2.6), up = at(0.6, 2.6), down = at(-0.6, 2.6);
    std::printf("  brightness: attack %.0f, sustain %.0f, 2.6 s flat %.0f, rising %.0f, falling %.0f\n", early, hold, late, up, down);
    ZERO_CHECK(early > 1.4 * hold);
    ZERO_CHECK(std::fabs(late / hold - 1.0) < 0.1);
    ZERO_CHECK(up > 1.3 * late && down < 0.8 * late);
}

ZERO_TEST(Viper, HeatBetweenTheFiltersAddsHarmonicsNotLevel) {
    const auto run = [](double curve, double heat) {
        V rig(kBare + Settings{{"WAVE 2", 0}, {"CURVE", curve}, {"HEAT", heat}});
        return rig.note(57, 0.8).l;
    };
    const auto clean = run(0, 0);
    ZERO_CHECK(tone(clean, 660.0) / tone(clean, 220.0) < 0.003);
    for (int curve = 0; curve < 6; ++curve) {
        const auto hot = run(curve, 0.8);
        double odd = 0, even = 0;
        for (int k = 2; k < 14; ++k) (k & 1 ? odd : even) += std::pow(tone(hot, 220.0 * k), 2.0);
        const double base = std::pow(tone(hot, 220.0), 2.0);
        std::printf("  curve %d: level %+.1f dB, odd %.1f dB, even %.1f dB\n", curve, db(rms(hot, 0.3) / rms(clean, 0.3)),
                    10 * std::log10(odd / base), 10 * std::log10(even / base));
        ZERO_CHECK(std::fabs(db(rms(hot, 0.3) / rms(clean, 0.3))) < 7.0);
        // Everything that is not the fundamental (CRUSH adds inharmonic grit).
        const double total = std::pow(rms(hot, 0.3), 2.0), dirt = total - 0.5 * base;
        ZERO_CHECK(dirt > 0.02 * total);
        if (curve == static_cast<int>(dsp::ShaperCurve::Soft)) ZERO_CHECK(even < 0.001 * odd);
        if (curve == static_cast<int>(dsp::ShaperCurve::Diode) || curve == static_cast<int>(dsp::ShaperCurve::Rectify)) ZERO_CHECK(even > 0.02 * base);
        double mean = 0.0;
        for (std::size_t i = 22050; i < 22050 + 8820; ++i) mean += hot[i]; // 44 whole periods
        ZERO_CHECK(std::fabs(mean / 8820.0) < 5e-3);
    }
    // Serial: filter 2 sits after the drive and tames what it creates.
    V open(kBare + Settings{{"WAVE 2", 0}, {"HEAT", 0.8}, {"FILT BAL", 1}, {"CUT 2 OFS", 0}});
    V closed(kBare + Settings{{"WAVE 2", 0}, {"HEAT", 0.8}, {"FILT BAL", 1}, {"CUTOFF", 4000}, {"CUT 2 OFS", -48}});
    ZERO_CHECK(brightness(closed.note(57, 0.8).l, 0.3, 0.7) < 0.7 * brightness(open.note(57, 0.8).l, 0.3, 0.7));
}

ZERO_TEST(Viper, ShaperOversamplingRemovesFoldedHarmonics) {
    // 5 kHz sine clipped hard: the 5th and 7th harmonics (25, 35 kHz) fold to
    // 19.1 and 9.1 kHz. Compare with the same curve at the base rate.
    dsp::ShaperStage stage;
    stage.set(dsp::ShaperCurve::Hard, 0.7f, 1.0f / 44100.0f, 1.0f / 16.0f);
    const float drive = 1.0f + 0.7f * (3.0f + 21.0f * 0.49f);
    std::vector<float> os(33075), naive(33075);
    for (std::size_t i = 0; i < os.size(); i += 15) {
        for (std::size_t j = 0; j < 15; ++j) {
            const float s = 0.4f * static_cast<float>(std::sin(2.0 * M_PI * 5000.0 * (i + j) / kSr));
            os[i + j] = s;
            naive[i + j] = dsp::shapeHard(s * drive);
        }
        stage.process(&os[i], 15);
    }
    const double a = db(tone(os, 9100.0) / tone(os, 5000.0)), b = db(tone(naive, 9100.0) / tone(naive, 5000.0));
    std::printf("  7th harmonic folded to 9.1 kHz: %.1f dB oversampled, %.1f dB without\n", a, b);
    ZERO_CHECK(a < b - 25.0);
}

ZERO_TEST(Viper, RoutingSplitSendsEachOscillatorToItsOwnFilterAndSide) {
    V rig(kBare + Settings{{"OSC BAL", 0.5}, {"WAVE 1", 0}, {"WAVE 2", 0}, {"SEMI 2", 19}, {"ROUTING", 2}, {"FILT BAL", 0.5}, {"WIDTH", 1}});
    const Audio a = rig.note(57, 0.8);
    const double hi = noteHz(76);
    ZERO_CHECK(tone(a.l, 220.0) > 1.8 * tone(a.r, 220.0));
    ZERO_CHECK(tone(a.r, hi) > 1.8 * tone(a.l, hi));
    // Filter 2 an octave-wide step below removes osc 2 only.
    V dark(kBare + Settings{{"OSC BAL", 0.5}, {"WAVE 1", 0}, {"WAVE 2", 0}, {"SEMI 2", 19}, {"ROUTING", 2}, {"FILT BAL", 0.5}, {"CUTOFF", 2000}, {"CUT 2 OFS", -48}});
    const Audio d = dark.note(57, 0.8);
    ZERO_CHECK(tone(d.l, hi) < 0.05 * tone(d.l, 220.0));
}

ZERO_TEST(Viper, UnisonStacksVoicesWideAndLimitsPolyphony) {
    const auto voices = [](double unison) {
        V rig(Settings{{"UNISON", unison}});
        for (int n : {40, 47, 52, 56, 59, 64, 68, 71}) rig.e.noteOn(n, 0.8f);
        rig.render(0.1);
        return rig.e.activeVoiceCount();
    };
    ZERO_CHECK(voices(0) == 6 && voices(1) == 4 && voices(2) == 2 && voices(3) == 2 && voices(4) == 1 && voices(5) == 1);
    const Settings two = {{"MODE", 1}, {"UNISON", 3}, {"UNI DETUN", 0.6}, {"WIDTH", 1}};
    V wide(two), mono(two + Settings{{"WIDTH", 0}}), single(Settings{{"MODE", 1}, {"WIDTH", 0}});
    const Audio a = wide.note(57, 1.5), b = mono.note(57, 1.5), c = single.note(57, 1.5);
    std::printf("  L/R correlation wide %.2f, narrow %.2f; level vs one voice %+.1f dB\n", correlation(a, 0.3), correlation(b, 0.3),
                db(rms(b.l, 0.3) / rms(c.l, 0.3)));
    ZERO_CHECK(correlation(a, 0.3) < 0.8 && correlation(b, 0.3) > 0.999);
    ZERO_CHECK(std::fabs(db(rms(b.l, 0.3) / rms(c.l, 0.3))) < 4.0);
}

ZERO_TEST(Viper, GlideAndLegato) {
    const Settings lead = kBare + Settings{{"WAVE 2", 0}, {"GLIDE", 0.4}, {"DECAY", 0.15}, {"SUSTAIN", 0.3}};
    const auto pitchAfter = [&](double mode, bool overlap, double t) {
        V rig(lead + Settings{{"MODE", mode}});
        rig.note(57, 0.5);
        if (!overlap) { rig.e.noteOff(57); rig.render(0.02); }
        rig.e.noteOn(69, 1.0f);
        const Audio a = rig.render(1.2);
        return centsOff(peakHz(a.l, noteHz(69.0 - 6.0), 900.0, static_cast<std::size_t>(t * kSr), 2205), noteHz(57));
    };
    const double early = pitchAfter(2, true, 0.02), late = pitchAfter(2, true, 0.9), detached = pitchAfter(2, false, 0.02);
    std::printf("  legato glide: %.0f cents after 45 ms, %.0f at the end; detached %.0f\n", early, late, detached);
    ZERO_CHECK(early > 150.0 && early < 950.0);
    ZERO_CHECK(std::fabs(late - 1200.0) < 15.0 && std::fabs(detached - 1200.0) < 60.0);
    // LEGATO keeps the envelope at its sustain level, MONO restarts it.
    const auto second = [&](double mode) {
        V rig(lead + Settings{{"MODE", mode}});
        const double held = rms(rig.note(57, 0.8).l, 0.6);
        rig.e.noteOn(60, 1.0f);
        return rms(rig.render(0.05).l) / held;
    };
    const double mono = second(1), legato = second(2);
    std::printf("  second note over the held level: MONO %.2f, LEGATO %.2f\n", mono, legato);
    ZERO_CHECK(mono > 1.8 && legato < 1.25);
}

ZERO_TEST(Viper, PerformanceControllersAreMusical) {
    // Bend: +2 semitones. Wheel: vibrato. Pressure: opens the filter.
    V bend(kBare + Settings{{"WAVE 2", 0}});
    MidiEvent m;
    m.type = MidiEventType::PitchBend;
    m.pitchBend = 8191;
    bend.e.handleEvent(m);
    ZERO_CHECK(std::fabs(centsOff(peakHz(bend.note(57, 0.8).l, noteHz(59)), noteHz(57)) - 200.0) < 3.0);
    V still(kBare + Settings{{"WAVE 2", 0}}), wheel(kBare + Settings{{"WAVE 2", 0}});
    wheel.cc(1, 127);
    ZERO_CHECK(tone(wheel.note(57, 0.8).l, 220.0) < 0.9 * tone(still.note(57, 0.8).l, 220.0)); // energy moved to sidebands
    const Settings dark = kBare + Settings{{"TYPE 1", 0}, {"CUTOFF", 300}};
    V soft(dark), pressed(dark);
    m = MidiEvent{};
    m.type = MidiEventType::ChannelPressure;
    m.data1 = 127;
    pressed.e.handleEvent(m);
    ZERO_CHECK(brightness(pressed.note(45, 0.8).l, 0.3, 0.7) > 1.3 * brightness(soft.note(45, 0.8).l, 0.3, 0.7));
    V a, b;
    const Audio loud = a.note(48, 0.5, 1.0f), quiet = b.note(48, 0.5, 0.3f);
    ZERO_CHECK(rms(loud.l) > 1.8 * rms(quiet.l));
    ZERO_CHECK(brightness(loud.l, 0.0, 0.3) > 1.1 * brightness(quiet.l, 0.0, 0.3));
}

ZERO_TEST(Viper, ModulationSlotsReachTheirDestinations) {
    // LFO 2 at 4 Hz on AMP: tremolo. Envelope on PITCH 2: starts high.
    V trem(kBare + Settings{{"L2 RATE", 4}, {"A SOURCE", 2}, {"A DEST", 12}, {"A AMOUNT", 1}});
    const Audio t = trem.note(57, 1.5);
    double lo = 1e9, hi = 0.0;
    for (double s = 0.5; s < 1.2; s += 0.02) { const double v = rms(t.l, s, s + 0.02); lo = std::min(lo, v); hi = std::max(hi, v); }
    ZERO_CHECK(hi > 6.0 * lo);
    V zap(kBare + Settings{{"WAVE 2", 0}, {"F.DECAY", 0.3}, {"F.SUSTAIN", 0}, {"A SOURCE", 3}, {"A DEST", 1}, {"A AMOUNT", 0.5}});
    const Audio z = zap.note(57, 1.5);
    ZERO_CHECK(centsOff(peakHz(z.l, 220.0 * 1.5, 1200.0, 0, 1024), 220.0) > 500.0);
    ZERO_CHECK(std::fabs(centsOff(peakHz(z.l, 220.0, 60.0, 44100, 16384), 220.0)) < 5.0);
}

ZERO_TEST(Viper, NoClicksOnRetriggerStealOrRelease) {
    const Settings smooth = kBare + Settings{{"WAVE 2", 0}, {"ATTACK", 0.01}, {"RELEASE", 0.05}, {"MODE", 0}};
    V rig(smooth);
    const float plain = biggestStep(rig.note(45, 0.5).l, 0.1, 0.5); // slope of the sine itself
    rig.e.noteOn(45, 1.0f);                                          // retrigger
    const float again = biggestStep(rig.render(0.2).l, 0.0, 0.2);
    for (int n : {46, 47, 48, 49, 50}) rig.e.noteOn(n, 0.02f);
    rig.render(0.3);
    rig.e.noteOn(52, 1.0f); // steals the oldest voice
    const float steal = biggestStep(rig.render(0.3).l, 0.0, 0.3);
    rig.e.handleEvent([] { MidiEvent e; e.type = MidiEventType::NoteOff; e.data1 = 52; return e; }());
    const float off = biggestStep(rig.render(0.2).l, 0.0, 0.2);
    std::printf("  biggest step: held %.4f, retrigger %.4f, steal %.4f, release %.4f\n", plain, again, steal, off);
    ZERO_CHECK(again < 2.0f * plain && steal < 3.0f * plain && off < 2.5f * plain);
}

// --- HYPERSAW ----------------------------------------------------------------

namespace {
// One raw 7-saw stack: no layer, open filters, no envelopes in the way.
const Settings kStack = {{"LAYER", 0},     {"HP FREQ", 20},  {"HP RESO", 0},  {"CUTOFF", 18000}, {"RESO", 0},  {"DRIVE", 0},
                         {"ENV>FILT", 0},  {"KEY TRACK", 0}, {"VEL>FILT", 0}, {"PUNCH", 0},      {"SUSTAIN", 1}};
} // namespace

ZERO_TEST(Hypersaw, PanelRulesAndMacroAliases) {
    checkPanelRules<HypersawEngine>();
    H rig;
    rig.e.setParameter(24, 0.7f);
    ZERO_CHECK_NEAR(rig.e.getParameter(HypersawEngine::kPump), 0.7f, 1e-6f);
}

ZERO_TEST(Hypersaw, StackBlockRenderMatchesPerSampleAndPowerIsConstant) {
    using namespace dsp;
    for (unsigned count : {1u, 3u, 5u, 7u, 9u}) {
        SuperSaw<9> a;
        NoiseGen n;
        n.seed(3);
        a.randomize(n);
        SuperSaw<9> b = a;
        double err = 0.0;
        for (int blk = 0; blk < 500; ++blk) {
            a.set(200.0f + 0.3f * static_cast<float>(blk), 0.5f, 0.8f, 0.9f, count, 1.0f / 44100.0f);
            b.set(200.0f + 0.3f * static_cast<float>(blk), 0.5f, 0.8f, 0.9f, count, 1.0f / 44100.0f);
            float l[16] = {}, r[16] = {};
            b.addStereo(l, r, 16, 1.0f);
            for (int i = 0; i < 16; ++i) {
                float x, y;
                a.next(x, y);
                err = std::max<double>(err, std::fabs(x - l[i]) + std::fabs(y - r[i]));
            }
        }
        ZERO_CHECK(err < 2e-6);
    }
    double lo = 1e9, hi = -1e9;
    for (double saws : {0.0, 2.0, 3.0})
        for (double mix : {0.0, 0.5, 1.0}) {
            H rig(kStack + Settings{{"SAWS", saws}, {"SAW MIX", mix}, {"DETUNE", 0.7}});
            const Audio a = rig.note(57, 4.0);
            const double level = db(std::sqrt(0.5 * (std::pow(rms(a.l, 0.3), 2) + std::pow(rms(a.r, 0.3), 2))));
            lo = std::min(lo, level);
            hi = std::max(hi, level);
        }
    std::printf("  level over saw count and mix: %.1f .. %.1f dB\n", lo, hi);
    ZERO_CHECK(hi - lo < 2.0);
}

ZERO_TEST(Hypersaw, DetuneSpreadsSevenLinesAndTheKnobIsProgressive) {
    // At the 8th harmonic the seven saws are far enough apart to be counted.
    H rig(kStack + Settings{{"DETUNE", 0.55}, {"SAW MIX", 1.0}, {"WIDTH", 0}});
    const Audio a = rig.note(57, 6.5);
    std::vector<double> level;
    for (double c = -45.0; c <= 45.0; c += 0.5) level.push_back(tone(a.l, 8.0 * 220.0 * std::pow(2.0, c / 1200.0), 11025, 262144));
    const double top = *std::max_element(level.begin(), level.end());
    int lines = 0;
    double first = 0.0, last = 0.0;
    for (std::size_t i = 1; i + 1 < level.size(); ++i)
        if (level[i] > 0.25 * top && level[i] >= level[i - 1] && level[i] > level[i + 1]) {
            const double c = -45.0 + 0.5 * static_cast<double>(i);
            if (lines++ == 0) first = c;
            last = c;
        }
    std::printf("  %d lines between %.1f and %.1f cents\n", lines, first, last);
    ZERO_CHECK(lines == 7);
    ZERO_CHECK(first < -18.0 && first > -32.0 && last > 18.0 && last < 32.0);
    float before = -1.0f;
    for (int i = 0; i <= 20; ++i) {
        const float d = dsp::SuperSaw<7>::detuneCurve(static_cast<float>(i) / 20.0f);
        ZERO_CHECK(d > before);
        before = d;
    }
    ZERO_CHECK(dsp::SuperSaw<7>::detuneCurve(0.5f) < 0.15f); // half travel stays musical
}

ZERO_TEST(Hypersaw, WidthPhaseModeAndHighPass) {
    H wide(kStack + Settings{{"WIDTH", 1}}), narrow(kStack + Settings{{"WIDTH", 0}});
    const double cw = correlation(wide.note(57, 2.0), 0.3), cn = correlation(narrow.note(57, 2.0), 0.3);
    std::printf("  L/R correlation: wide %.2f, narrow %.3f\n", cw, cn);
    ZERO_CHECK(cw < 0.75 && cn > 0.9999);
    // RESET plays the same attack every time, RANDOM never does.
    const auto twice = [](double mode) {
        H rig(kStack + Settings{{"PHASE", mode}, {"RELEASE", 0.01}, {"VEL>AMP", 1}});
        rig.e.noteOn(33, 0.01f); // keeps the engine awake, so its state runs on
        const auto bed = rig.render(0.1);
        const auto hit = [&](int n) { rig.e.noteOn(n, 1.0f); const Audio a = rig.render(0.03); rig.e.noteOff(n); rig.render(0.2); return a; };
        const Audio a = hit(69), b = hit(69);
        double num = 0, da = 0, dbb = 0;
        for (std::size_t i = 0; i < a.l.size(); ++i) { num += a.l[i] * b.l[i]; da += a.l[i] * a.l[i]; dbb += b.l[i] * b.l[i]; }
        return num / std::sqrt(da * dbb);
    };
    ZERO_CHECK(twice(1) > 0.98);
    ZERO_CHECK(twice(0) < 0.9);
    // The tracked high-pass removes what lies under the note.
    H rumble(kStack + Settings{{"LAYER", 1}, {"LYR LEVEL", 0.5}}), clean(kStack + Settings{{"LAYER", 1}, {"LYR LEVEL", 0.5}, {"HP FREQ", 600}});
    const Audio r = rumble.note(57, 1.0), c = clean.note(57, 1.0);
    ZERO_CHECK(tone(r.l, 110.0) > 0.05);
    ZERO_CHECK(db(tone(c.l, 110.0) / tone(r.l, 110.0)) < -18.0);
}

ZERO_TEST(Hypersaw, LayersAndPitchEnvelope) {
    const auto level = [](double layer, double hz) {
        H rig(kStack + Settings{{"LAYER", layer}, {"LYR LEVEL", 0.8}, {"DETUNE", 0}, {"LYR DETUN", 0}});
        return tone(rig.note(57, 0.8).l, hz);
    };
    const double off = level(0, 110.0);
    for (double k : {1.0, 2.0, 3.0}) ZERO_CHECK(level(k, 110.0) > 0.03 && level(k, 110.0) > 20.0 * off);
    ZERO_CHECK(level(4, noteHz(64)) > 20.0 * level(0, noteHz(64)));
    for (double amount : {-12.0, 12.0}) {
        H rig(kStack + Settings{{"SAWS", 0}, {"SAW MIX", 0}, {"P.ENV AMT", amount}, {"P.ENV TIM", 0.3}});
        const Audio a = rig.note(57, 1.5);
        const double early = centsOff(peakHz(a.l, 220.0 * std::pow(2.0, amount / 24.0), 900.0, 0, 1500), 220.0);
        std::printf("  pitch envelope %+.0f st: %.0f cents in the attack\n", amount, early);
        ZERO_CHECK(amount > 0 ? early > 500.0 : early < -500.0);
        ZERO_CHECK(std::fabs(centsOff(peakHz(a.l, 220.0, 60.0, 33075, 22050), 220.0)) < 3.0);
    }
}

ZERO_TEST(Hypersaw, PumpDucksAndGatesAtItsOwnRate) {
    const auto levels = [](const Settings& extra) { // RMS every 10 ms over 4 s
        H rig(kStack + Settings{{"SAWS", 0}, {"SAW MIX", 0}, {"PUMP RATE", 2}} + extra);
        const Audio a = rig.note(69, 4.0);
        std::vector<double> v;
        for (int i = 0; i < 400; ++i) v.push_back(rms(a.l, i * 0.01, i * 0.01 + 0.01));
        return v;
    };
    const auto dips = [](const std::vector<double>& v, double threshold) { // falling crossings
        const double top = *std::max_element(v.begin(), v.end());
        int n = 0;
        for (std::size_t i = 6; i < v.size(); ++i) n += v[i - 1] > threshold * top && v[i] <= threshold * top;
        return n;
    };
    const auto flat = levels({}), duck = levels({{"PUMP", 0.9}, {"PUMP MODE", 0}}), gate = levels({{"PUMP", 1}, {"PUMP MODE", 1}, {"PUMP LEN", 0.4}}),
               roll = levels({{"PUMP", 1}, {"PUMP MODE", 3}, {"PUMP LEN", 0.6}});
    std::printf("  dips in 4 s: flat %d, duck %d, gate %d, 3-3-2 %d; duck floor %.1f dB\n", dips(flat, 0.5), dips(duck, 0.5), dips(gate, 0.5),
                dips(roll, 0.5), db(*std::min_element(duck.begin() + 50, duck.end()) / *std::max_element(duck.begin(), duck.end())));
    ZERO_CHECK(dips(flat, 0.5) == 0);
    ZERO_CHECK(dips(duck, 0.5) >= 7 && dips(duck, 0.5) <= 8);    // 2 Hz
    ZERO_CHECK(dips(gate, 0.5) >= 31 && dips(gate, 0.5) <= 32);  // sixteenths of a 2 Hz beat
    ZERO_CHECK(dips(roll, 0.5) >= 11 && dips(roll, 0.5) <= 12);  // six hits per four beats
    ZERO_CHECK(*std::min_element(duck.begin() + 50, duck.end()) < 0.2 * *std::max_element(duck.begin(), duck.end()));
}

ZERO_TEST(Hypersaw, PolyphonyVoiceStealAndMonoLegato) {
    H rig(kStack);
    for (int i = 0; i < 12; ++i) rig.e.noteOn(40 + 3 * i, 0.6f);
    rig.render(0.1);
    ZERO_CHECK(rig.e.activeVoiceCount() == HypersawEngine::kVoices);
    H lead(kStack + Settings{{"MODE", 2}, {"GLIDE", 0.4}, {"SAWS", 0}, {"SAW MIX", 0}});
    lead.note(57, 0.4);
    lead.e.noteOn(69, 1.0f);
    const Audio a = lead.render(1.2);
    const double early = centsOff(peakHz(a.l, noteHz(63), 900.0, 882, 2205), 220.0);
    const double late = centsOff(peakHz(a.l, noteHz(69), 60.0, 30000, 20000), 220.0);
    std::printf("  glide: %.0f cents after 45 ms, %.0f at the end\n", early, late);
    ZERO_CHECK(early > 150.0 && early < 950.0 && std::fabs(late - 1200.0) < 5.0);
    ZERO_CHECK(lead.e.activeVoiceCount() == 1);
}

// Parameter locks of a sequencer arrive together with the note they are meant
// for: GLIDE switched on with the second note must already bend that note.
ZERO_TEST(Viper, SettingSentWithANoteBelongsToThatNote) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const char* id : {"viper", "hypersaw"}) {
        double difference = 0.0, power = 0.0;
        std::vector<float> plain, locked;
        for (std::vector<float>* out : {&plain, &locked}) {
            auto e = EngineRegistry::instance().create(id);
            ZERO_CHECK(e && e->initialize(44100.0, 256));
            std::vector<float> l(256), r(256);
            const auto run = [&](int blocks, std::vector<float>* keep) {
                for (int b = 0; b < blocks; ++b) {
                    std::fill(l.begin(), l.end(), 0.0f);
                    std::fill(r.begin(), r.end(), 0.0f);
                    e->process(l.data(), r.data(), 256);
                    if (keep) keep->insert(keep->end(), l.begin(), l.end());
                }
            };
            run(8, nullptr);
            e->noteOn(48, 0.9f, 0);
            run(40, nullptr);
            e->noteOff(48, 0);
            run(400, nullptr);
            if (out == &locked)
                for (const ParameterDescriptor& d : e->parameterDescriptors())
                    if (d.name == "GLIDE") e->setParameter(d.id, 0.7f);
            e->noteOn(72, 0.9f, 0);
            run(12, out); // 70 ms
        }
        for (std::size_t i = 0; i < plain.size(); ++i) {
            difference += static_cast<double>(plain[i] - locked[i]) * (plain[i] - locked[i]);
            power += static_cast<double>(plain[i]) * plain[i];
        }
        std::printf("  %s: difference %.2f of the signal\n", id, difference / power);
        ZERO_CHECK(difference > 0.5 * power); // another pitch, not a slightly different start
    }
}
