// ZERO-OS — character tests of the digital oscillator engines MUTANT and
// WAVESCAN: pitch of every model and table, sync, FM, chords, formants, string
// and bells, cycling envelope, matrix, warps, aliasing, glide, clicks and
// independence from the block size. Generic abuse lives in EngineStress.
#include "core/engine_registry.h"
#include "dsp/fixed_point.h"
#include "engines/mutant_engine.h"
#include "engines/mutant_models.h"
#include "engines/voice_filter.h"
#include "engines/wavescan_engine.h"
#include "engines/wavescan_tables.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace zero;

namespace {

constexpr double kSr = 44100.0;
using Signal = std::vector<float>;

double noteHz(double note) { return 440.0 * std::exp2((note - 69.0) / 12.0); }

// Magnitude of one frequency (Hann window); 1.0 = full-scale sine.
double tone(const Signal& x, double hz) {
    // Two rotating phasors instead of a sine per sample: the sweeps below ask
    // for thousands of frequencies.
    const double n = static_cast<double>(x.size()), a = 2.0 * M_PI * hz / kSr, b = 2.0 * M_PI / n;
    const double ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b);
    double re = 0.0, im = 0.0, c = 1.0, s = 0.0, wc = 1.0, ws = 0.0;
    for (float v : x) {
        const double y = (0.5 - 0.5 * wc) * v;
        re += y * c;
        im += y * s;
        const double t = c * ca - s * sa, u = wc * cb - ws * sb;
        s = c * sa + s * ca; c = t;
        ws = wc * sb + ws * cb; wc = u;
    }
    return 4.0 * std::sqrt(re * re + im * im) / n;
}

double rms(const Signal& x, std::size_t from = 0, std::size_t to = ~std::size_t{0}) {
    double s = 0.0;
    to = std::min(to, x.size());
    for (std::size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(to - from));
}

float peak(const Signal& x) {
    float p = 0.0f;
    for (float v : x) p = std::max(p, std::fabs(v));
    return p;
}

// Largest second difference: a click stands far out of a smooth wave.
float roughness(const Signal& x, std::size_t from, std::size_t to) {
    float p = 0.0f;
    for (std::size_t i = std::max<std::size_t>(from, 2); i < std::min(to, x.size()); ++i)
        p = std::max(p, std::fabs(x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return p;
}

// Energy-weighted mean frequency from a coarse bank of tones.
double centroid(const Signal& x) {
    double sum = 0.0, weighted = 0.0;
    for (double hz = 60.0; hz < 16000.0; hz *= 1.06) {
        const double a = tone(x, hz), e = a * a * hz; // bands get wider with hz
        sum += e;
        weighted += e * hz;
    }
    return weighted / (sum + 1e-20);
}

// Best period near `hz` by autocorrelation; returns the pitch error in cents.
double centsOff(const Signal& x, double hz) {
    const double period = kSr / hz;
    // Many periods for a fine resolution, an even number for the octave-down modulators.
    const int turns = 2 * std::max(1, static_cast<int>(1000.0 / period));
    const std::size_t n = x.size() / 2;
    const auto corr = [&](int lag) {
        double c = 0.0, a = 0.0, b = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double p = x[i], q = x[i + static_cast<std::size_t>(lag)];
            c += p * q; a += p * p; b += q * q;
        }
        return c / std::sqrt(a * b + 1e-20);
    };
    const int mid = static_cast<int>(period * turns + 0.5), reach = std::max(2, static_cast<int>(mid * 0.012));
    int best = mid;
    double top = -2.0;
    for (int lag = mid - reach; lag <= mid + reach; ++lag)
        if (const double c = corr(lag); c > top) { top = c; best = lag; }
    const double l = corr(best - 1), r = corr(best + 1), bend = l - 2.0 * top + r;
    const double lag = best + (bend < -1e-12 ? 0.5 * (l - r) / bend : 0.0);
    return -1200.0 * std::log2(lag / (period * turns));
}

struct Rig {
    std::unique_ptr<SynthEngine> e;
    Signal l, r;
    explicit Rig(const char* id) {
        if (std::string(id) == "mutant") e = std::make_unique<MutantEngine>();
        else e = std::make_unique<WavescanEngine>();
        ZERO_CHECK(e->initialize(kSr, 256));
    }
    void set(const std::string& name, float real) {
        for (const ParameterDescriptor& d : e->parameterDescriptors())
            if (d.name == name && d.group != "MACRO") { e->setParameter(d.id, mapRealToNormalized(d, real)); return; }
        std::printf("  no parameter %s\n", name.c_str());
        ZERO_CHECK(false);
    }
    void send(MidiEventType type, int d1, int d2) {
        MidiEvent ev;
        ev.type = type;
        ev.data1 = static_cast<std::uint8_t>(d1);
        ev.data2 = static_cast<std::uint8_t>(d2);
        e->handleEvent(ev);
    }
    // Renders and returns the middle of the stereo picture; l and r keep both sides.
    Signal play(double seconds, unsigned block = 64) {
        const std::size_t n = static_cast<std::size_t>(seconds * kSr);
        l.assign(n, 0.0f);
        r.assign(n, 0.0f);
        for (std::size_t i = 0; i < n; i += block)
            e->process(l.data() + i, r.data() + i, static_cast<unsigned>(std::min<std::size_t>(block, n - i)));
        Signal m(n);
        for (std::size_t i = 0; i < n; ++i) m[i] = 0.5f * (l[i] + r[i]);
        return m;
    }
    double correlation() const { // of the two sides of the last play()
        double lr = 0.0, ll = 0.0, rr = 0.0;
        for (std::size_t i = 0; i < l.size(); ++i) {
            lr += static_cast<double>(l[i]) * r[i];
            ll += static_cast<double>(l[i]) * l[i];
            rr += static_cast<double>(r[i]) * r[i];
        }
        return lr / std::sqrt(ll * rr + 1e-20);
    }
};

// MUTANT with everything around the oscillator out of the way.
Rig rawMutant(MutantModel model, float wave, float timbre, float shape) {
    Rig x("mutant");
    x.set("MODEL", static_cast<float>(model));
    x.set("WAVE", wave);
    x.set("TIMBRE", timbre);
    x.set("SHAPE", shape);
    x.set("CUTOFF", 20000.0f);
    x.set("RESO", 0.0f);
    x.set("DRIVE", 0.0f);
    x.set("SUSTAIN", 1.0f);
    x.set("RELEASE", 0.05f);
    x.set("LFO>TIMBRE", 0.0f);
    x.set("ENV>CUTOFF", 0.0f);
    x.set("SPREAD", 0.0f);
    return x;
}

Rig rawScan(int table, float scan) { // one table, no filter, nothing moving
    Rig x("wavescan");
    x.set("TABLE A", static_cast<float>(table));
    x.set("SCAN", scan);
    x.set("A/B MIX", 0.0f);
    x.set("UNISON", 0.0f);
    x.set("MOVE", 0.0f);
    x.set("W>SCAN", 0.0f);
    x.set("TYPE", 0.0f);
    x.set("CUTOFF", 20000.0f);
    x.set("RESO", 0.0f);
    x.set("DRIVE", 0.0f);
    x.set("ENV>CUT", 0.0f);
    x.set("SUSTAIN", 1.0f);
    x.set("RELEASE", 0.05f);
    x.set("SPREAD", 0.0f);
    return x;
}

double db(double ratio) { return 20.0 * std::log10(ratio + 1e-12); }

} // namespace

