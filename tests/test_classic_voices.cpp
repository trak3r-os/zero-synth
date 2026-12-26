// ZERO-OS — tests for the classic analog voices: the building blocks in
// src/dsp/va_classic.h and the character (not just "makes sound") of the
// ladder_mono, oracle and gfunk engines, measured on their output.
#include "core/engine_registry.h"
#include "dsp/va_classic.h"
#include "dsp/va_filter.h"
#include "engines/gfunk_engine.h"
#include "engines/ladder_mono_engine.h"
#include "engines/oracle_engine.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace zero;
using namespace zero::dsp;

namespace {

constexpr double kSr = 44100.0;

double toneLevel(const std::vector<float>& x, double hz, double sr = kSr, std::size_t from = 0, std::size_t to = 0) {
    if (to == 0) to = x.size();
    const double n = static_cast<double>(to - from);
    double re = 0.0, im = 0.0, wsum = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        const double t = static_cast<double>(i - from), w = 0.5 - 0.5 * std::cos(2.0 * M_PI * t / n);
        re += w * x[i] * std::cos(2.0 * M_PI * hz * t / sr);
        im += w * x[i] * std::sin(2.0 * M_PI * hz * t / sr);
        wsum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / wsum;
}

double rms(const std::vector<float>& x, double fromSec, double toSec) {
    const std::size_t a = static_cast<std::size_t>(fromSec * kSr), b = std::min(x.size(), static_cast<std::size_t>(toSec * kSr));
    double s = 0.0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(b - a));
}

// Frequency of the strongest partial between lo and hi (hill climb on a grid).
double strongest(const std::vector<float>& x, double lo, double hi, double fromSec, double toSec) {
    const std::size_t a = static_cast<std::size_t>(fromSec * kSr), b = static_cast<std::size_t>(toSec * kSr);
    double best = 0.0, at = lo;
    const double step = 0.5 * kSr / static_cast<double>(b - a);
    for (double f = lo; f <= hi; f += step) {
        const double v = toneLevel(x, f, kSr, a, b);
        if (v > best) { best = v; at = f; }
    }
    for (double d = step / 2; d > step / 64; d /= 2)
        for (double f : {at - d, at + d}) {
            const double v = toneLevel(x, f, kSr, a, b);
            if (v > best) { best = v; at = f; }
        }
    return at;
}

// Brightness: share of the energy above a two-pole high-pass at `hz`.
double brightness(const std::vector<float>& x, double hz, double fromSec, double toSec) {
    const double a = 1.0 - std::exp(-2.0 * M_PI * hz / kSr);
    double lp = 0.0, lp2 = 0.0, hi = 0.0, all = 1e-12;
    for (std::size_t i = static_cast<std::size_t>(fromSec * kSr); i < static_cast<std::size_t>(toSec * kSr); ++i) {
        lp += a * (x[i] - lp);
        const double h = x[i] - lp;
        lp2 += a * (h - lp2);
        hi += (h - lp2) * (h - lp2);
        all += static_cast<double>(x[i]) * x[i];
    }
    return hi / all;
}

double cents(double a, double b) { return 1200.0 * std::log2(a / b); }
double hzOf(double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }

struct Out { std::vector<float> l, r; };
struct Note { double t; int note; float vel; double dur; };

// Sets parameters by id in real units (option index for enumerations).
using Patch = std::vector<std::pair<ParameterId, float>>;
void setPatch(SynthEngine& e, const Patch& patch) {
    for (const auto& kv : patch)
        for (const auto& d : e.parameterDescriptors())
            if (d.id == kv.first) e.setParameter(d.id, mapRealToNormalized(d, kv.second));
}

Out play(SynthEngine& e, double seconds, const std::vector<Note>& notes, unsigned block = 64) {
    Out o;
    const std::size_t total = static_cast<std::size_t>(seconds * kSr);
    o.l.assign(total, 0.0f);
    o.r.assign(total, 0.0f);
    struct Ev { std::size_t at; bool on; int note; float vel; };
    std::vector<Ev> ev;
    for (const Note& n : notes) {
        ev.push_back({static_cast<std::size_t>(n.t * kSr), true, n.note, n.vel});
        ev.push_back({static_cast<std::size_t>((n.t + n.dur) * kSr), false, n.note, 0.0f});
    }
    std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.at < b.at; });
    std::size_t next = 0;
    for (std::size_t off = 0; off < total; off += block) {
        while (next < ev.size() && ev[next].at <= off) {
            if (ev[next].on) e.noteOn(ev[next].note, ev[next].vel);
            else e.noteOff(ev[next].note);
            ++next;
        }
        e.process(o.l.data() + off, o.r.data() + off, static_cast<unsigned>(std::min<std::size_t>(block, total - off)));
    }
    return o;
}

template <typename Engine>
Out render(const Patch& patch, double seconds, const std::vector<Note>& notes) {
    Engine e;
    ZERO_CHECK(e.initialize(kSr, 256));
    setPatch(e, patch);
    e.reset();
    return play(e, seconds, notes);
}

