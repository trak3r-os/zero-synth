// ZERO-OS — character tests for the BEATBOX drum machine, the SOLINE string
// machine and the two string-machine effects: measured pitch, spectrum,
// envelopes, choke groups and stereo image rather than "it makes sound".
#include "core/engine_registry.h"
#include "dsp/string_fx.h"
#include "engines/beatbox_engine.h"
#include "engines/drum_engine.h"
#include "engines/soline_engine.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace zero;

namespace {

constexpr float kSr = 44100.0f;

struct Stereo {
    std::vector<float> l, r;
    std::vector<float> mid() const {
        std::vector<float> m(l.size());
        for (std::size_t i = 0; i < l.size(); ++i) m[i] = 0.5f * (l[i] + r[i]);
        return m;
    }
};

template <typename Engine>
void setReal(Engine& e, ParameterId id, float real) {
    for (const auto& d : e.parameterDescriptors())
        if (d.id == id) e.setParameter(id, mapRealToNormalized(d, real));
}

void run(SynthEngine& e, Stereo& out, float seconds) {
    constexpr unsigned kBlock = 64;
    unsigned frames = static_cast<unsigned>(seconds * kSr) / kBlock * kBlock;
    const std::size_t start = out.l.size();
    out.l.resize(start + frames, 0.0f);
    out.r.resize(start + frames, 0.0f);
    for (unsigned i = 0; i < frames; i += kBlock) e.process(&out.l[start + i], &out.r[start + i], kBlock);
}

double rms(const std::vector<float>& x, float from, float to) {
    const std::size_t a = static_cast<std::size_t>(from * kSr), b = std::min(x.size(), static_cast<std::size_t>(to * kSr));
    double s = 0.0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(b > a ? b - a : 1));
}

float peak(const std::vector<float>& x, float from = 0.0f, float to = 1.0e9f) {
    float p = 0.0f;
    for (std::size_t i = static_cast<std::size_t>(from * kSr); i < x.size() && static_cast<float>(i) < to * kSr; ++i) p = std::max(p, std::fabs(x[i]));
    return p;
}

// Hann-windowed amplitude at one frequency.
double tone(const std::vector<float>& x, float from, float to, double hz) {
    const std::size_t a = static_cast<std::size_t>(from * kSr), b = std::min(x.size(), static_cast<std::size_t>(to * kSr));
    const double n = static_cast<double>(b - a), w = 2.0 * M_PI * hz / kSr;
    double re = 0.0, im = 0.0;
    for (std::size_t i = a; i < b; ++i) {
        const double t = static_cast<double>(i - a), h = 1.0 - std::cos(2.0 * M_PI * t / n);
        re += h * x[i] * std::cos(w * t);
        im += h * x[i] * std::sin(w * t);
    }
    return 2.0 * std::sqrt(re * re + im * im) / n;
}

// Strongest frequency in [lo, hi] (grid search, then refined).
double peakHz(const std::vector<float>& x, float from, float to, double lo, double hi) {
    double best = lo, level = -1.0, step = (hi - lo) / 200.0;
    for (int pass = 0; pass < 3; ++pass) {
        const double centre = best;
        const double a = pass == 0 ? lo : centre - 2.0 * step * 10.0, b = pass == 0 ? hi : centre + 2.0 * step * 10.0;
        if (pass > 0) level = -1.0;
        for (double f = std::max(1.0, a); f <= b; f += step) {
            const double v = tone(x, from, to, f);
            if (v > level) { level = v; best = f; }
        }
        step /= 10.0;
    }
    return best;
}

// Energy above (or below) a corner frequency, 24 dB/oct.
double band(const std::vector<float>& x, float from, float to, float hz, bool high) {
    dsp::SvfFilter f1, f2;
    f1.set(hz, 0.3f, 1.0f / kSr, 1.0f);
    f2.set(hz, 0.3f, 1.0f / kSr, 1.0f);
    const auto mode = high ? dsp::SvfMode::Hp : dsp::SvfMode::Lp;
    std::vector<float> y(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) y[i] = f2.process(f1.process(x[i] * 0.5f, mode), mode);
    return 2.0 * rms(y, from, to);
}