// --- MUTANT --------------------------------------------------------------------------------------

ZERO_TEST(Mutant, EveryModelPlaysInTune) {
    struct Case { MutantModel m; float w, t, s; };
    using M = MutantModel;
    const Case cases[] = {{M::Super, 0, 0, 0},         {M::Analog, .33f, 0, 0},     {M::Folder, .5f, .3f, .5f},
                          {M::Fm, 1.0f / 11, .5f, .3f}, {M::Harmonic, .3f, .4f, 0},  {M::Formant, .3f, .4f, .3f},
                          {M::Chord, 0, 0, 0},         {M::String, .3f, .7f, 0},    {M::String, 1, .7f, 0},
                          {M::Modal, 0, .5f, .6f},     {M::LoFi, .4f, 0, 0},        {M::PhaseDist, 0, .5f, .3f},
                          {M::Bass, .3f, .4f, 0},      {M::Glitch, 0, .375f, 0},    {M::Pulsar, .2f, .3f, .3f},
                          {M::Growl, .4f, .3f, .4f},   {M::Metal, 0, 0, 0}};
    for (const Case& c : cases)
        for (int note : {40, 57, 76}) {
            Rig x = rawMutant(c.m, c.w, c.t, c.s);
            x.e->noteOn(note, 1.0f);
            x.play(0.12);
            const Signal y = x.play(0.25);
            const double cents = centsOff(y, noteHz(note));
            const double limit = c.m == M::Chord || c.m == M::Super ? 8.0 : 4.0; // both beat on purpose
            if (std::fabs(cents) > limit || rms(y) < 0.004)
                std::printf("  model %d note %d: %.1f cents, rms %.4f\n", static_cast<int>(c.m), note, cents, rms(y));
            ZERO_CHECK(std::fabs(cents) <= limit);
            ZERO_CHECK(rms(y) > 0.004);
        }
}

