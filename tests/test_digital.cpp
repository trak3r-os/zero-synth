// ZERO-OS — character tests for the sample, modelling and chip engines
// (digital, layered_pcm, padsynth, physical, plaits and the six Felucca
// ports) and for the DSP they share: table_synth, modal_bank, string_loop and
// stereo_ladder. They measure what the parameters promise: pitch, decay,
// formants, width, damping, loudness.
#include "core/engine_registry.h"
#include "dsp/modal_bank.h"
#include "dsp/stereo_ladder.h"
#include "dsp/string_loop.h"
#include "dsp/table_synth.h"
#include "engines/physical_engine.h"
#include "engines/plaits_engine.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace zero;
using namespace zero::dsp;

namespace {

constexpr double kSr = 44100.0;
constexpr double kTau = 6.283185307179586;
using Settings = std::initializer_list<std::pair<ParameterId, float>>; // real units

struct Stereo { std::vector<float> l, r; };

std::unique_ptr<SynthEngine> make(const char* id, Settings settings = {}) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create(id);
    e->initialize(kSr, 256);
    for (const auto& s : settings)
        for (const ParameterDescriptor& d : e->parameterDescriptors())
            if (d.id == s.first) e->setParameter(d.id, mapRealToNormalized(d, s.second));
    return e;
}

void run(SynthEngine& e, Stereo& out, double seconds) {
    const unsigned blocks = static_cast<unsigned>(seconds * kSr / 256.0);
    for (unsigned b = 0; b < blocks; ++b) {
        const std::size_t at = out.l.size();
        out.l.resize(at + 256, 0.0f);
        out.r.resize(at + 256, 0.0f);
        e.process(out.l.data() + at, out.r.data() + at, 256);
    }
}
Stereo hold(SynthEngine& e, std::initializer_list<int> notes, double seconds, float velocity = 0.9f) {
    Stereo s;
    run(e, s, 0.02); // smoothed parameters settle
    s = Stereo{};
    for (int n : notes) e.noteOn(n, velocity);
    run(e, s, seconds);
    return s;
}

double rms(const std::vector<float>& x, double from = 0.0, double to = 1.0e9) {
    const std::size_t a = static_cast<std::size_t>(from * kSr), b = std::min(x.size(), static_cast<std::size_t>(std::min(to, 1000.0) * kSr));
    double s = 0.0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(std::max<std::size_t>(1, b - a)));
}
double db(double x) { return 20.0 * std::log10(x + 1.0e-12); }

// Amplitude at one frequency, Hann window over [from, to) seconds.
double tone(const std::vector<float>& x, double hz, double from = 0.0, double to = 1.0e9) {
    const std::size_t a = static_cast<std::size_t>(from * kSr), b = std::min(x.size(), static_cast<std::size_t>(std::min(to, 1000.0) * kSr));
    double re = 0.0, im = 0.0, sum = 0.0;
    for (std::size_t i = a; i < b; ++i) {
        const double w = 0.5 - 0.5 * std::cos(kTau * static_cast<double>(i - a) / static_cast<double>(b - a));
        re += w * x[i] * std::cos(kTau * hz * static_cast<double>(i) / kSr);
        im += w * x[i] * std::sin(kTau * hz * static_cast<double>(i) / kSr);
        sum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / sum;
}
// Distance in cents from `hz` to the strongest tone within +-100 cents.
double centsOff(const std::vector<float>& x, double hz, double from, double to) {
    double best = 0.0, at = 0.0;
    for (double c = -100.0; c <= 100.0; c += 2.0) {
        const double m = tone(x, hz * std::pow(2.0, c / 1200.0), from, to);
        if (m > best) { best = m; at = c; }
    }
    return at;
}
double hz(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }

// Energy between two frequencies, summed over a third-octave-ish grid.
double band(const std::vector<float>& x, double lo, double hi, double from, double to) {
    double s = 0.0;
    for (double f = lo; f < hi; f *= 1.012) { const double m = tone(x, f, from, to); s += m * m; }
    return s;
}
double correlation(const Stereo& s, double from) {
    double ll = 1.0e-12, rr = 1.0e-12, lr = 0.0;
    for (std::size_t i = static_cast<std::size_t>(from * kSr); i < s.l.size(); ++i) {
        ll += static_cast<double>(s.l[i]) * s.l[i];
        rr += static_cast<double>(s.r[i]) * s.r[i];
        lr += static_cast<double>(s.l[i]) * s.r[i];
    }
    return lr / std::sqrt(ll * rr);
}

const char* const kAll[] = {"digital", "layered_pcm", "padsynth", "physical", "plaits", "analog", "phase", "lofi", "trio", "noise", "wheel"};
const char* const kPorts[] = {"analog", "phase", "lofi", "trio", "noise", "wheel"};
constexpr ParameterId kStack = 32, kDetune = 33, kSpread = 34; // of the ports

} // namespace