double correlation(const Stereo& s, float from, float to) {
    double lr = 0.0, ll = 0.0, rr = 0.0;
    for (std::size_t i = static_cast<std::size_t>(from * kSr); i < s.l.size() && static_cast<float>(i) < to * kSr; ++i) {
        lr += static_cast<double>(s.l[i]) * s.r[i];
        ll += static_cast<double>(s.l[i]) * s.l[i];
        rr += static_cast<double>(s.r[i]) * s.r[i];
    }
    return lr / std::sqrt(ll * rr + 1.0e-20);
}

// A kit without the random tolerances and the bus processing: pure voices.
BeatboxEngine plainKit(int kit) {
    namespace bp = beatbox_param;
    BeatboxEngine e;
    e.initialize(44100.0, 256);
    setReal(e, bp::kKit, static_cast<float>(kit));
    for (ParameterId id : {bp::kDrift, bp::kPunch, bp::kDrive, bp::kSpread, bp::kKickDrive}) setReal(e, id, 0.0f);
    return e;
}

Stereo hit(BeatboxEngine& e, int note, float velocity, float seconds) {
    Stereo s;
    e.noteOn(note, velocity);
    run(e, s, seconds);
    return s;
}

SolineEngine dryStrings() { // one viola register, no effects, no drift
    namespace sp = soline_param;
    SolineEngine e;
    e.initialize(44100.0, 256);
    for (ParameterId id : {sp::kCello, sp::kViolin, sp::kDetune, sp::kAge, sp::kEnsemble}) setReal(e, id, 0.0f);
    setReal(e, sp::kViola, 1.0f);
    setReal(e, sp::kAttack, 0.003f);
    e.reset(); // settle the smoothed parameters
    return e;
}

} // namespace

// --- BEATBOX --------------------------------------------------------------------

ZERO_TEST(Beatbox, EveryKeySoundsInEveryKit) {
    for (int kit = 0; kit < static_cast<int>(BeatboxEngine::Kit::kCount); ++kit) {
        BeatboxEngine e;
        e.initialize(44100.0, 256);
        setReal(e, beatbox_param::kKit, static_cast<float>(kit));
        for (int note = 0; note < 128; ++note) {
            e.reset();
            const auto s = hit(e, note, 0.9f, 0.25f);
            const float p = std::max(peak(s.l), peak(s.r));
            if (p < 0.08f || p > 1.0f) std::printf("  kit %d key %d: peak %.3f\n", kit, note, p);
            ZERO_CHECK(p >= 0.08f && p <= 1.0f);
        }
    }
}

ZERO_TEST(Beatbox, KickHasSubWeightSweepAndBeater) {
    auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K909));
    const auto x = hit(e, 36, 1.0f, 0.6f).mid();
    ZERO_CHECK(band(x, 0.0f, 0.5f, 120.0f, false) > 2.5 * band(x, 0.0f, 0.5f, 120.0f, true));
    // The body settles on its 51 Hz fundamental after starting far above it.
    ZERO_CHECK_NEAR(peakHz(x, 0.16f, 0.5f, 35.0, 90.0), 51.0, 2.5);
    ZERO_CHECK(peakHz(x, 0.003f, 0.025f, 60.0, 400.0) > 100.0);
    // Beater: the treble is concentrated in the first milliseconds.
    ZERO_CHECK(band(x, 0.0f, 0.006f, 2500.0f, true) > 12.0 * band(x, 0.05f, 0.1f, 2500.0f, true));
    ZERO_CHECK(peak(x) > 0.6f);
}

ZERO_TEST(Beatbox, LowKeysPlayAChromaticBass) {
    auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K808));
    for (int note : {4, 9, 16, 21}) {
        e.reset();
        const auto x = hit(e, note, 1.0f, 1.0f).mid();
        const double want = 440.0 * std::pow(2.0, (note + 24 - 69) / 12.0);
        const double got = peakHz(x, 0.25f, 1.0f, want * 0.8, want * 1.25);
        ZERO_CHECK_NEAR(1200.0 * std::log2(got / want), 0.0, 8.0); // cents
    }
}