ZERO_TEST(Mutant, ModelsAreMatchedInLoudness) {
    // Sustained models, one forte note.
    for (unsigned m = 0; m < MutantOsc::kModels; ++m) {
        const MutantModel model = static_cast<MutantModel>(m);
        if (model == MutantModel::String || model == MutantModel::Modal || model == MutantModel::Speech) continue;
        Rig x = rawMutant(model, 0.4f, 0.4f, 0.4f);
        x.e->noteOn(48, 1.0f);
        x.play(0.1);
        const Signal y = x.play(0.8);
        const double level = db(rms(y));
        if (level < -24.0 || level > -11.0) std::printf("  %s: %.1f dBFS\n", MutantOsc::modelNames()[m].c_str(), level);
        ZERO_CHECK(level > -24.0 && level < -11.0);
        ZERO_CHECK(peak(x.l) < 1.0f && peak(x.r) < 1.0f);
        double dc = 0.0;
        for (float v : y) dc += v;
        ZERO_CHECK(std::fabs(dc / static_cast<double>(y.size())) < 0.01);
    }
}

ZERO_TEST(Mutant, KnobsReshapeEveryModel) {
    // WAVE, TIMBRE and SHAPE all have to change the spectrum of every model.
    for (unsigned m = 0; m < MutantOsc::kModels; ++m)
        for (int knob = 0; knob < 3; ++knob) {
            double distance = 0.0; // the largest between low, middle and high ...
            for (float rest : {0.2f, 0.6f}) { // ... with the other two knobs here
                std::vector<double> before;
                for (float v : {0.1f, 0.5f, 0.9f}) {
                    Rig x = rawMutant(static_cast<MutantModel>(m), knob == 0 ? v : rest, knob == 1 ? v : rest, knob == 2 ? v : rest);
                    x.e->noteOn(48, 1.0f);
                    x.play(0.02);
                    const Signal y = x.play(0.4);
                    std::vector<double> bands;
                    for (int h = 1; h <= 80; ++h) bands.push_back(db(tone(y, h * noteHz(36)) + 1e-3)); // half harmonics: subs, fifths
                    double sum = 0.0;
                    int heard = 0; // harmonics that matter in at least one of the two
                    for (std::size_t i = 0; i < before.size(); ++i)
                        if (std::max(bands[i], before[i]) > -55.0) { sum += (bands[i] - before[i]) * (bands[i] - before[i]); ++heard; }
                    distance = std::max(distance, std::sqrt(sum / std::max(1, heard))); // rms, in dB
                    before = bands;
                }
            }
            if (distance < 3.0) std::printf("  %s knob %d: only %.2f dB\n", MutantOsc::modelNames()[m].c_str(), knob, distance);
            ZERO_CHECK(distance >= 2.0);
        }
}

ZERO_TEST(Mutant, HardSyncKeepsTheNoteAndMovesTheFormant) {
    double before = 0.0;
    for (float sync : {0.0f, 0.4f, 0.8f}) {
        Rig x = rawMutant(MutantModel::Analog, 0.333f, sync, 0.0f);
        x.e->noteOn(45, 1.0f);
        x.play(0.1);
        const Signal y = x.play(0.4);
        double weighted = 0.0, sum = 0.0; // mean harmonic, by energy
        for (int h = 1; h <= 80; ++h) { const double a = tone(y, h * 110.0); sum += a * a; weighted += h * a * a; }
        const double c = weighted / sum;
        std::printf("  sync %.1f: %.1f cents, centre at harmonic %.1f\n", sync, centsOff(y, 110.0), c);
        ZERO_CHECK(std::fabs(centsOff(y, 110.0)) < 2.0);
        ZERO_CHECK(c > before * 1.1);
        before = c;
    }
}

ZERO_TEST(Mutant, ChordModelPlaysItsIntervals) {
    // Type 3 of 15 is minor, type 8 major: thirds of 3 and 4 semitones.
    for (bool major : {false, true}) {
        Rig x = rawMutant(MutantModel::Chord, (major ? 8.0f : 3.0f) / 14.0f, 0.0f, 0.0f);
        x.e->noteOn(48, 1.0f);
        x.play(0.2);
        const Signal y = x.play(0.8);
        const double minorThird = tone(y, noteHz(51)), majorThird = tone(y, noteHz(52)), fifth = tone(y, noteHz(55));
        std::printf("  %s: m3 %.4f M3 %.4f P5 %.4f\n", major ? "major" : "minor", minorThird, majorThird, fifth);
        ZERO_CHECK((major ? majorThird : minorThird) > 8.0 * (major ? minorThird : majorThird));
        ZERO_CHECK(fifth > 0.02);
    }
}

ZERO_TEST(Mutant, FmIndexAddsSidebandsAtTheRatio) {
    const auto play = [](float index) {
        Rig x = rawMutant(MutantModel::Fm, 6.0f / 11.0f, index, 0.0f); // ratio 3
        x.e->noteOn(57, 1.0f);
        x.play(0.1);
        return x.play(0.4);
    };
    const Signal pure = play(0.0f), rich = play(0.5f);
    ZERO_CHECK(tone(pure, 220.0) > 50.0 * tone(pure, 880.0)); // carrier alone
    ZERO_CHECK(tone(rich, 880.0) > 0.15 * tone(rich, 220.0)); // carrier + modulator
    ZERO_CHECK(tone(rich, 440.0) > 0.15 * tone(rich, 220.0)); // |carrier - modulator|
    ZERO_CHECK(tone(rich, 660.0) < 0.05 * tone(rich, 220.0)); // nothing on the third harmonic
}