// --- shared DSP ----------------------------------------------------------------

ZERO_TEST(Timbre, TableSynthPlacesPartials) {
    TablePairSynth synth(10);
    synth.begin(10);
    synth.partial(0, 3, 1.0f, 0.0f);
    synth.partial(0, 40, 0.5f, 0.25f);
    synth.partial(1, 7, 1.0f, 0.0f);
    LoopTable a, b;
    synth.finish(a, b, 3, 1.0f, 1.0f, 0.25f);
    // Read one loop of 1024 samples at unit speed and look at its spectrum.
    auto bin = [](const std::vector<float>& x, int k) {
        double re = 0.0, im = 0.0;
        for (std::size_t i = 0; i < x.size(); ++i) {
            re += x[i] * std::cos(kTau * k * static_cast<double>(i) / static_cast<double>(x.size()));
            im += x[i] * std::sin(kTau * k * static_cast<double>(i) / static_cast<double>(x.size()));
        }
        return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(x.size());
    };
    LoopReader ra, rb;
    ra.set(a, 1.0f / 1024.0f);
    rb.set(b, 1.0f / 1024.0f);
    std::vector<float> xa(1024), xb(1024);
    for (unsigned i = 0; i < 1024; ++i) { xa[i] = ra.linear(i << 22); xb[i] = rb.linear(i << 22); }
    ZERO_CHECK_NEAR(rms(xa), 0.25, 0.003);
    ZERO_CHECK_NEAR(rms(xb), 0.25, 0.003);
    ZERO_CHECK_NEAR(bin(xa, 40) / bin(xa, 3), 0.5, 0.005);
    ZERO_CHECK(bin(xa, 7) < 1.0e-3 && bin(xb, 3) < 1.0e-3); // the two tables of a pair do not leak
    // Played seven octaves up, the level read no longer holds partial 40.
    LoopReader high;
    high.set(a, 1.0f / 40.0f);
    std::vector<float> xh(1000);
    for (unsigned i = 0; i < 1000; ++i) xh[i] = high.linear(static_cast<std::uint32_t>(i * (4294967296.0 / 40.0)));
    ZERO_CHECK(tone(xh, 3.0 * kSr / 40.0) > 0.2);
    ZERO_CHECK(rms(xh) < 1.02 * tone(xh, 3.0 * kSr / 40.0)); // nothing folded back next to it
}

ZERO_TEST(Timbre, ModalBankPitchAndDecay) {
    ModalBank<4> bank;
    bank.setCount(2);
    bank.setMode(0, static_cast<float>(440.0 / kSr), static_cast<float>(0.5 * kSr), 1.0f);
    bank.setMode(1, 0.1f, 0.0f, 0.0f);
    std::vector<float> x(44100, 0.0f), other(44100, 0.0f), in(256, 0.0f);
    in[0] = 1.0f;
    for (unsigned at = 0; at + 256 <= x.size(); at += 256) bank.process(at == 0 ? in.data() : nullptr, &x[at], &other[at], 256);
    ZERO_CHECK_NEAR(centsOff(x, 440.0, 0.0, 0.4), 0.0, 2.0);
    // -60 dB after 0.5 s means -24 dB every 0.2 s.
    ZERO_CHECK_NEAR(db(rms(x, 0.30, 0.32) / rms(x, 0.10, 0.12)), -24.0, 0.3);
    ZERO_CHECK(!bank.ringing()); // and it stops costing CPU
}