double correlation(const Out& o) {
    double lr = 0.0, ll = 1e-12, rr = 1e-12;
    for (std::size_t i = 0; i < o.l.size(); ++i) {
        lr += o.l[i] * o.r[i];
        ll += o.l[i] * o.l[i];
        rr += o.r[i] * o.r[i];
    }
    return lr / std::sqrt(ll * rr);
}

namespace lp = ladder_param;
namespace op = oracle_param;
namespace gp = gfunk_param;

// One plain saw through an open filter, no movement at all.
const Patch kPlainLadder = {{lp::kWave, 0}, {lp::kDrift, 0}, {lp::kCutoff, 8000}, {lp::kMacroCutoff, 0.46f},
                            {lp::kResonance, 0}, {lp::kDrive, 0}, {lp::kFiltEnv, 0}, {lp::kKTrack, 0},
                            {lp::kVelCut, 0}, {lp::kSustain, 1}, {lp::kGlide, 0}};
const Patch kPlainOracle = {{op::kLevelB, 0}, {op::kCutoff, 15000}, {op::kReson, 0}, {op::kDrive, 0},
                            {op::kEnvAmt, 0}, {op::kKTrack, 0}, {op::kVelCut, 0}, {op::kVintage, 0},
                            {op::kSpread, 0}, {op::kSustain, 1}, {op::kFineB, 0}};
const Patch kPlainGfunk = {{gp::kWave, 0}, {gp::kDrift, 0}, {gp::kCutoff, 8000}, {gp::kResonance, 0}, {gp::kDrive, 0},
                           {gp::kFiltEnv, 0}, {gp::kKTrack, 0}, {gp::kSustain, 1}, {gp::kGlide, 0}};

Patch with(Patch base, const Patch& extra) {
    base.insert(base.end(), extra.begin(), extra.end()); // later entries win
    return base;
}

} // namespace

// --- building blocks ----------------------------------------------------------

ZERO_TEST(ClassicVoices, DecimatorIsFlatInBandAndRejectsAliases) {
    auto gainDb = [](double hz) {
        HalfbandDecimator d;
        std::vector<float> y;
        for (int i = 0; i < 12000; ++i) {
            const float a = static_cast<float>(std::sin(2.0 * M_PI * hz * (2 * i) / (2 * kSr)));
            const float b = static_cast<float>(std::sin(2.0 * M_PI * hz * (2 * i + 1) / (2 * kSr)));
            const float v = d.process(a, b);
            if (i > 1000) y.push_back(v);
        }
        double s = 0.0;
        for (float v : y) s += v * v;
        return 10.0 * std::log10(2.0 * s / static_cast<double>(y.size()) + 1e-12);
    };
    for (double hz : {100.0, 5000.0, 17000.0}) ZERO_CHECK_NEAR(gainDb(hz), 0.0, 0.1);
    for (double hz : {27000.0, 35000.0, 43000.0}) ZERO_CHECK(gainDb(hz) < -65.0);
}

ZERO_TEST(ClassicVoices, TransistorLadderSlopeOscillationAndBounds) {
    const float sr2 = 88200.0f;
    auto responseDb = [&](float hz, float k) {
        TransistorLadder l;
        const float f = tanPi(500.0f / sr2);
        std::vector<float> y;
        for (int i = 0; i < 30000; ++i) {
            l.tick(0.05f * static_cast<float>(std::sin(2.0 * M_PI * hz * i / sr2)), f, k);
            if (i > 12000) y.push_back(l.pole(3));
        }
        return 20.0 * std::log10(toneLevel(y, hz, sr2) / 0.05);
    };
    const double slope = responseDb(2000.0f, 0.0f) - responseDb(4000.0f, 0.0f);
    std::printf("  slope %.1f dB/oct, peak at cutoff k=3.6: %+.1f dB\n", slope, responseDb(500.0f, 3.6f) - responseDb(50.0f, 3.6f));
    ZERO_CHECK(slope > 21.0 && slope < 26.0);
    ZERO_CHECK(responseDb(500.0f, 3.6f) - responseDb(50.0f, 3.6f) > 12.0); // resonant peak
    TransistorLadder l;
    l.excite();
    std::vector<float> y;
    for (int i = 0; i < 80000; ++i) {
        l.tick(0.0f, tanPi(1000.0f / sr2), 4.3f);
        if (i > 40000) y.push_back(l.pole(3));
    }
    ZERO_CHECK(toneLevel(y, 985.0, sr2) > 0.05); // sings without any input
    NoiseGen n;
    TransistorLadder h;
    float peak = 0.0f, f = 0.1f, k = 0.0f;
    for (int i = 0; i < 400000; ++i) {
        if (i % 8 == 0) { f = tanPi(0.4f * (0.5f + 0.5f * n.next())); k = 2.4f + 2.4f * n.next(); }
        h.tick(4.0f * n.next(), f, k);
        for (unsigned p = 0; p < 4; ++p) peak = std::max(peak, std::fabs(h.pole(p)));
        ZERO_CHECK(std::isfinite(peak));
    }
    std::printf("  peak under hostile modulation %.2f\n", peak);
    ZERO_CHECK(peak < 8.0f);
}