ZERO_TEST(Mutant, FormantStaysPutWhileTheNoteMoves) {
    // Vowel "I" (WAVE 0.5): a strong second formant near 2.2 kHz for any note.
    for (int note : {41, 48, 53}) {
        Rig x = rawMutant(MutantModel::Formant, 0.5f, 0.4545f, 0.2f);
        x.e->noteOn(note, 1.0f);
        x.play(0.1);
        const Signal y = x.play(0.4);
        double best = 0.0, where = 0.0;
        for (double h = std::ceil(1300.0 / noteHz(note)); h * noteHz(note) < 3600.0; h += 1.0)
            if (const double a = tone(y, h * noteHz(note)); a > best) { best = a; where = h * noteHz(note); }
        std::printf("  note %d: upper formant at %.0f Hz\n", note, where);
        ZERO_CHECK(where > 1900.0 && where < 3300.0);
    }
}

ZERO_TEST(Mutant, StringAndBellRingAndDieAway) {
    for (MutantModel m : {MutantModel::String, MutantModel::Modal}) {
        double shortTail = 0.0;
        for (float decay : {0.2f, 0.8f}) {
            Rig x = m == MutantModel::String ? rawMutant(m, 0.3f, decay, 0.0f) : rawMutant(m, 0.5f, 0.4f, decay);
            x.e->noteOn(57, 1.0f);
            const double start = rms(x.play(0.1)), tail = rms(x.play(0.8), static_cast<std::size_t>(0.6 * kSr)) / start;
            std::printf("  model %d decay %.1f: tail %.1f dB\n", static_cast<int>(m), decay, db(tail));
            ZERO_CHECK(start > 0.03 && tail < 0.8);
            if (decay > 0.5f) ZERO_CHECK(tail > 4.0 * shortTail);
            shortTail = tail;
        }
    }
}

ZERO_TEST(Mutant, CyclingEnvelopeLoopsLikeAnLfo) {
    // Rise 50 ms + hold 1 ms + fall 50 ms on the filter: ten sweeps a second.
    Rig x = rawMutant(MutantModel::Super, 0.0f, 0.0f, 0.0f);
    x.set("CYC MODE", 1.0f);
    x.set("RISE", 0.05f);
    x.set("FALL", 0.05f);
    x.set("CURVE", 0.0f);
    x.set("CUTOFF", 150.0f);
    x.set("CYC>CUTOFF", 0.8f);
    x.e->noteOn(45, 1.0f);
    const Signal y = x.play(2.0);
    std::vector<double> level; // brightness, one period of the note at a time
    for (std::size_t i = 2; i + 401 < y.size(); i += 401) {
        double s = 0.0;
        for (std::size_t k = i; k < i + 401; ++k) { const double d = y[k] - 2.0 * y[k - 1] + y[k - 2]; s += d * d; }
        level.push_back(std::sqrt(s));
    }
    const double middle = *std::max_element(level.begin() + 22, level.end()) * 0.4;
    int sweeps = 0;
    for (std::size_t i = 23; i < level.size(); ++i) sweeps += level[i - 1] < middle && level[i] >= middle;
    std::printf("  %d sweeps in 1.8 s\n", sweeps);
    ZERO_CHECK(sweeps >= 16 && sweeps <= 19);

    // In ENV mode the same envelope happens once.
    x.set("CYC MODE", 0.0f);
    x.e->reset();
    x.e->noteOn(45, 1.0f);
    x.play(0.5);
    ZERO_CHECK(centroid(x.play(0.3)) < 400.0);
}

ZERO_TEST(Mutant, MatrixWheelAndPressureReachTheirTargets) {
    const auto play = [](const std::function<void(Rig&)>& prepare) {
        Rig x = rawMutant(MutantModel::Super, 0.0f, 0.0f, 0.0f);
        x.set("CUTOFF", 300.0f);
        prepare(x);
        x.e->noteOn(45, 1.0f);
        x.play(0.3);
        const Signal y = x.play(0.3);
        return tone(y, 1650.0) / tone(y, 110.0);
    };
    const double plain = play([](Rig&) {});
    ZERO_CHECK(play([](Rig& x) { x.set("ENV>CUTOFF", 0.5f); }) > 4.0 * plain);
    ZERO_CHECK(play([](Rig& x) { x.set("WHEEL", 4.0f); x.send(MidiEventType::ControlChange, 1, 127); }) > 4.0 * plain);
    ZERO_CHECK(play([](Rig& x) { x.set("PRS>CUTOFF", 0.5f); x.send(MidiEventType::ChannelPressure, 127, 0); }) > 4.0 * plain);
    // ENV>PITCH at full depth and full sustain: exactly two octaves up.
    Rig x = rawMutant(MutantModel::Analog, 0.333f, 0.0f, 0.0f);
    x.set("ENV>PITCH", 1.0f);
    x.e->noteOn(45, 1.0f);
    x.play(1.2);
    ZERO_CHECK(std::fabs(centsOff(x.play(0.25), 440.0)) < 6.0);
}