ZERO_TEST(Timbre, StringLoopInTuneInAllShapes) {
    for (float note : {31.0f, 45.0f, 60.0f, 79.0f})
        for (auto shape : {std::pair<float, float>{0.0f, 0.0f}, {0.7f, 0.0f}, {0.0f, 0.8f}}) { // plain, stiff, buzzing
            auto string = std::make_unique<StringLoop>();
            string->reset();
            const float f = noteToHz(note) / 44100.0f;
            NoiseGen rng;
            std::vector<float> x(44100, 0.0f);
            float in[16], z[16];
            const unsigned burst = static_cast<unsigned>(1.0f / f) / 16u + 1u;
            for (unsigned at = 0; at + 16 <= x.size(); at += 16) {
                string->set(f, 20.0f, 3.0f * 44100.0f, shape.first, shape.second, 0.3f, 1.0f / 16.0f);
                for (float& s : in) s = 0.2f * rng.next();
                string->process(at / 16 < burst ? in : nullptr, &x[at], z, 16);
            }
            const double off = centsOff(x, noteToHz(note), 0.1, 0.9);
            if (std::fabs(off) > 10.0) std::printf("  note %.0f stiff %.1f buzz %.1f: %.0f cents\n", note, shape.first, shape.second, off);
            ZERO_CHECK(std::fabs(off) <= 10.0);
        }
}

ZERO_TEST(Timbre, StereoLadderIsTheLadder) {
    for (LadderMode mode : {LadderMode::Lp24, LadderMode::Lp12, LadderMode::Bp12, LadderMode::Hp24}) {
        LadderFilter left, right;
        StereoLadder pair, single;
        NoiseGen rng;
        double worst = 0.0;
        for (unsigned t = 0; t < 400; ++t) {
            const float cut = 200.0f + 40.0f * static_cast<float>(t % 100), res = 0.9f;
            left.set(cut, res, 1.0f / 44100.0f, 1.0f / 16.0f);
            right.set(cut, res, 1.0f / 44100.0f, 1.0f / 16.0f);
            pair.set(cut, res, 1.0f / 44100.0f, 1.0f / 16.0f);
            single.set(cut, res, 1.0f / 44100.0f, 1.0f / 16.0f);
            float l[16], r[16], m[16], a[16], b[16];
            for (unsigned i = 0; i < 16; ++i) {
                l[i] = m[i] = rng.next();
                r[i] = 0.3f * rng.next();
                a[i] = left.process(l[i], mode);
                b[i] = right.process(r[i], mode);
            }
            pair.process(l, r, 16, mode);
            single.process(m, nullptr, 16, mode);
            for (unsigned i = 0; i < 16; ++i)
                worst = std::max({worst, std::fabs(static_cast<double>(l[i]) - a[i]), std::fabs(static_cast<double>(r[i]) - b[i]),
                                  std::fabs(static_cast<double>(m[i]) - a[i])});
        }
        ZERO_CHECK(worst < 1.0e-4);
    }
}

// --- all of them ---------------------------------------------------------------

ZERO_TEST(Timbre, PanelPagesAndTaglines) {
    for (const char* id : kAll) {
        auto e = make(id);
        ZERO_CHECK(!e->info().tagline.empty() && e->info().tagline.size() <= 21);
        std::set<std::pair<std::string, std::string>> names;
        for (const ParameterDescriptor& d : e->parameterDescriptors()) {
            const bool macro = d.id >= 21 && d.id <= 24;
            if (!macro && (d.group.empty() || d.name.size() > 10)) std::printf("  %s: %s\n", id, d.name.c_str());
            ZERO_CHECK(macro || (!d.group.empty() && d.name.size() <= 10));
            ZERO_CHECK(macro || names.insert({d.group, d.name}).second); // no two alike on a page
        }
    }
}

ZERO_TEST(Timbre, DefaultPatchesEquallyLoud) {
    for (const char* id : kAll) {
        auto e = make(id);
        const Stereo s = hold(*e, {57}, 0.6);
        double loud = 0.0; // loudest 0.1 s
        for (double t = 0.0; t < 0.5; t += 0.1) loud = std::max(loud, rms(s.l, t, t + 0.1));
        std::printf("  %-12s %.1f dBFS\n", id, db(loud));
        ZERO_CHECK(db(loud) > -23.0 && db(loud) < -11.0);
    }
}