ZERO_TEST(ClassicVoices, HardSyncIsBandLimited) {
    // Slave at 2.37 x the master: every partial must be a harmonic of the
    // master; whatever else is there is aliasing. Compare with a naive reset.
    const float sr2 = 88200.0f, hz = 1234.5f;
    PhaseInc m;
    m.setHz(hz, 1.0f / sr2);
    ClassicOsc s;
    s.setWaves(1.0f, 0.0f, 0.0f);
    s.f.setHz(hz * 2.37f, 1.0f / sr2);
    std::vector<float> clean(32768), naive(32768);
    std::uint32_t mp = 0, np = 0;
    for (std::size_t i = 0; i < clean.size(); ++i) {
        clean[i] = s.nextSync(mp, m);
        naive[i] = rawSaw(np);
        np += s.f.inc;
        const std::uint32_t before = mp;
        mp += m.inc;
        if (mp < before) np = 0;
    }
    auto aliasDb = [&](const std::vector<float>& x) {
        double all = 0.0, dc = 0.0, harmonic = 0.0;
        for (float v : x) { all += static_cast<double>(v) * v; dc += v; }
        dc /= static_cast<double>(x.size());
        all = all / static_cast<double>(x.size()) - dc * dc;
        for (int h = 1; h * hz < 0.5 * sr2; ++h) { const double a = toneLevel(x, hz * h, sr2); harmonic += 0.5 * a * a; }
        return 10.0 * std::log10(std::fabs(all - harmonic) / all + 1e-12);
    };
    std::printf("  fundamental %.3f, aliasing %.1f dB (naive reset %.1f dB)\n", toneLevel(clean, hz, sr2), aliasDb(clean), aliasDb(naive));
    ZERO_CHECK(toneLevel(clean, hz, sr2) > 0.1);
    ZERO_CHECK(aliasDb(clean) < -30.0);
    ZERO_CHECK(aliasDb(clean) < aliasDb(naive) - 10.0);
}

// --- ladder_mono ----------------------------------------------------------------

ZERO_TEST(ClassicVoices, LadderKeepsTheMeaningOfStoredWaveValues) {
    LadderMonoEngine l;
    GfunkEngine g;
    auto option = [](const SynthEngine& e, float normalized) {
        for (const auto& d : e.parameterDescriptors())
            if (d.id == 1) return d.options.at(static_cast<std::size_t>(mapNormalizedToReal(d, normalized)));
        return std::string();
    };
    ZERO_CHECK(option(l, 0.0f) == "SAW" && option(l, 0.3333f) == "PULSE");
    ZERO_CHECK(option(l, 0.6667f) == "SAW+PLS" && option(l, 1.0f) == "DETUNE");
    ZERO_CHECK(option(g, 0.0f) == "SINE" && option(g, 0.3333f) == "TRI");
    ZERO_CHECK(option(g, 0.6667f) == "SAW" && option(g, 1.0f) == "PULSE");
}

ZERO_TEST(ClassicVoices, LadderOscillatorsRangesAndLevels) {
    const std::vector<Note> a3 = {{0.0, 57, 0.9f, 1.0}};
    auto o = render<LadderMonoEngine>(kPlainLadder, 1.0, a3);
    ZERO_CHECK(std::fabs(cents(strongest(o.l, 180, 260, 0.2, 1.0), 220.0)) < 3.0);
    // OSC 3 alone: 32' sounds two octaves below 8'; OSC 2 a fifth up.
    o = render<LadderMonoEngine>(with(kPlainLadder, {{lp::kLevel1, 0}, {lp::kLevel3, 1}, {lp::kRange3, 1}, {lp::kFine3, 0}}), 1.0, a3);
    ZERO_CHECK(std::fabs(cents(strongest(o.l, 40, 70, 0.2, 1.0), 55.0)) < 6.0);
    o = render<LadderMonoEngine>(with(kPlainLadder, {{lp::kLevel1, 0}, {lp::kLevel2, 1}, {lp::kSemi2, 19}, {lp::kFine2, 0}}), 1.0, a3);
    ZERO_CHECK(std::fabs(cents(strongest(o.l, 280, 380, 0.2, 1.0), hzOf(64))) < 4.0);
    // DRIVE is a colour, not a volume knob: within a few dB over its whole range.
    const double soft = rms(render<LadderMonoEngine>(kPlainLadder, 0.6, {{0.0, 36, 0.9f, 0.6}}).l, 0.1, 0.6);
    const double hard = rms(render<LadderMonoEngine>(with(kPlainLadder, {{lp::kDrive, 1}, {lp::kLevel2, 1}, {lp::kLevel3, 1}}), 0.6, {{0.0, 36, 0.9f, 0.6}}).l, 0.1, 0.6);
    std::printf("  C2 one saw %.1f dBFS, three saws full drive %.1f dBFS\n", 20 * std::log10(soft), 20 * std::log10(hard));
    ZERO_CHECK(soft > 0.10 && soft < 0.35); // the old engine managed about -25 dBFS
    ZERO_CHECK(hard > 0.8 * soft && hard < 2.6 * soft);
}