ZERO_TEST(Mutant, FilterTypesCutWhereTheySay) {
    // Noise through each type at 1 kHz: level three octaves below, at and above.
    struct Case { VoiceFilter::Type type; bool low, high; };
    const Case cases[] = {{VoiceFilter::Lp12, true, false}, {VoiceFilter::Bp12, false, false}, {VoiceFilter::Hp12, false, true},
                          {VoiceFilter::Notch, true, true}, {VoiceFilter::Lp24, true, false},  {VoiceFilter::Acid, true, false}};
    dsp::NoiseGen rng;
    rng.seed(9);
    Signal noise(1 << 14);
    for (float& v : noise) v = 0.1f * rng.next();
    const auto band = [](const Signal& x, double hz) {
        double s = 0.0;
        for (double f = hz * 0.8; f < hz * 1.25; f *= 1.01) { const double a = tone(x, f); s += a * a; }
        return std::sqrt(s);
    };
    for (const Case& c : cases) {
        VoiceFilter f;
        f.reset(c.type);
        Signal l = noise, r = noise;
        for (std::size_t i = 0; i < l.size(); i += 16) {
            f.set(1000.0f, 0.2f, 0.0f, true, 1.0f / 44100.0f, 1.0f / 16.0f);
            f.process(l.data() + i, r.data() + i, 16);
        }
        ZERO_CHECK(l == r); // both sides are the same filter
        const double low = db(band(l, 125.0) / band(noise, 125.0)), high = db(band(l, 8000.0) / band(noise, 8000.0));
        const double mid = db(band(l, 1000.0) / band(noise, 1000.0));
        std::printf("  type %d: low %.1f mid %.1f high %.1f dB\n", static_cast<int>(c.type), low, mid, high);
        ZERO_CHECK(c.low ? low > -8.0 : low < -12.0);
        ZERO_CHECK(c.high ? high > -8.0 : high < -12.0);
        if (c.type == VoiceFilter::Notch) ZERO_CHECK(mid < low - 3.0);
        if (c.type == VoiceFilter::Bp12) ZERO_CHECK(mid > low + 10.0 && mid > high + 10.0);
    }
}

ZERO_TEST(Mutant, UnisonIsWideAndGlideArrives) {
    Rig x = rawMutant(MutantModel::PhaseDist, 0.0f, 0.5f, 0.0f);
    x.set("VOICES", 3.0f);
    x.set("SPREAD", 1.0f);
    x.set("DETUNE", 0.6f);
    x.e->noteOn(57, 1.0f);
    x.play(0.2);
    x.play(0.5);
    std::printf("  unison correlation %.2f\n", x.correlation());
    ZERO_CHECK(x.correlation() < 0.85);

    Rig g = rawMutant(MutantModel::Analog, 0.333f, 0.0f, 0.0f);
    g.set("VOICES", 2.0f); // LEGATO
    g.set("GLIDE", 0.4f);
    g.e->noteOn(45, 1.0f);
    g.play(0.3);
    g.e->noteOn(57, 1.0f);
    const double early = tone(g.play(0.05), 220.0);
    g.play(0.8);
    const Signal late = g.play(0.25);
    ZERO_CHECK(early < 0.6 * tone(late, 220.0)); // still on its way
    ZERO_CHECK(std::fabs(centsOff(late, 220.0)) < 3.0);
}

ZERO_TEST(Mutant, ModelChangeAndNoteEdgesDoNotClick) {
    // A dark, smooth sound: whatever happens around it must stay as smooth.
    for (int what = 0; what < 3; ++what) {
        Rig x = rawMutant(MutantModel::Bass, 0.0f, 0.0f, 1.0f);
        x.set("VOICES", 1.0f);
        x.set("CUTOFF", 400.0f);
        x.set("ATTACK", 0.01f);
        x.e->noteOn(45, 1.0f);
        const Signal on = x.play(0.4);
        const float steady = roughness(on, 9000, on.size());
        ZERO_CHECK(roughness(on, 0, 2000) < 12.0f * steady + 1e-3f);
        if (what == 0) x.set("MODEL", static_cast<float>(MutantModel::Folder));
        if (what == 1) x.e->noteOff(45);
        if (what == 2) x.set("TYPE", 1.0f);
        const Signal after = x.play(0.1);
        // A bare cut of this note would be a jump of about `peak(on)`.
        std::printf("  case %d: roughness %.5f after, %.5f steady, peak %.2f\n", what, roughness(after, 0, after.size()), steady, peak(on));
        ZERO_CHECK(roughness(after, 0, after.size()) < 0.012f * peak(on));
    }
}