// --- digital -------------------------------------------------------------------

ZERO_TEST(Timbre, DigitalVowelMovesTheFormants) {
    // AEIOU: 0 = A (first formant about 800 Hz), 0.5 = I (first about 300, second above 2 kHz).
    auto spectrum = [](float vowel, float shift) {
        auto e = make("digital", {{21, vowel}, {11, shift}, {41, 1.0f}});
        const Stereo s = hold(*e, {36}, 0.6);
        return std::pair<double, double>{band(s.l, 600, 1000, 0.1, 0.6) / band(s.l, 200, 420, 0.1, 0.6),
                                         band(s.l, 1900, 3000, 0.1, 0.6) / band(s.l, 900, 1700, 0.1, 0.6)};
    };
    const auto a = spectrum(0.0f, 0.0f), i = spectrum(0.5f, 0.0f);
    ZERO_CHECK(a.first > 6.0 * i.first);   // energy at 800 Hz against 300 Hz
    ZERO_CHECK(i.second > 3.0 * a.second); // the I has its second formant up high
    ZERO_CHECK(spectrum(0.0f, -10.0f).first < 0.5 * a.first); // FORMANT moves them, not the pitch
}

ZERO_TEST(Timbre, DigitalBreathAndUnison) {
    auto noise = [](float breath) { // level between the harmonics of a held note
        auto e = make("digital", {{7, breath}, {41, 1.0f}, {5, 1.0f}});
        const Stereo s = hold(*e, {57}, 0.8);
        double off = 0.0, on = 0.0;
        for (int k = 2; k < 12; ++k) { on += tone(s.l, 220.0 * k, 0.2, 0.8); off += tone(s.l, 220.0 * (k + 0.5), 0.2, 0.8); }
        return off / on;
    };
    ZERO_CHECK(noise(0.8f) > 5.0 * noise(0.0f));
    auto width = [](float unison) {
        auto e = make("digital", {{0x0F, unison}, {41, 1.0f}});
        return correlation(hold(*e, {57}, 1.0), 0.3);
    };
    ZERO_CHECK(width(0.0f) > 0.999); // one voice: mono
    ZERO_CHECK(width(4.0f) < 0.8);   // seven: wide
}

// --- layered_pcm ---------------------------------------------------------------

ZERO_TEST(Timbre, LayeredCentsAreCents) {
    // Only layer B, 700 cents up: a fifth. (The old engine shifted it by octaves.)
    auto e = make("layered_pcm", {{3, 1.0f}, {4, 700.0f}, {31, 13.0f}});
    const Stereo s = hold(*e, {57}, 0.8);
    ZERO_CHECK(std::fabs(centsOff(s.l, 220.0 * std::pow(2.0, 7.0 / 12.0), 0.2, 0.8)) < 12.0);
}

ZERO_TEST(Timbre, LayeredHitsAndRing) {
    auto start = [](float hit) {
        auto e = make("layered_pcm", {{40, hit}, {42, 1.0f}, {10, 0.4f}});
        return rms(hold(*e, {60}, 0.3).l, 0.0, 0.03);
    };
    const double none = start(0.0f);
    for (int h = 1; h < 16; ++h) ZERO_CHECK(start(static_cast<float>(h)) > 3.0 * none); // every transient speaks before the slow loop
    // Ring modulation: two layers a fifth apart add their sum and difference.
    auto partial = [](float ring) {
        auto e = make("layered_pcm", {{30, 10.0f}, {31, 10.0f}, {33, 7.0f}, {50, ring}});
        const Stereo s = hold(*e, {69}, 0.8);
        return tone(s.l, 220.0, 0.2, 0.8) / rms(s.l, 0.2, 0.8); // 440 * 3/2 - 440
    };
    ZERO_CHECK(partial(1.0f) > 4.0 * partial(0.0f));
}

// --- padsynth ------------------------------------------------------------------