ZERO_TEST(Beatbox, ClosedHatChokesOpenHat) {
    auto ring = [](bool choke) {
        auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K909));
        Stereo s;
        e.noteOn(46, 1.0f);
        run(e, s, 0.05f);
        if (choke) e.noteOn(42, 1.0f / 127.0f); // a ghost note: only the choke matters
        run(e, s, 0.15f);
        return rms(s.mid(), 0.1f, 0.15f);
    };
    ZERO_CHECK(ring(true) < 0.05 * ring(false));
}

ZERO_TEST(Beatbox, VelocityIsAccentInLevelAndTone) {
    auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K909));
    setReal(e, beatbox_param::kAccent, 1.0f);
    const auto loud = hit(e, 38, 1.0f, 0.4f).mid();
    e.reset();
    const auto soft = hit(e, 38, 0.35f, 0.4f).mid();
    const double a = rms(loud, 0.0f, 0.1f), b = rms(soft, 0.0f, 0.1f);
    ZERO_CHECK(a > 2.5 * b);
    ZERO_CHECK(band(loud, 0.0f, 0.1f, 4000.0f, true) / a > 1.15 * band(soft, 0.0f, 0.1f, 4000.0f, true) / b);
}

ZERO_TEST(Beatbox, KitsHaveTheirOwnCharacter) {
    // Decay time and brightness of kick and snare: no two kits may share both.
    struct Print { double kick, snare; };
    std::vector<Print> prints;
    for (int kit = 0; kit < static_cast<int>(BeatboxEngine::Kit::kCount); ++kit) {
        auto e = plainKit(kit);
        const auto k = hit(e, 36, 1.0f, 0.8f).mid();
        e.reset();
        const auto s = hit(e, 38, 1.0f, 0.5f).mid();
        prints.push_back({std::log(rms(k, 0.2f, 0.3f) / rms(k, 0.0f, 0.1f)), std::log(band(s, 0.0f, 0.2f, 3000.0f, true) / rms(s, 0.0f, 0.2f))});
    }
    for (std::size_t i = 0; i < prints.size(); ++i)
        for (std::size_t j = i + 1; j < prints.size(); ++j) {
            const double d = std::fabs(prints[i].kick - prints[j].kick) + std::fabs(prints[i].snare - prints[j].snare);
            if (d < 0.1) std::printf("  kits %zu and %zu are too close (%.3f)\n", i, j, d);
            ZERO_CHECK(d >= 0.1);
        }
}

ZERO_TEST(Beatbox, RestrikingARingingKickDoesNotCut) {
    auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K808));
    setReal(e, beatbox_param::kKickClick, 0.0f);
    Stereo s;
    e.noteOn(36, 1.0f);
    run(e, s, 0.1f + 0.0043f); // inside the ring, away from a zero crossing
    const std::size_t at = s.l.size();
    e.noteOn(36, 1.0f);
    run(e, s, 0.1f);
    ZERO_CHECK(std::fabs(s.l[at - 1]) > 0.05f);
    ZERO_CHECK(std::fabs(s.l[at] - s.l[at - 1]) < 0.03f);
}

ZERO_TEST(Beatbox, MasterSectionPumpCrushAndFilter) {
    namespace bp = beatbox_param;
    { // PUMP: the kick ducks a ringing crash.
        auto level = [](float pump) {
            auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K909));
            setReal(e, bp::kPump, pump);
            setReal(e, bp::kKickLevel, 0.0f);
            Stereo s;
            e.noteOn(49, 1.0f);
            run(e, s, 0.3f);
            e.noteOn(36, 1.0f);
            run(e, s, 0.1f);
            return rms(s.mid(), 0.31f, 0.36f);
        };
        ZERO_CHECK(level(1.0f) < 0.45 * level(0.0f));
    }
    { // FILTER: left closes the top, right removes the bottom.
        auto spectrum = [](float f, bool high) {
            auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K909));
            setReal(e, bp::kFilter, f);
            e.reset();
            return band(hit(e, 38, 1.0f, 0.3f).mid(), 0.0f, 0.2f, high ? 5000.0f : 250.0f, high);
        };
        ZERO_CHECK(spectrum(-0.7f, true) < 0.1 * spectrum(0.0f, true));
        ZERO_CHECK(spectrum(0.7f, false) < 0.2 * spectrum(0.0f, false));
    }
    { // CRUSH: at full setting the output sits on a coarse grid of held steps.
        auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K909));
        setReal(e, bp::kCrush, 1.0f);
        const auto x = hit(e, 36, 1.0f, 0.2f).l;
        unsigned held = 0;
        for (std::size_t i = 1; i < x.size(); ++i) held += std::fabs(x[i] - x[i - 1]) < 0.004f ? 1u : 0u; // the DC blocker droops slightly
        ZERO_CHECK(held > x.size() * 8u / 10u);
    }
}