ZERO_TEST(Mutant, OutputDoesNotDependOnTheBlockSize) {
    for (unsigned m = 0; m < MutantOsc::kModels; ++m) {
        const auto play = [m](unsigned block) {
            Rig x = rawMutant(static_cast<MutantModel>(m), 0.6f, 0.5f, 0.6f);
            x.set("CYC MODE", 1.0f);
            x.set("CYC>WAVE", -0.4f);
            x.e->noteOn(50, 0.9f);
            x.e->noteOn(57, 0.7f);
            return x.play(0.25, block);
        };
        const bool same = play(256) == play(37);
        if (!same) std::printf("  %s depends on it\n", MutantOsc::modelNames()[m].c_str());
        ZERO_CHECK(same);
    }
}

// --- WAVESCAN ------------------------------------------------------------------------------------

ZERO_TEST(WaveTables, FramesAreBandLimitedAndEvenlyLoud) {
    const WaveTableBank& bank = WaveTableBank::instance();
    ZERO_CHECK(WaveTableBank::names().size() == WaveTableBank::kTables);
    double worst = 0.0, quiet = 1.0, loud = 0.0;
    for (unsigned t = 0; t < WaveTableBank::kTables; ++t)
        for (unsigned f : {0u, 13u, 31u})
            for (unsigned m : {2u, 4u, 6u}) {
                const unsigned n = WaveTableBank::size(m), top = WaveTableBank::harmonics(m);
                const std::int16_t* w = bank.data(t, m) + f * (n + 1);
                ZERO_CHECK(w[n] == w[0]);
                double total = 0.0, above = 0.0, dc = 0.0;
                for (unsigned i = 0; i < n; ++i) { total += static_cast<double>(w[i]) * w[i]; dc += w[i]; }
                for (unsigned h = top + 1; h < n / 2; ++h) {
                    double re = 0.0, im = 0.0;
                    for (unsigned i = 0; i < n; ++i) {
                        re += w[i] * std::cos(2.0 * M_PI * h * i / n);
                        im += w[i] * std::sin(2.0 * M_PI * h * i / n);
                    }
                    above += 2.0 * (re * re + im * im) / n;
                }
                if (total > 1.0e4 * n && above / total > 1e-5) std::printf("  t%u f%u m%u %.1f dB\n", t, f, m, 0.5 * db(above / total));
                if (total > 1.0e4 * n) worst = std::max(worst, std::sqrt(above / total)); // below that only rounding is left
                ZERO_CHECK(std::fabs(dc / n) < 80.0); // half a percent of full scale
                if (m == 2) {
                    const double level = std::sqrt(total / n) / WaveTableBank::kScale;
                    quiet = std::min(quiet, level);
                    loud = std::max(loud, level);
                }
            }
    std::printf("  above the limit %.1f dB, frame rms %.2f .. %.2f\n", db(worst), quiet, loud);
    ZERO_CHECK(worst < 0.01);
    ZERO_CHECK(loud < 0.5 && quiet > 0.08);
}

ZERO_TEST(WaveTables, ScanIsSmoothFromFrameToFrame) {
    // Except for the stepped tables, neighbouring frames resemble each other.
    const WaveTableBank& bank = WaveTableBank::instance();
    const auto names = WaveTableBank::names();
    const unsigned n = WaveTableBank::size(2);
    const auto likeness = [n](const std::int16_t* a, const std::int16_t* b) {
        double ab = 0.0, aa = 1.0, bb = 1.0;
        for (unsigned i = 0; i < n; ++i) {
            const double p = a[i], q = b[i];
            ab += p * q; aa += p * p; bb += q * q;
        }
        return ab / std::sqrt(aa * bb);
    };
    for (unsigned t = 0; t < WaveTableBank::kTables; ++t) {
        if (names[t] == "BITS" || names[t] == "CHIP") continue;
        const std::int16_t* w = bank.data(t, 2);
        double worst = 1.0;
        for (unsigned f = 0; f + 1 < WaveTableBank::kFrames; ++f) worst = std::min(worst, likeness(w + f * (n + 1), w + (f + 1) * (n + 1)));
        const double ends = likeness(w, w + (WaveTableBank::kFrames - 1) * (n + 1));
        std::printf("  %s: neighbours %.2f, ends %.2f\n", names[t].c_str(), worst, ends);
        ZERO_CHECK(worst > 0.35); // no jump between neighbours ...
        ZERO_CHECK(ends < 0.95);  // ... yet the ends of the scan differ
    }
}