ZERO_TEST(Timbre, PadTablesDifferAndSpreadIsWide) {
    // The strongest partial and the brightness differ from table to table.
    auto bright = [](float table) {
        auto e = make("padsynth", {{30, table}, {21, 0.0f}, {4, 0.005f}, {22, 1.0f}, {3, 0.0f}});
        const Stereo s = hold(*e, {48}, 1.0);
        return band(s.l, 1500, 6000, 0.3, 1.0) / band(s.l, 100, 1000, 0.3, 1.0);
    };
    const double choir = bright(2.0f), metal = bright(8.0f), hollow = bright(4.0f);
    ZERO_CHECK(metal > 1.5 * choir);
    ZERO_CHECK(metal > 1.5 * hollow);
    auto e = make("padsynth", {{23, 1.0f}, {4, 0.005f}});
    ZERO_CHECK(correlation(hold(*e, {60}, 1.5), 0.3) < 0.5);
}

// --- physical ------------------------------------------------------------------

ZERO_TEST(Timbre, PhysicalDamperStopsTheRing) {
    for (float model : {0.0f, 1.0f, 2.0f}) {
        auto tail = [&](float release) { // level 0.4 s after key-up, against before
            auto e = make("physical", {{phys_param::kModel, model}, {phys_param::kDecay, 0.02f}, {phys_param::kRelease, release}});
            Stereo s = hold(*e, {57}, 0.3);
            const double before = rms(s.l, 0.2, 0.3);
            e->noteOff(57);
            s = Stereo{};
            run(*e, s, 0.5);
            return db(rms(s.l, 0.4, 0.5) / before);
        };
        ZERO_CHECK(tail(0.15f) < -50.0);
        ZERO_CHECK(tail(12.0f) > -20.0);
    }
}

ZERO_TEST(Timbre, PhysicalInTuneAndBowed) {
    for (float model : {0.0f, 2.0f})
        for (float structure : {0.0f, 0.28f, 0.8f})
            for (int note : {40, 64}) {
                auto e = make("physical", {{phys_param::kModel, model}, {phys_param::kStructure, structure}, {phys_param::kDecay, 0.1f}});
                const double off = centsOff(hold(*e, {note}, 0.8).l, hz(note), 0.05, 0.75);
                if (std::fabs(off) > 10.0) std::printf("  model %.0f structure %.2f note %d: %.0f cents\n", model, structure, note, off);
                ZERO_CHECK(std::fabs(off) <= 10.0);
            }
    auto e = make("physical", {{phys_param::kModel, 2.0f}, {phys_param::kExciter, 3.0f}, {phys_param::kBow, 0.8f}, {phys_param::kDecay, 0.6f}});
    const Stereo s = hold(*e, {50}, 2.5);
    ZERO_CHECK(db(rms(s.l, 0.5, 1.0)) > -26.0);
    ZERO_CHECK_NEAR(db(rms(s.l, 2.0, 2.5) / rms(s.l, 0.5, 1.0)), 0.0, 3.0); // bowed for as long as it is held
}

// --- plaits --------------------------------------------------------------------

ZERO_TEST(Timbre, PlaitsModelsLevelAndTuned) {
    double lo = 100.0, hi = -100.0;
    for (float model : {0.0f, 1.0f, 2.0f}) {
        auto e = make("plaits", {{plaits_param::kModel, model}, {plaits_param::kMorph, 0.7f}});
        const double level = db(rms(hold(*e, {57}, 0.4).l));
        lo = std::min(lo, level);
        hi = std::max(hi, level);
    }
    std::printf("  plaits models %.1f..%.1f dBFS\n", lo, hi);
    ZERO_CHECK(hi - lo < 9.0);
    // Upstream's stiff string is 90 cents sharp at C2, its bars up to 13 semitones flat.
    for (float model : {0.0f, 1.0f})
        for (float harmonics : {0.1f, 0.5f, 0.8f})
            for (int note : {36, 60}) {
                auto e = make("plaits", {{plaits_param::kModel, model}, {plaits_param::kHarmonics, harmonics}, {plaits_param::kMorph, 0.8f}, {plaits_param::kTimbre, 0.3f}});
                const double off = centsOff(hold(*e, {note}, 0.8).l, hz(note), 0.05, 0.75);
                if (std::fabs(off) > 10.0) std::printf("  model %.0f harmonics %.1f note %d: %.0f cents\n", model, harmonics, note, off);
                ZERO_CHECK(std::fabs(off) <= 10.0);
            }
}