ZERO_TEST(ClassicVoices, LadderContourSweepsAndBassSurvivesResonance) {
    const Patch zap = with(kPlainLadder, {{lp::kCutoff, 150}, {lp::kFiltEnv, 0.9f}, {lp::kContour, 1}, {lp::kFAttack, 0.001f},
                                          {lp::kFDecay, 0.3f}, {lp::kFSustain, 0}});
    const auto o = render<LadderMonoEngine>(zap, 1.0, {{0.0, 36, 0.9f, 1.0}});
    const double early = brightness(o.l, 600, 0.0, 0.04), late = brightness(o.l, 600, 0.6, 1.0);
    std::printf("  energy above 600 Hz: attack %.3f, sustain %.4f\n", early, late);
    ZERO_CHECK(early > 6.0 * late);
    auto fundamental = [&](float res) {
        const auto x = render<LadderMonoEngine>(with(kPlainLadder, {{lp::kCutoff, 1200}, {lp::kResonance, res}}), 0.8, {{0.0, 36, 0.9f, 0.8}});
        return toneLevel(x.l, hzOf(36), kSr, 8820);
    };
    const double loss = 20.0 * std::log10(fundamental(0.76f) / fundamental(0.0f));
    std::printf("  fundamental at 80%% resonance: %+.1f dB\n", loss);
    ZERO_CHECK(loss > -9.0 && loss < 1.0);
}

ZERO_TEST(ClassicVoices, LadderSelfOscillationPlaysInTune) {
    // Oscillators off, RESON up, full key tracking: the filter is a sine oscillator.
    const Patch whistle = with(kPlainLadder, {{lp::kLevel1, 0}, {lp::kResonance, 0.95f}, {lp::kKTrack, 1}, {lp::kCutoff, 520.6f}});
    for (int note : {60, 72, 84}) {
        const auto o = render<LadderMonoEngine>(whistle, 1.2, {{0.0, note, 0.9f, 1.2}});
        const double want = hzOf(note + 12), got = strongest(o.l, want * 0.85, want * 1.18, 0.4, 1.2);
        std::printf("  note %d: %.1f Hz (%+.0f cents), rms %.3f\n", note, got, cents(got, want), rms(o.l, 0.4, 1.2));
        ZERO_CHECK(std::fabs(cents(got, want)) < 25.0);
        ZERO_CHECK(rms(o.l, 0.4, 1.2) > 0.08);
    }
}

ZERO_TEST(ClassicVoices, LadderSyncFeedbackModulationAndStereo) {
    const std::vector<Note> c3 = {{0.0, 48, 0.9f, 1.0}};
    // Sync: OSC 2 a fifth up but locked to OSC 1, so 130.8 Hz is still the period.
    const Patch sync = with(kPlainLadder, {{lp::kLevel1, 0}, {lp::kLevel2, 1}, {lp::kSync, 1}, {lp::kSemi2, 19}});
    auto o = render<LadderMonoEngine>(sync, 1.0, c3);
    ZERO_CHECK(toneLevel(o.l, hzOf(48), kSr, 8820) > 0.02);
    ZERO_CHECK(toneLevel(o.l, hzOf(55), kSr, 8820) < 0.003); // its free pitch is gone
    // The contour drags OSC 2 up: brighter at the start.
    o = render<LadderMonoEngine>(with(sync, {{lp::kEnvOsc2, 1}, {lp::kContour, 1}, {lp::kFDecay, 0.4f}, {lp::kFSustain, 0}}), 1.0, c3);
    ZERO_CHECK(brightness(o.l, 1500, 0.01, 0.08) > 1.5 * brightness(o.l, 1500, 0.7, 1.0));
    // OSC 3 in LO moves the pitch and the filter.
    o = render<LadderMonoEngine>(with(kPlainLadder, {{lp::kWave3, 3}, {lp::kRange3, 0}, {lp::kLoRate, 2.0f}, {lp::kKeys3, 0}, {lp::kPitchMod, 0.5f}}), 1.0, c3);
    double lo = 1e9, hi = 0.0;
    for (double t = 0.0; t < 0.9; t += 0.05) {
        const double f = strongest(o.l, 60, 260, t, t + 0.1);
        lo = std::min(lo, f);
        hi = std::max(hi, f);
    }
    std::printf("  osc 3 square on pitch: %.0f..%.0f Hz\n", lo, hi);
    ZERO_CHECK(cents(hi, lo) > 700.0);
    // Feedback adds partials; two ladders apart open the stereo field.
    const Patch dark = with(kPlainLadder, {{lp::kCutoff, 700}, {lp::kDrive, 0.4f}});
    const auto dry = render<LadderMonoEngine>(dark, 1.0, c3), fed = render<LadderMonoEngine>(with(dark, {{lp::kFeedback, 1}}), 1.0, c3);
    double diff = 0.0, ref = 0.0;
    for (std::size_t i = 4410; i < dry.l.size(); ++i) { diff += std::fabs(dry.l[i] - fed.l[i]); ref += std::fabs(dry.l[i]); }
    ZERO_CHECK(diff > 0.1 * ref);
    ZERO_CHECK(correlation(dry) > 0.9999);
    ZERO_CHECK(correlation(render<LadderMonoEngine>(with(dark, {{lp::kSpacing, 0.8f}, {lp::kWidth, 1}, {lp::kLevel2, 1}, {lp::kLevel3, 1}}), 1.0, c3)) < 0.9);
}