ZERO_TEST(Wavescan, EveryTablePlaysInTuneAndAtLevel) {
    for (unsigned t = 0; t < WaveTableBank::kTables; ++t) {
        Rig x = rawScan(static_cast<int>(t), 0.3f);
        x.e->noteOn(52, 1.0f);
        x.play(0.1);
        const Signal y = x.play(0.3);
        const double cents = centsOff(y, noteHz(52)), level = db(rms(y));
        if (std::fabs(cents) > 1.5 || level < -26.0 || level > -12.0) std::printf("  table %u: %.2f cents, %.1f dBFS\n", t, cents, level);
        ZERO_CHECK(std::fabs(cents) < 1.5);
        ZERO_CHECK(level > -26.0 && level < -12.0);
    }
}

ZERO_TEST(Wavescan, HighNotesStayCleanOfAliases) {
    // Everything that is not a harmonic, below 9 kHz, against the note itself.
    for (int warp : {0, 1, 2, 3, 6}) // OFF BEND SYNC MIRROR CRUSH
        for (int note : {72, 88}) {
            Rig x = rawScan(0, 0.5f); // saw
            x.set("WARP TYPE", static_cast<float>(warp));
            x.set("WARP", 0.5f);
            x.e->noteOn(note, 1.0f);
            x.play(0.1);
            const Signal y = x.play(0.5);
            const double hz = noteHz(note);
            double noise = 0.0, wanted = 0.0;
            for (double f = 100.0; f < 9000.0; f += 2.0)
                if (std::fabs(f - std::round(f / hz) * hz) > 12.0) noise = std::max(noise, tone(y, f));
            for (double h = 1.0; h * hz < 9000.0; h += 1.0) wanted = std::max(wanted, tone(y, h * hz));
            std::printf("  warp %d note %d: worst alias %.1f dB\n", warp, note, db(noise / wanted));
            ZERO_CHECK(noise < 0.02 * wanted); // -34 dB
        }
}

ZERO_TEST(Wavescan, ScanAndItsEnvelopeMoveTheWave) {
    // HARMONIC (3) puts one partial after the other in front.
    const double hz = noteHz(45);
    const auto strongest = [hz](const Signal& y) {
        int best = 2;
        for (int h = 2; h < 36; ++h) if (tone(y, h * hz) > tone(y, best * hz)) best = h;
        return best;
    };
    int before = 1;
    for (float scan : {0.1f, 0.4f, 0.7f, 1.0f}) {
        Rig x = rawScan(3, scan);
        x.e->noteOn(45, 1.0f);
        x.play(0.1);
        const int h = strongest(x.play(0.3));
        std::printf("  scan %.1f: harmonic %d\n", scan, h);
        ZERO_CHECK(std::abs(h - static_cast<int>(1.5f + 31.0f * scan)) <= 1 && h > before);
        before = h;
    }
    Rig x = rawScan(3, 0.1f);
    x.set("W>SCAN", 0.8f);
    x.set("W DECAY", 0.3f);
    x.set("W SUSTAIN", 0.0f);
    x.e->noteOn(45, 1.0f);
    const int early = strongest(x.play(0.05));
    x.play(2.5);
    const int late = strongest(x.play(0.2));
    std::printf("  wave envelope: harmonic %d falls to %d\n", early, late);
    ZERO_CHECK(early > late + 8 && late <= 5);
}

ZERO_TEST(Wavescan, WarpsChangeTheSpectrumNotThePitch) {
    for (int warp = 1; warp <= 7; ++warp) {
        Rig dry = rawScan(3, 0.2f);
        dry.e->noteOn(45, 1.0f);
        dry.play(0.1);
        const Signal a = dry.play(0.4);
        Rig x = rawScan(3, 0.2f);
        x.set("WARP TYPE", static_cast<float>(warp));
        x.set("WARP", 0.6f);
        x.set("B FINE", 0.0f);
        x.e->noteOn(45, 1.0f);
        x.play(0.1);
        const Signal b = x.play(0.4);
        double distance = 0.0;
        for (int h = 1; h <= 40; ++h) distance += std::fabs(db(tone(a, h * 110.0) + 1e-4) - db(tone(b, h * 110.0) + 1e-4)) / 40.0;
        std::printf("  warp %d: %.1f dB away, %.2f cents\n", warp, distance, centsOff(b, 110.0));
        ZERO_CHECK(distance > 3.0);
        ZERO_CHECK(std::fabs(centsOff(b, 110.0)) < 1.5);
    }
}