// Equal strokes on a string must come out equally strong, although each one is
// a new burst of noise.
ZERO_TEST(Timbre, PluckedStringsAreEven) {
    for (const char* id : {"plaits", "physical"}) {
        const bool plaits = std::string(id) == "plaits";
        auto e = plaits ? make(id, {{plaits_param::kModel, 0.0f}}) : make(id, {{phys_param::kModel, 2.0f}});
        for (int note : {28, 40, 46, 57}) {
            double lo = 1.0e9, hi = -1.0e9;
            for (int i = 0; i < 10; ++i) {
                const Stereo s = hold(*e, {note}, 0.3);
                e->noteOff(note);
                Stereo rest;
                run(*e, rest, 2.0);
                lo = std::min(lo, db(rms(s.l)));
                hi = std::max(hi, db(rms(s.l)));
            }
            printf("    %s note %d: strokes %.1f..%.1f dBFS\n", id, note, lo, hi);
            ZERO_CHECK(hi - lo < 3.0);
        }
    }
}

// The pick works on bars and heads too, not only on strings.
ZERO_TEST(Timbre, PhysicalPickPlaysEveryObject) {
    using namespace phys_param;
    for (float model : {0.0f, 1.0f, 2.0f}) {
        auto strike = make("physical", {{kModel, model}});
        auto pick = make("physical", {{kModel, model}, {kExciter, 2.0f}});
        const double a = db(rms(hold(*strike, {57}, 0.4).l)), b = db(rms(hold(*pick, {57}, 0.4).l));
        printf("    model %.0f: strike %.1f dBFS, pick %.1f dBFS\n", static_cast<double>(model), a, b);
        ZERO_CHECK(std::fabs(a - b) < 8.0);
    }
}

// A dense cloud has no constant offset: DRIVE makes it louder, not quieter.
ZERO_TEST(Timbre, PlaitsDenseCloudDrives) {
    using namespace plaits_param;
    double level[2];
    for (int k = 0; k < 2; ++k) {
        auto e = make("plaits", {{kModel, 2.0f}, {kTimbre, 1.0f}, {kMorph, 0.5f}, {kDrive, 0.7f * static_cast<float>(k)}});
        level[k] = db(rms(hold(*e, {57}, 1.0).l, 0.3));
    }
    printf("    dense cloud: clean %.1f dBFS, driven %.1f dBFS\n", level[0], level[1]);
    ZERO_CHECK(level[1] > level[0]);
}

ZERO_TEST(Timbre, PlaitsCourseDustAndDecay) {
    using namespace plaits_param;
    auto second = [](float course) { // a fifth above the note
        auto e = make("plaits", {{kModel, 1.0f}, {kHarmonics, 0.28f}, {kMorph, 0.8f}, {kCourse, course}});
        const Stereo s = hold(*e, {57}, 0.6);
        return tone(s.l, 330.0, 0.05, 0.6) / tone(s.l, 220.0, 0.05, 0.6);
    };
    ZERO_CHECK(second(0.0f) < 0.05 && second(3.0f) > 0.2);
    for (float model : {0.0f, 1.0f}) {
        auto level = [&](float exciter) { // 2 s into a note that would have died away
            auto e = make("plaits", {{kModel, model}, {kMorph, 0.3f}, {kExciter, exciter}, {kDust, 0.9f}});
            return db(rms(hold(*e, {60}, 2.0).l, 1.7, 2.0));
        };
        ZERO_CHECK(level(0.0f) < -50.0 && level(1.0f) > -30.0);
        auto after = [&](float decay) {
            auto e = make("plaits", {{kModel, model}, {kMorph, 0.9f}, {kDecay, decay}});
            Stereo s = hold(*e, {60}, 0.3);
            e->noteOff(60);
            s = Stereo{};
            run(*e, s, 0.6);
            return db(rms(s.l, 0.5, 0.6));
        };
        ZERO_CHECK(after(0.0f) < -70.0 && after(1.0f) > -35.0); // DECAY works in every model now
    }
}

// --- the six ports -------------------------------------------------------------