ZERO_TEST(ClassicVoices, LadderTriggerModes) {
    // A pluck with no sustain: overlapping notes only sound again with MULTI.
    const Patch pluck = with(kPlainLadder, {{lp::kDecay, 0.15f}, {lp::kSustain, 0.05f}});
    const std::vector<Note> legato = {{0.0, 48, 0.9f, 1.2}, {0.6, 55, 0.9f, 0.5}};
    const auto multi = render<LadderMonoEngine>(with(pluck, {{lp::kTrigger, 0}}), 1.2, legato);
    const auto single = render<LadderMonoEngine>(with(pluck, {{lp::kTrigger, 1}}), 1.2, legato);
    ZERO_CHECK(rms(multi.l, 0.61, 0.70) > 3.0 * rms(single.l, 0.61, 0.70));
    ZERO_CHECK(rms(single.l, 0.61, 0.70) > 1e-3); // but the pitch did move on a sounding voice
}

// --- oracle ---------------------------------------------------------------------

ZERO_TEST(ClassicVoices, OraclePolyModMakesSidebands) {
    // OSC B a tritone up modulates the pitch of A: partials at |a +- b|, which a plain A does not have.
    const std::vector<Note> a3 = {{0.0, 57, 0.9f, 1.0}};
    const Patch sine = with(kPlainOracle, {{op::kWaveA, 4}, {op::kWaveB, 4}, {op::kSemiB, 18}});
    const auto plain = render<OracleEngine>(sine, 1.0, a3);
    const auto fm = render<OracleEngine>(with(sine, {{op::kPmOscB, 0.4f}, {op::kPmDest, 0}}), 1.0, a3);
    const double b = hzOf(57 + 6);
    double before = 0.0, after = 0.0;
    for (double f : {b - 220.0, b + 220.0}) {
        for (double c = -40; c <= 40; c += 4) { // exponential FM shifts the carrier a little
            before = std::max(before, toneLevel(plain.l, f + c, kSr, 8820));
            after = std::max(after, toneLevel(fm.l, f + c, kSr, 8820));
        }
    }
    std::printf("  sidebands %.4f -> %.4f\n", before, after);
    ZERO_CHECK(after > 0.02 && after > 20.0 * before);
}

ZERO_TEST(ClassicVoices, OracleSyncFollowsOscB) {
    // A eight semitones above B and synced: the period is B's.
    const std::vector<Note> c3 = {{0.0, 48, 0.9f, 1.0}};
    const Patch base = with(kPlainOracle, {{op::kSemiA, 20}});
    const auto freeRun = render<OracleEngine>(base, 1.0, c3);
    const auto sync = render<OracleEngine>(with(base, {{op::kSync, 1}}), 1.0, c3);
    ZERO_CHECK(toneLevel(freeRun.l, hzOf(48), kSr, 8820) < 0.003);
    ZERO_CHECK(toneLevel(sync.l, hzOf(48), kSr, 8820) > 0.02);
    ZERO_CHECK(toneLevel(sync.l, hzOf(56), kSr, 8820) < 0.003);
    // The filter envelope sweeps A through the harmonics: the sync scream.
    const auto sweep = render<OracleEngine>(with(base, {{op::kSync, 1}, {op::kPmEnv, 0.6f}, {op::kFDecay, 0.5f}, {op::kFSustain, 0}}), 1.0, c3);
    ZERO_CHECK(brightness(sweep.l, 1500, 0.01, 0.1) > 1.5 * brightness(sweep.l, 1500, 0.8, 1.0));
}

ZERO_TEST(ClassicVoices, OracleStateVariableFilterMorphs) {
    // Noise through the filter at 1 kHz: LP keeps the lows, HP the highs, the middle has a hole.
    auto band = [](float morph) {
        const auto o = render<OracleEngine>(with(kPlainOracle, {{op::kLevelA, 0}, {op::kNoise, 1}, {op::kFilter, 1}, {op::kMorph, morph},
                                                                {op::kCutoff, 1000}, {op::kReson, 0.2f}}), 3.0, {{0.0, 60, 1.0f, 3.0}});
        auto level = [&](double hz) {
            double s = 0.0;
            for (int i = -12; i <= 12; ++i) { const double v = toneLevel(o.l, hz * (1.0 + 0.004 * i), kSr, 4410); s += v * v; }
            return std::sqrt(s);
        };
        return std::vector<double>{level(150), level(1000), level(6000)};
    };
    const auto low = band(0.0f), notch = band(0.5f), high = band(1.0f);
    std::printf("  150/1000/6000 Hz: LP %.4f %.4f %.4f  notch %.4f %.4f %.4f  HP %.4f %.4f %.4f\n", low[0], low[1], low[2],
                notch[0], notch[1], notch[2], high[0], high[1], high[2]);
    ZERO_CHECK(low[0] > 8.0 * low[2]);
    ZERO_CHECK(high[2] > 8.0 * high[0]);
    ZERO_CHECK(notch[1] < 0.35 * notch[0] && notch[1] < 0.35 * notch[2]);
}