ZERO_TEST(Wavescan, UnisonSubAndSecondOscillator) {
    Rig x = rawScan(0, 0.5f);
    x.set("UNISON", 2.0f);
    x.set("DETUNE", 0.6f);
    x.set("SPREAD", 1.0f);
    x.e->noteOn(57, 1.0f);
    x.play(0.2);
    x.play(0.5);
    std::printf("  unison correlation %.2f\n", x.correlation());
    ZERO_CHECK(x.correlation() < 0.8);

    Rig s = rawScan(0, 0.0f); // sine
    s.set("SUB", 1.0f);
    s.set("A/B MIX", 0.5f);
    s.set("TABLE B", 0.0f);
    s.set("B SEMI", 7.0f);
    s.set("B FINE", 0.0f);
    s.e->noteOn(57, 1.0f);
    s.play(0.1);
    const Signal y = s.play(0.5);
    ZERO_CHECK(tone(y, 110.0) > 0.05 && tone(y, 220.0) > 0.05 && tone(y, noteHz(64)) > 0.05);
}

ZERO_TEST(Wavescan, SetupChangesFadeInsteadOfClicking) {
    const std::pair<const char*, float> changes[] = {{"TABLE A", 2.0f}, {"UNISON", 2.0f}, {"WARP TYPE", 2.0f}, {"TYPE", 4.0f}};
    for (const auto& [name, value] : changes) {
        Rig x = rawScan(0, 0.0f); // a sine
        x.set("VOICES", 1.0f);
        x.e->noteOn(57, 1.0f);
        const Signal on = x.play(0.4);
        const float steady = roughness(on, 9000, on.size());
        x.set(name, value);
        const Signal after = x.play(0.2); // fades out and in again within 6 ms
        std::printf("  %s: %.5f against %.5f\n", name, roughness(after, 0, 64), steady);
        ZERO_CHECK(roughness(after, 0, 64) < 6.0f * steady + 1e-4f); // the end of the old sound
        ZERO_CHECK(rms(after, 2000) > 0.01);
    }
}

ZERO_TEST(Wavescan, InstancesShareTheTables) {
    const std::int16_t* first = WaveTableBank::instance().data(5, 0);
    Rig a("wavescan"), b("wavescan");
    ZERO_CHECK(WaveTableBank::instance().data(5, 0) == first);
    a.e->noteOn(60, 1.0f);
    b.e->noteOn(60, 1.0f);
    ZERO_CHECK(a.play(0.2) == b.play(0.2)); // and nothing else is shared
}

ZERO_TEST(Wavescan, TwoThreadsCanInitializeAtOnce) {
    // The panel's randomizer builds a second instance beside the playing one.
    // Run alone, this is also the first use of the bank: both threads race for it.
    std::unique_ptr<WavescanEngine> engines[2];
    bool ok[2] = {};
    std::thread threads[2];
    for (int i = 0; i < 2; ++i)
        threads[i] = std::thread([&, i] {
            engines[i] = std::make_unique<WavescanEngine>();
            ok[i] = engines[i]->initialize(kSr, 256);
        });
    for (std::thread& t : threads) t.join();
    ZERO_CHECK(ok[0] && ok[1]);
    Signal out[2];
    for (int i = 0; i < 2; ++i) {
        out[i].assign(8192, 0.0f);
        Signal right(8192, 0.0f);
        engines[i]->noteOn(60, 1.0f);
        for (unsigned at = 0; at < 8192; at += 256) engines[i]->process(out[i].data() + at, right.data() + at, 256);
    }
    ZERO_CHECK(rms(out[0]) > 0.01);
    ZERO_CHECK(out[0] == out[1]);
}

ZERO_TEST(Wavescan, OutputDoesNotDependOnTheBlockSize) {
    for (int warp = 0; warp <= 7; ++warp) {
        const auto play = [warp](unsigned block) {
            Rig x("wavescan");
            x.set("WARP TYPE", static_cast<float>(warp));
            x.set("WARP", 0.5f);
            x.set("LFO>WARP", 0.5f);
            x.set("LFO RATE", 9.0f);
            x.set("MOVE", 1.0f);
            x.set("SUB", 0.4f);
            x.set("NOISE", 0.3f);
            x.e->noteOn(50, 0.9f);
            x.e->noteOn(57, 0.7f);
            return x.play(0.25, block);
        };
        ZERO_CHECK(play(256) == play(37));
    }
}

ZERO_TEST(Wavescan, IntegerMultipliesMatchTheirDefinition) {
    for (std::int32_t a : {-32768, -12345, -1, 0, 1, 777, 32767})
        for (std::int32_t b : {-32767, -4096, -1, 0, 3, 16384, 32767}) {
            ZERO_CHECK(dsp::mul16(a, b) == a * b);
            ZERO_CHECK(dsp::mulAdd16(a, b, 1000) == a * b + 1000);
            const std::int32_t wide = a * 50000;
            const std::int32_t want = static_cast<std::int32_t>((static_cast<std::int64_t>(wide) * b) >> 16);
            ZERO_CHECK(dsp::mulHigh(wide, b) == want);
            ZERO_CHECK(dsp::mulAddHigh(wide, b, -7) == want - 7);
        }
}