ZERO_TEST(Beatbox, SpreadIsStereoButMonoCompatible) {
    auto wide = [](float spread) {
        auto e = plainKit(static_cast<int>(BeatboxEngine::Kit::K909));
        setReal(e, beatbox_param::kSpread, spread);
        e.reset();
        return hit(e, 39, 1.0f, 0.4f);
    };
    const auto a = wide(0.0f), b = wide(1.0f);
    ZERO_CHECK(correlation(a, 0.0f, 0.3f) > 0.999);
    ZERO_CHECK(correlation(b, 0.0f, 0.3f) < 0.8);
    ZERO_CHECK_NEAR(rms(b.mid(), 0.0f, 0.3f) / rms(a.mid(), 0.0f, 0.3f), 1.0, 0.05);
}

ZERO_TEST(Beatbox, TwelveDrumsSoundTogether) {
    BeatboxEngine e;
    e.initialize(44100.0, 256);
    for (int n : {36, 38, 39, 46, 49, 51, 57, 52, 53, 56, 47, 81}) e.noteOn(n, 1.0f);
    Stereo s;
    run(e, s, 0.02f);
    ZERO_CHECK(e.activeVoiceCount() == 12);
    ZERO_CHECK(peak(s.l) <= 1.0f && peak(s.r) <= 1.0f);
}

ZERO_TEST(Beatbox, EverySoundIsIndependentOfTheHostBlockSize) {
    // The generic stress test only plays key 48; drums differ per key.
    auto render = [](int kit, unsigned block) {
        BeatboxEngine e;
        e.initialize(44100.0, 4096);
        setReal(e, beatbox_param::kKit, static_cast<float>(kit));
        std::vector<float> out;
        for (int first = 24; first < 88; first += 8) {
            for (int n = first; n < first + 8; ++n) e.noteOn(n, 0.9f);
            std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
            for (unsigned i = 0; i < 4096; i += block) e.process(&l[i], &r[i], std::min(block, 4096u - i));
            out.insert(out.end(), l.begin(), l.end());
        }
        return out;
    };
    for (int kit = 0; kit < static_cast<int>(BeatboxEngine::Kit::kCount); ++kit) {
        const auto ref = render(kit, 4096), odd = render(kit, 7);
        double diff = 0.0, sum = 0.0;
        for (std::size_t i = 0; i < ref.size(); ++i) { diff += std::fabs(ref[i] - odd[i]); sum += std::fabs(ref[i]); }
        if (diff > 1.0e-4 * sum) std::printf("  kit %d: relative difference %.3g\n", kit, diff / sum);
        ZERO_CHECK(diff <= 1.0e-4 * sum);
    }
}

// --- DRUM ---------------------------------------------------------------------------

ZERO_TEST(Beatbox, HatsSpeakOverTheWholeToneRange) {
    // The low cut of a bright, short hat must never swallow the hat itself.
    for (int kit = 0; kit < static_cast<int>(BeatboxEngine::Kit::kCount); ++kit) {
        for (int key : {42, 44, 46}) {
            auto level = [&](float semis) {
                auto e = plainKit(kit);
                setReal(e, beatbox_param::kHatTone, semis);
                setReal(e, beatbox_param::kHatDecay, 0.6f);
                e.reset(); // settle the smoothed parameters
                return peak(hit(e, key, 0.9f, 0.3f).mid());
            };
            const float centre = level(0.0f);
            for (float semis : {-12.0f, -6.0f, 4.0f, 8.0f, 12.0f}) ZERO_CHECK(level(semis) > 0.25f * centre);
        }
    }
}