ZERO_TEST(ClassicVoices, OraclePolyphonyUnisonAndSpread) {
    OracleEngine e;
    ZERO_CHECK(e.initialize(kSr, 256));
    setPatch(e, kPlainOracle);
    const std::vector<Note> chord = {{0, 48, 0.9f, 1}, {0, 52, 0.9f, 1}, {0, 55, 0.9f, 1}, {0, 59, 0.9f, 1}, {0, 62, 0.9f, 1}};
    const auto o = play(e, 1.0, chord);
    for (const Note& n : chord) ZERO_CHECK(toneLevel(o.l, hzOf(n.note), kSr, 8820) > 0.02); // all five sound
    ZERO_CHECK(e.activeVoiceCount() == 5);
    // UNISON: one key, five detuned cards, wide; about as loud as a poly note.
    const auto single = render<OracleEngine>(kPlainOracle, 1.5, {{0.0, 48, 0.9f, 1.5}});
    const auto uni = render<OracleEngine>(with(kPlainOracle, {{op::kMode, 1}, {op::kUniDetune, 0.6f}, {op::kSpread, 1}}), 1.5, {{0.0, 48, 0.9f, 1.5}});
    const double ratio = rms(uni.l, 0.2, 1.5) / rms(single.l, 0.2, 1.5);
    std::printf("  unison/single level %.2f, unison L/R correlation %.2f\n", ratio, correlation(uni));
    ZERO_CHECK(ratio > 0.8 && ratio < 2.2);
    ZERO_CHECK(correlation(uni) < 0.9);
    ZERO_CHECK(correlation(single) > 0.999);
}

ZERO_TEST(ClassicVoices, OracleVintageDetunesTheVoices) {
    auto spreadOf = [](float vintage) {
        double lo = 1e9, hi = -1e9;
        OracleEngine e;
        e.initialize(kSr, 256);
        setPatch(e, with(kPlainOracle, {{op::kVintage, vintage}, {op::kRelease, 0.01f}}));
        for (int i = 0; i < 5; ++i) { // free voices rotate, so every note gets another card
            const auto o = play(e, 0.9, {{0.0, 69, 0.9f, 0.8}});
            const double c = cents(strongest(o.l, 420, 460, 0.1, 0.8), 440.0);
            lo = std::min(lo, c);
            hi = std::max(hi, c);
        }
        return hi - lo;
    };
    const double none = spreadOf(0.0f), full = spreadOf(1.0f);
    std::printf("  pitch spread over the voices: %.2f -> %.2f cents\n", none, full);
    ZERO_CHECK(none < 0.5);
    ZERO_CHECK(full > 3.0 && full < 40.0);
}

// --- gfunk ------------------------------------------------------------------------

ZERO_TEST(ClassicVoices, GfunkLinearGlideArrivesOnTimeAndScoopRises) {
    // C4 to C5 in 0.4 s: half way (an F#) after 0.2 s, there after 0.4 s.
    const std::vector<Note> slide = {{0.0, 60, 0.9f, 0.5}, {0.4, 72, 0.9f, 1.0}};
    const auto o = render<GfunkEngine>(with(kPlainGfunk, {{gp::kGlide, 0.4f}, {gp::kGlideCurve, 1}}), 1.4, slide);
    const double mid = strongest(o.l, 250, 560, 0.57, 0.63), end = strongest(o.l, 250, 560, 0.84, 1.1);
    std::printf("  half way %.0f Hz (want %.0f), arrived %.1f Hz (want %.1f)\n", mid, hzOf(66), end, hzOf(72));
    ZERO_CHECK(std::fabs(cents(mid, hzOf(66))) < 120.0);
    ZERO_CHECK(std::fabs(cents(end, hzOf(72))) < 5.0);
    const auto s = render<GfunkEngine>(with(kPlainGfunk, {{gp::kScoop, 5}, {gp::kGlide, 0.1f}}), 1.0, {{0.0, 72, 0.9f, 1.0}});
    ZERO_CHECK(cents(strongest(s.l, 350, 560, 0.0, 0.05), hzOf(72)) < -150.0);
    ZERO_CHECK(std::fabs(cents(strongest(s.l, 350, 560, 0.6, 1.0), hzOf(72))) < 5.0);
    // The same with the patch sent in the same tick as the note, as a sequencer
    // does with parameter locks: the note must not wait for the smoother.
    GfunkEngine locked;
    ZERO_CHECK(locked.initialize(kSr, 256));
    setPatch(locked, with(kPlainGfunk, {{gp::kScoop, 5}, {gp::kGlide, 0.1f}}));
    ZERO_CHECK(cents(strongest(play(locked, 0.3, {{0.0, 72, 0.9f, 0.3}}).l, 350, 560, 0.0, 0.05), hzOf(72)) < -150.0);
}