ZERO_TEST(Timbre, PortsStackAndSpread) {
    for (const char* id : kPorts) {
        auto plain = make(id);
        const Stereo mono = hold(*plain, {57}, 0.5);
        for (std::size_t i = 0; i < mono.l.size(); ++i) ZERO_CHECK(mono.l[i] == mono.r[i]); // neutral by default
        auto stacked = make(id, {{kStack, 2.0f}, {kDetune, 25.0f}, {kSpread, 1.0f}});
        const Stereo wide = hold(*stacked, {57}, 1.5);
        const double c = correlation(wide, 0.3), change = db(rms(wide.l, 0.3) / rms(mono.l, 0.3));
        if (c >= 0.7 || std::fabs(change) >= 5.0) std::printf("  %s correlation %.2f level %+.1f dB\n", id, c, change);
        ZERO_CHECK(c < 0.7);
        ZERO_CHECK(std::fabs(change) < 5.0);
    }
    // A minor chord from one key.
    auto e = make("analog", {{1, 3.0f}, {2, 0.0f}, {kStack, 8.0f}, {kDetune, 0.0f}});
    const Stereo s = hold(*e, {57}, 0.8);
    for (int n : {57, 60, 64, 69}) ZERO_CHECK(tone(s.l, hz(n), 0.1, 0.8) > 0.02);
    ZERO_CHECK(tone(s.l, hz(61), 0.1, 0.8) < 0.003);
    ZERO_CHECK(e->activeVoiceCount() == 1);
}

ZERO_TEST(Timbre, PortsLadderAndModulation) {
    for (const char* id : kPorts) {
        auto level = [&](float type, float env) {
            auto e = make(id, {{40, type}, {41, 300.0f}, {42, 0.0f}, {43, 0.0f}, {50, env}, {52, 0.15f}, {53, 0.0f}, {11, 127.0f}});
            const Stereo s = hold(*e, {69}, 0.7);
            return std::pair<double, double>{band(s.l, 3000, 9000, 0.0, 0.1), band(s.l, 3000, 9000, 0.4, 0.7)};
        };
        const auto open = level(0.0f, 0.0f), closed = level(1.0f, 0.0f), swept = level(1.0f, 5.0f);
        ZERO_CHECK(closed.second < 0.01 * open.second);  // 24 dB/oct, three octaves below
        ZERO_CHECK(swept.first > 20.0 * closed.first);   // the envelope opens it
        ZERO_CHECK(swept.second < 0.1 * open.second);    // and it closes again
    }
    // GLIDE: a legato note slides instead of jumping.
    auto e = make("analog", {{1, 3.0f}, {30, 2.0f}, {31, 0.6f}});
    Stereo s = hold(*e, {45}, 0.3);
    e->noteOn(69, 0.9f);
    s = Stereo{};
    run(*e, s, 2.5);
    ZERO_CHECK(tone(s.l, 440.0, 0.0, 0.1) < 0.02);
    ZERO_CHECK(tone(s.l, 440.0, 2.0, 2.5) > 0.05);
}

ZERO_TEST(Timbre, PortsEndWithoutClick) {
    // The fastest release still fades over a quantum: no step at the end.
    for (const char* id : {"analog", "phase", "trio"}) {
        auto e = make(id, {{1, 3.0f}, {12, 0.0f}, {5, 127.0f}, {6, 0.0f}});
        Stereo s = hold(*e, {45}, 0.4);
        float steady = 0.0f;
        for (std::size_t i = 8820; i + 1 < s.l.size(); ++i) steady = std::max(steady, std::fabs(s.l[i + 1] - s.l[i]));
        e->noteOff(45);
        const std::size_t from = s.l.size() - 1;
        run(*e, s, 0.1);
        float step = 0.0f;
        for (std::size_t i = from; i + 1 < s.l.size(); ++i) step = std::max(step, std::fabs(s.l[i + 1] - s.l[i]));
        if (step >= 1.6f * steady + 0.02f) std::printf("  %s step %.3f steady %.3f\n", id, step, steady);
        ZERO_CHECK(step < 1.6f * steady + 0.02f);
        ZERO_CHECK(rms(s.l, 0.47, 0.5) < 1.0e-4);
    }
}