ZERO_TEST(DrumKit, HatsKeepTheirLevelOverHatFreq) {
    auto level = [](float hz) {
        DrumEngine e;
        e.initialize(kSr, 64);
        setReal(e, drum_param::kHatFreq, hz);
        e.reset();
        double sum = 0.0;
        for (int i = 0; i < 8; ++i) { // free-running oscillators: average a few hits
            e.noteOn(42, 0.9f, 0);
            Stereo s;
            run(e, s, 0.3f);
            sum += rms(s.mid(), 0.0f, 0.02f);
        }
        return sum;
    };
    ZERO_CHECK(level(12000.0f) > 0.35 * level(4000.0f));
}

ZERO_TEST(DrumKit, OpenHatRingsLongerAndIsChoked) {
    DrumEngine e;
    e.initialize(44100.0, 256);
    auto late = [&](int note, bool choke) {
        e.reset();
        Stereo s;
        e.noteOn(note, 1.0f);
        run(e, s, 0.05f);
        if (choke) e.noteOn(42, 1.0f / 127.0f);
        run(e, s, 0.2f);
        return rms(s.mid(), 0.12f, 0.2f);
    };
    const double open = late(46, false);
    ZERO_CHECK(open > 10.0 * late(42, false));
    ZERO_CHECK(late(46, true) < 0.1 * open);
}

ZERO_TEST(DrumKit, TuneSetsTheKickPitchAndMovesASoundingDrum) {
    DrumEngine e;
    e.initialize(44100.0, 256);
    e.setParameter(drum_param::kDecay, 0.8f);
    e.setParameter(drum_param::kTune, (80.0f - 30.0f) / 170.0f);
    Stereo s;
    e.noteOn(36, 1.0f);
    run(e, s, 0.35f);
    ZERO_CHECK_NEAR(peakHz(s.mid(), 0.15f, 0.35f, 60.0, 110.0), 80.0, 2.5);
    e.setParameter(drum_param::kTune, (120.0f - 30.0f) / 170.0f);
    run(e, s, 0.25f);
    ZERO_CHECK_NEAR(peakHz(s.mid(), 0.37f, 0.6f, 60.0, 160.0), 120.0, 4.0);
}

// --- SOLINE ---------------------------------------------------------------------------