ZERO_TEST(ClassicVoices, GfunkVibratoFadesInAndTalkHasFormants) {
    // FM sidebands at +-5.5 Hz appear only after the delay.
    const auto v = render<GfunkEngine>(with(kPlainGfunk, {{gp::kVibrato, 1}, {gp::kVibDelay, 1.2f}, {gp::kVibCut, 0}}), 3.0, {{0.0, 69, 0.9f, 3.0}});
    auto pitchRange = [&](double from, double to) {
        double lo = 1e9, hi = 0.0;
        for (double t = from; t < to; t += 0.04) {
            const double f = strongest(v.l, 410, 470, t, t + 0.05);
            lo = std::min(lo, f);
            hi = std::max(hi, f);
        }
        return cents(hi, lo);
    };
    const double early = pitchRange(0.0, 0.2), late = pitchRange(2.0, 2.5);
    std::printf("  vibrato %.0f cents at the start, %.0f cents later\n", early, late);
    ZERO_CHECK(late > 60.0 && late < 130.0);
    ZERO_CHECK(early < 0.4 * late);
    // TALK: "I" has its second formant around 2.3 kHz and a hole near 1 kHz; "A" the other way round.
    auto ratio = [](float vowel) {
        const auto o = render<GfunkEngine>(with(kPlainGfunk, {{gp::kWave, 6}, {gp::kTalk, 1}, {gp::kVowel, vowel}}), 1.0, {{0.0, 45, 0.9f, 1.0}});
        auto band = [&](double lo, double hi) {
            double s = 0.0;
            for (double f = 110.0 * std::ceil(lo / 110.0); f < hi; f += 110.0) { const double x = toneLevel(o.l, f, kSr, 8820); s += x * x; }
            return s;
        };
        return band(2000, 2700) / band(800, 1400);
    };
    std::printf("  2.3k/1.1k energy: A %.3f, I %.3f\n", ratio(0.5f), ratio(1.0f));
    ZERO_CHECK(ratio(1.0f) > 8.0 * ratio(0.5f));
}

ZERO_TEST(ClassicVoices, CrossModulationStaysInTune) {
    // Exponential FM raises the mean frequency (several semitones at these
    // depths) unless the engine divides it out: a bell must still play its note.
    auto carrier = [](const std::vector<float>& x) {
        double best = 0.0, at = 0.0;
        for (double cents = -700.0; cents <= 700.0; cents += 4.0) {
            const double hz = hzOf(69) * std::exp2(cents / 1200.0), a = toneLevel(x, hz, kSr, 20000, 60000);
            if (a > best) { best = a; at = cents; }
        }
        return at;
    };
    const double o = carrier(render<OracleEngine>(with(kPlainOracle, {{op::kWaveA, 4}, {op::kLevelB, 0}, {op::kWaveB, 4}, {op::kRangeB, 5}, {op::kSemiB, 17},
                                                                      {op::kPmOscB, 0.6f}, {op::kPmDest, 0}, {op::kCutoff, 12000}}), 1.5, {{0.0, 69, 0.9f, 1.5}}).l);
    const double l = carrier(render<LadderMonoEngine>(with(kPlainLadder, {{lp::kWave, 7}, {lp::kWave3, 6}, {lp::kRange3, 4}, {lp::kSemi3, 18},
                                                                          {lp::kPitchMod, 0.7f}, {lp::kCutoff, 9000}}), 1.5, {{0.0, 69, 0.9f, 1.5}}).l);
    std::printf("  carrier off by %.0f cents (oracle), %.0f cents (ladder)\n", o, l);
    ZERO_CHECK(std::fabs(o) <= 12.0);
    ZERO_CHECK(std::fabs(l) <= 12.0);
}

// --- all three ----------------------------------------------------------------------

ZERO_TEST(ClassicVoices, NoClicksOnStrikeRestrikeAndRelease) {
    // A low sine has nothing above 4 kHz; a click would. The 0.3 s attack-free
    // body sets the reference.
    auto click = [](const Out& o) {
        double worst = 0.0;
        float a = 0.0f, b = 0.0f, c = 0.0f;
        for (float x : o.l) { // third difference: +18 dB/oct
            const float d = x - 3.0f * a + 3.0f * b - c;
            c = b; b = a; a = x;
            worst = std::max<double>(worst, std::fabs(d));
        }
        return worst;
    };
    const std::vector<Note> hits = {{0.0, 40, 1.0f, 0.3}, {0.2, 40, 0.3f, 0.3}, {0.4, 47, 1.0f, 0.2}, {0.55, 40, 0.8f, 0.3}};
    const double l = click(render<LadderMonoEngine>(with(kPlainLadder, {{lp::kWave, 7}, {lp::kCutoff, 1000}, {lp::kAttack, 0.005f}}), 1.2, hits));
    const double g = click(render<GfunkEngine>(with(kPlainGfunk, {{gp::kCutoff, 1000}, {gp::kAttack, 0.005f}}), 1.2, hits));
    const double p = click(render<OracleEngine>(with(kPlainOracle, {{op::kWaveA, 4}, {op::kCutoff, 1000}, {op::kAttack, 0.005f}}), 1.2, hits));
    std::printf("  worst third difference: ladder %.5f gfunk %.5f oracle %.5f\n", l, g, p);
    for (double v : {l, g, p}) ZERO_CHECK(v < 0.004);
}

ZERO_TEST(ClassicVoices, WheelAndPressureDoSomethingMusical) {
    for (const char* id : {"ladder_mono", "oracle", "gfunk"}) {
        auto run = [&](MidiEventType type, int d1, int d2) {
            EngineRegistry::instance().registerBuiltinEngines();
            auto e = EngineRegistry::instance().create(id);
            ZERO_CHECK(e->initialize(kSr, 256));
            MidiEvent m;
            m.type = type;
            m.data1 = static_cast<std::uint8_t>(d1);
            m.data2 = static_cast<std::uint8_t>(d2);
            if (d1 >= 0) e->handleEvent(m);
            return play(*e, 1.5, {{0.0, 57, 0.8f, 1.5}});
        };
        const auto plain = run(MidiEventType::ControlChange, 1, 0);
        const auto wheel = run(MidiEventType::ControlChange, 1, 127);
        // Pressure is cleared by reset(), so it is sent before the note only here.
        const auto press = run(MidiEventType::ChannelPressure, 127, 0);
        double dw = 0.0, ref = 0.0;
        for (std::size_t i = 30000; i < plain.l.size(); ++i) { dw += std::fabs(plain.l[i] - wheel.l[i]); ref += std::fabs(plain.l[i]); }
        ZERO_CHECK(dw > 0.05 * ref);
        // Pressure opens the filter: listen above the resting cutoff (2..4 kHz in
        // the default patches), where only the opened filter lets anything through.
        const double shut = brightness(plain.l, 5000, 0.5, 1.5), open = brightness(press.l, 5000, 0.5, 1.5);
        std::printf("  %s: wheel changes %.2f of the signal, energy above 5 kHz %.6f -> %.6f\n", id, dw / ref, shut, open);
        ZERO_CHECK(open > 1.5 * shut);
    }
}

ZERO_TEST(ClassicVoices, FactoryPresetsAreCompleteAndEvenlyLoud) {
    namespace fs = std::filesystem;
    EngineRegistry::instance().registerBuiltinEngines();
    std::map<std::string, int> count;
    for (const std::string id : {"ladder_mono", "oracle", "gfunk"}) {
        std::vector<fs::path> files;
        for (const auto& f : fs::directory_iterator(fs::path(ZERO_PRESETS_DIR) / id))
            if (f.path().extension() == ".json") files.push_back(f.path());
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            std::ifstream in(f);
            std::ostringstream text;
            text << in.rdbuf();
            Preset p;
            std::string err;
            ZERO_CHECK(presetFromJson(text.str(), p, err));
            if (p.engineId != id) continue; // the bank also holds patches for other engines
            ++count[id];
            auto e = EngineRegistry::instance().create(id);
            ZERO_CHECK(e->initialize(kSr, 256));
            for (const auto& d : e->parameterDescriptors())
                if (!p.parameters.count(d.id)) {
                    std::printf("  %s lacks parameter %u (%s)\n", f.filename().c_str(), d.id, d.name.c_str());
                    ZERO_CHECK(false);
                }
            ZERO_CHECK(p.name.size() <= 16);
            ZERO_CHECK(loadPresetIntoEngine(text.str(), *e, err));
            // The patches are levelled in their own register; C2 or C4 is close enough for a wide window.
            double best = 0.0, peak = 0.0;
            for (int note : {36, 60}) {
                e->reset();
                const auto o = play(*e, 2.5, {{0.0, note, 0.9f, 2.0}});
                for (double t = 0.0; t < 2.0; t += 0.1) best = std::max(best, std::sqrt(0.5 * (std::pow(rms(o.l, t, t + 0.4), 2) + std::pow(rms(o.r, t, t + 0.4), 2))));
                for (const auto* side : {&o.l, &o.r})
                    for (float v : *side) peak = std::max<double>(peak, std::fabs(v));
            }
            const double db = 20.0 * std::log10(best + 1e-9);
            if (db < -21.0 || db > -7.0 || peak >= 1.0) {
                std::printf("  %s: %.1f dBFS, peak %.2f\n", f.filename().c_str(), db, peak);
                ZERO_CHECK(false);
            }
        }
    }
    std::printf("  ladder_mono %d, oracle %d, gfunk %d presets\n", count["ladder_mono"], count["oracle"], count["gfunk"]);
    ZERO_CHECK(count["ladder_mono"] >= 72 && count["oracle"] >= 64 && count["gfunk"] >= 48);
}