ZERO_TEST(Soline, PitchIsExactAndOctavesArePhaseLocked) {
    auto e = dryStrings();
    Stereo s;
    e.noteOn(69, 1.0f);
    run(e, s, 1.5f);
    ZERO_CHECK_NEAR(1200.0 * std::log2(peakHz(s.mid(), 0.2f, 1.5f, 420.0, 460.0) / 440.0), 0.0, 1.0);
    // Divide-down: an octave comes from the same master, so it cannot beat.
    e.reset();
    s = {};
    e.noteOn(57, 1.0f);
    e.noteOn(69, 1.0f);
    run(e, s, 3.0f);
    const auto m = s.mid();
    double lo = 1.0e9, hi = 0.0;
    for (float t = 0.5f; t < 2.9f; t += 0.1f) {
        const double v = tone(m, t, t + 0.1f, 440.0);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    ZERO_CHECK(hi / lo < 1.02);
}

ZERO_TEST(Soline, RegistersSitInTheirOctaves) {
    namespace sp = soline_param;
    auto spectrum = [](ParameterId reg, double hz) {
        auto e = dryStrings();
        setReal(e, sp::kViola, 0.0f);
        setReal(e, reg, 1.0f);
        e.reset();
        Stereo s;
        e.noteOn(60, 1.0f);
        run(e, s, 0.8f);
        return tone(s.mid(), 0.2f, 0.8f, hz);
    };
    const double c4 = 261.626;
    ZERO_CHECK(spectrum(sp::kBass, c4 / 2) > 3.0 * spectrum(sp::kCello, c4 / 2));
    ZERO_CHECK(spectrum(sp::kCello, c4) > 20.0 * spectrum(sp::kViolin, c4));
    ZERO_CHECK(spectrum(sp::kViolin, c4 * 2) > 0.005);
    // Horn is dark, trumpet carries its formant.
    ZERO_CHECK(spectrum(sp::kTrumpet, c4 * 5) / spectrum(sp::kTrumpet, c4) > 4.0 * spectrum(sp::kHorn, c4 * 5) / spectrum(sp::kHorn, c4));
}

ZERO_TEST(Soline, EnsembleTurnsAMonoBusIntoAWideMovingImage) {
    auto image = [](float amount, double& swing) {
        auto e = dryStrings();
        setReal(e, soline_param::kEnsemble, amount);
        e.reset();
        Stereo s;
        for (int n : {48, 55, 64}) e.noteOn(n, 0.9f);
        run(e, s, 3.0f);
        double lo = 1.0e9, hi = 0.0;
        for (float t = 0.5f; t < 2.9f; t += 0.08f) {
            const double v = tone(s.l, t, t + 0.08f, 392.0);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        swing = hi / lo;
        return correlation(s, 0.5f, 3.0f);
    };
    double dry = 0.0, wet = 0.0;
    ZERO_CHECK(image(0.0f, dry) > 0.999);
    ZERO_CHECK(image(1.0f, wet) < 0.5);
    ZERO_CHECK(wet > 1.5 * dry);
}

ZERO_TEST(Soline, CrescendoReleaseAndFullPolyphony) {
    namespace sp = soline_param;
    auto e = dryStrings();
    setReal(e, sp::kAttack, 1.5f);
    setReal(e, sp::kRelease, 1.0f);
    e.reset();
    Stereo one;
    e.noteOn(60, 0.8f);
    run(e, one, 1.6f);
    ZERO_CHECK(rms(one.l, 0.05f, 0.15f) < 0.3 * rms(one.l, 0.6f, 0.7f));
    ZERO_CHECK(rms(one.l, 0.6f, 0.7f) < 0.8 * rms(one.l, 1.5f, 1.6f));

    e.reset();
    Stereo s;
    for (int n = 48; n < 64; ++n) e.noteOn(n, 0.8f);
    run(e, s, 1.6f);
    ZERO_CHECK(e.activeVoiceCount() == 16);
    // The shared gain keeps a full cluster near the level of a few keys.
    ZERO_CHECK(peak(s.l) <= 1.0f);
    ZERO_CHECK(rms(s.l, 1.5f, 1.6f) < 3.0 * rms(one.l, 1.5f, 1.6f));
    for (int n = 48; n < 64; ++n) e.noteOff(n);
    run(e, s, 4.0f);
    ZERO_CHECK(e.activeVoiceCount() == 0);
    ZERO_CHECK(peak(s.l, 5.4f) == 0.0f);
}

ZERO_TEST(Soline, ParaphonicFilterFollowsItsEnvelope) {
    namespace sp = soline_param;
    auto e = dryStrings();
    setReal(e, sp::kCutoff, 300.0f);
    setReal(e, sp::kEnvAmount, 0.7f);
    setReal(e, sp::kFAttack, 0.003f);
    setReal(e, sp::kFDecay, 0.5f);
    setReal(e, sp::kFSustain, 0.0f);
    e.reset();
    Stereo s;
    e.noteOn(48, 1.0f);
    run(e, s, 1.5f);
    const auto m = s.mid();
    const double early = band(m, 0.02f, 0.08f, 2000.0f, true) / rms(m, 0.02f, 0.08f);
    const double late = band(m, 1.2f, 1.4f, 2000.0f, true) / rms(m, 1.2f, 1.4f);
    ZERO_CHECK(early > 8.0 * late);
}

ZERO_TEST(Soline, ChoirVowelMovesTheFormantAndPercussionDies) {
    namespace sp = soline_param;
    auto choir = [](float vowel) { // level near the second formant of AH against the first of OO
        auto e = dryStrings();
        setReal(e, sp::kViola, 0.0f);
        setReal(e, sp::kChoir, 1.0f);
        setReal(e, sp::kVowel, vowel);
        e.reset();
        Stereo s;
        e.noteOn(45, 1.0f); // 110 Hz: harmonics close enough to trace the formants
        run(e, s, 1.0f);
        return tone(s.mid(), 0.3f, 1.0f, 1100.0) / tone(s.mid(), 0.3f, 1.0f, 330.0);
    };
    ZERO_CHECK(choir(2.0f / 3.0f) > 4.0 * choir(0.0f));

    auto e = dryStrings();
    setReal(e, sp::kViola, 0.0f);
    setReal(e, sp::kPerc, 1.0f);
    setReal(e, sp::kPercDecay, 0.3f);
    e.reset();
    Stereo s;
    e.noteOn(60, 1.0f);
    run(e, s, 0.6f);
    const auto m = s.mid();
    ZERO_CHECK(rms(m, 0.0f, 0.05f) > 100.0 * rms(m, 0.45f, 0.55f));
    ZERO_CHECK_NEAR(peakHz(m, 0.0f, 0.2f, 400.0, 650.0), 523.25, 6.0); // 4' partial
}

ZERO_TEST(Soline, StealingAndReleasingKeysIsClickFree) {
    // Second differences isolate steps: with a slow attack no key change may
    // exceed what the running sound does by itself.
    auto e = dryStrings();
    setReal(e, soline_param::kCello, 1.0f);
    setReal(e, soline_param::kViola, 0.0f);
    setReal(e, soline_param::kRelease, 0.3f);
    e.reset();
    auto jump = [](const std::vector<float>& x, float from, float to) {
        float m = 0.0f;
        for (std::size_t i = static_cast<std::size_t>(from * kSr) + 2; i < x.size() && static_cast<float>(i) < to * kSr; ++i)
            m = std::max(m, std::fabs(x[i] - 2.0f * x[i - 1] + x[i - 2]));
        return m;
    };
    Stereo s;
    for (int n = 40; n < 56; ++n) e.noteOn(n, 0.9f);
    run(e, s, 0.5f);
    const float steady = jump(s.l, 0.2f, 0.5f);
    for (int n = 60; n < 64; ++n) e.noteOn(n, 0.9f); // steals four voices
    run(e, s, 0.1f);
    for (int n = 40; n < 64; ++n) e.noteOff(n);
    run(e, s, 0.2f);
    ZERO_CHECK(jump(s.l, 0.49f, 0.8f) < 1.6f * steady);
}

ZERO_TEST(Soline, PhaserCutsDeepMovingNotches) {
    dsp::StringPhaser ph;
    ph.prepare(kSr);
    dsp::NoiseGen rng;
    rng.seed(3);
    // Hold the sweep still (rate 0) and compare the response on a frequency grid.
    auto notch = [&](float rate, unsigned ticks) {
        std::vector<float> in, out;
        for (unsigned t = 0; t < ticks; ++t) {
            ph.set(rate, 0.9f, 0.3f, 1.0f);
            for (unsigned i = 0; i < 16; ++i) { float l = 0, r = 0; ph.process(l, r); }
        }
        for (unsigned t = 0; t < 2756 * 2; ++t) {
            ph.set(0.0f, 0.9f, 0.3f, 1.0f);
            for (unsigned i = 0; i < 16; ++i) {
                float l = 0.3f * rng.next(), r = l;
                in.push_back(l);
                ph.process(l, r);
                out.push_back(l);
            }
        }
        double worst = 1.0e9, at = 0.0;
        for (double f = 60.0; f < 12000.0; f *= 1.06) {
            double a = 0.0, b = 0.0; // average neighbouring bins: single noise bins scatter
            for (int k = -3; k <= 3; ++k) {
                const double g = f * (1.0 + 0.004 * k);
                a += std::pow(tone(out, 0.0f, 1.9f, g), 2.0);
                b += std::pow(tone(in, 0.0f, 1.9f, g), 2.0);
            }
            if (a / b < worst) { worst = a / b; at = f; }
        }
        ZERO_CHECK(worst < 0.03); // deeper than 15 dB
        return at;
    };
    const double low = notch(0.0f, 1), high = notch(0.5f, 2756 / 2); // a quarter turn later
    ZERO_CHECK(std::fabs(std::log2(high / low)) > 1.0);
}
