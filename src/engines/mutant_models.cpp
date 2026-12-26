#include "engines/mutant_models.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace zero {

using namespace dsp;

namespace {

constexpr float kInv32 = 1.0f / 4294967296.0f;
constexpr std::uint32_t kQuarter = 0x40000000u;

// Phase offset in turns (|t| < 2048) as a 32-bit phase; wraps for free.
inline std::uint32_t turns(float t) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(t * 1048576.0f)) << 12;
}
// 0 <= t <= 1 as a 32-bit phase. The conversion stays below 2^30: results near
// 2^31 send the Pi Zero's float unit to the kernel's emulation (thousands of cycles).
inline std::uint32_t phaseOf(float t) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(t * 1073741760.0f)) << 2;
}
inline float absf(float x) { return x < 0.0f ? -x : x; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float unit(float x) { return clampf(x, 0.0f, 1.0f); }
inline float smooth(float x) { x = unit(x); return x * x * (3.0f - 2.0f * x); }
// -cos(2 pi x) for x in [0, 1]
inline float bump(float x) { return sinTurnsBipolar(0.25f - absf(x - 0.5f)); }

// atan with an error below 0.004 rad: enough to tune a string loop.
inline float atanFast(float x) {
    const float a = absf(x);
    float r;
    if (a <= 1.0f) r = a * (0.785398f + 0.273f * (1.0f - a));
    else { const float b = 1.0f / a; r = 1.570796f - b * (0.785398f + 0.273f * (1.0f - b)); }
    return x < 0.0f ? -r : r;
}

// log2 of a positive normal number, error below 0.01.
inline float log2Fast(float x) {
    std::uint32_t bits;
    std::memcpy(&bits, &x, sizeof(bits));
    const float m = static_cast<float>(bits & 0x7FFFFFu) * (1.0f / 8388608.0f);
    return static_cast<float>(static_cast<int>(bits >> 23) - 127) + m * (1.34f - 0.34f * m);
}

// Knob travel over a list of stops: 60 % of the way sits exactly on a stop, the
// rest glides to the next one, so useful ratios are easy to find.
inline float stops(float x, const float* v, unsigned n) {
    const float pos = unit(x) * static_cast<float>(n - 1);
    unsigned i = static_cast<unsigned>(pos);
    if (i >= n - 1) return v[n - 1];
    return lerp(v[i], v[i + 1], smooth((pos - static_cast<float>(i) - 0.3f) * 2.5f));
}

// Saw > square > thin pulse on one knob: amount of a second, inverted saw and
// its phase distance.
inline float secondSaw(float x) { return minf(1.0f, 2.0f * x); }
inline std::uint32_t pulseFrom(float x) { return pulseWidth(0.5f - 0.86f * maxf(0.0f, x - 0.5f)); }

constexpr unsigned kChords = 15;
const float kChordTable[kChords][4] = {
    {0.0f, 12.0f, 0.07f, 12.06f}, // octaves
    {0.0f, 7.0f, 12.0f, 19.0f},   // fifths
    {0.0f, 2.0f, 7.0f, 12.0f},    // sus2
    {0.0f, 3.0f, 7.0f, 12.0f},    // minor
    {0.0f, 3.0f, 7.0f, 10.0f},    // minor 7
    {0.0f, 3.0f, 10.0f, 14.0f},   // minor 9
    {0.0f, 3.0f, 10.0f, 17.0f},   // minor 11
    {0.0f, 5.0f, 7.0f, 12.0f},    // sus4
    {0.0f, 4.0f, 7.0f, 12.0f},    // major
    {0.0f, 4.0f, 7.0f, 11.0f},    // major 7
    {0.0f, 4.0f, 11.0f, 14.0f},   // major 9
    {0.0f, 4.0f, 7.0f, 10.0f},    // dominant 7
    {0.0f, 4.0f, 9.0f, 14.0f},    // 6/9
    {0.0f, 3.0f, 6.0f, 9.0f},     // diminished
    {0.0f, 4.0f, 8.0f, 12.0f},    // augmented
};

// Average formants of five sung vowels: Hz and relative level.
const float kVowelHz[5][3] = {{740.0f, 1180.0f, 2550.0f}, {500.0f, 1820.0f, 2560.0f}, {290.0f, 2250.0f, 3000.0f},
                              {460.0f, 830.0f, 2500.0f}, {320.0f, 720.0f, 2350.0f}};
const float kVowelGain[5][3] = {{1.0f, 0.70f, 0.34f}, {1.0f, 0.55f, 0.36f}, {1.0f, 0.40f, 0.34f},
                                {1.0f, 0.55f, 0.16f}, {1.0f, 0.34f, 0.12f}};

struct Phoneme { float hz[3]; float gain[3]; float voiced, noise; };
enum : std::uint8_t { P_A, P_E, P_I, P_O, P_U, P_R, P_L, P_M, P_S, P_H, P_Z, P_STOP };
const Phoneme kPhonemes[] = {
    {{740, 1180, 2550}, {1.0f, 0.7f, 0.35f}, 1.0f, 0.0f},   // A
    {{500, 1820, 2560}, {1.0f, 0.6f, 0.4f}, 1.0f, 0.0f},    // E
    {{290, 2250, 3000}, {1.0f, 0.5f, 0.4f}, 1.0f, 0.0f},    // I
    {{460, 830, 2500}, {1.0f, 0.6f, 0.15f}, 1.0f, 0.0f},    // O
    {{320, 720, 2350}, {1.0f, 0.4f, 0.1f}, 1.0f, 0.0f},     // U
    {{430, 1250, 1600}, {0.9f, 0.6f, 0.6f}, 0.8f, 0.0f},    // R
    {{360, 1050, 2800}, {0.9f, 0.3f, 0.2f}, 0.8f, 0.0f},    // L
    {{250, 1100, 2200}, {0.9f, 0.12f, 0.06f}, 0.7f, 0.0f},  // M
    {{2600, 5200, 7600}, {0.3f, 0.9f, 1.0f}, 0.0f, 0.7f},   // S
    {{700, 1500, 2600}, {0.6f, 0.6f, 0.4f}, 0.05f, 0.45f},  // H
    {{260, 4600, 6800}, {0.8f, 0.6f, 0.8f}, 0.6f, 0.35f},   // Z
    {{300, 900, 2300}, {0.5f, 0.2f, 0.1f}, 0.02f, 0.0f},    // closed lips
};
constexpr unsigned kWords = 10, kWordLen = 5;
const std::uint8_t kWordTable[kWords][kWordLen] = {
    {P_U, P_A, P_U, P_U, P_U},      // "wow"
    {P_I, P_E, P_A, P_A, P_A},      // "yeah"
    {P_H, P_E, P_L, P_O, P_U},      // "hello"
    {P_M, P_A, P_M, P_A, P_A},      // "mama"
    {P_R, P_O, P_STOP, P_O, P_S},   // "robos"
    {P_S, P_E, P_I, P_S, P_O},      // "say so"
    {P_I, P_O, P_I, P_O, P_O},      // "yo-yo"
    {P_A, P_L, P_I, P_E, P_M},      // "alien"
    {P_Z, P_E, P_R, P_O, P_O},      // "zero"
    {P_STOP, P_A, P_STOP, P_A, P_I}, // "papai"
};

// Mode ratios of four struck bodies; WAVE travels from one to the next.
constexpr unsigned kBodies = 4;
const float kBody[kBodies][10] = {
    {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.01f, 7.02f, 8.04f, 9.07f, 10.1f},           // string-like
    {1.0f, 1.004f, 2.756f, 2.77f, 5.404f, 5.44f, 8.933f, 9.0f, 13.34f, 18.64f},  // free bar
    {0.5f, 1.0f, 1.19f, 1.503f, 2.0f, 2.51f, 2.66f, 3.02f, 4.17f, 5.43f},        // bell
    {1.0f, 1.47f, 2.09f, 2.56f, 3.39f, 4.11f, 4.98f, 5.87f, 7.02f, 8.51f},       // plate
};

} // namespace

const std::vector<std::string>& MutantOsc::modelNames() {
    static const std::vector<std::string> names = {
        "SUPERWAVE", "V-ANALOG", "FOLDER", "2-OP FM", "HARMONIC", "FORMANT", "SPEECH", "CHORD", "STRING", "MODAL",
        "LO-FI",     "PARTICLE", "PHASE",  "BASS",    "SWARM",    "GLITCH",  "PULSAR", "GROWL", "METAL",  "DRUM"};
    return names;
}

float MutantOsc::level() const {
    static constexpr float kLevel[kModels] = {
        0.95f, 0.85f, 0.75f, 0.75f, 0.75f, 1.05f, 1.30f, 0.72f, 1.25f, 0.95f, // SUPERWAVE .. MODAL
        0.90f, 1.30f, 1.05f, 0.78f, 0.78f, 1.05f, 1.10f, 0.90f, 1.60f, 0.65f  // LO-FI .. DRUM
    };
    return kLevel[static_cast<unsigned>(model_)];
}

void MutantOsc::prepare(float sampleRate, std::uint32_t seed) {
    sr_ = sampleRate;
    invSr_ = 1.0f / sampleRate;
    rng_.seed(seed);
    dcR_ = 1.0f - kTwoPi * 18.0f * invSr_;
    unsigned size = 1024; // the longest string: a period at 26 Hz
    while (static_cast<float>(size) * 26.0f < sampleRate + 512.0f) size *= 2;
    line_.assign(size, 0.0f);
    string_.mask = size - 1;
    model_ = MutantModel::Super;
    snap_ = true;
}

void MutantOsc::setModel(MutantModel m) {
    model_ = m;
    strike(vel_, true);
}

void MutantOsc::strike(float velocity, bool fromSilence) {
    vel_ = velocity;
    struck_ = true;
    if (!fromSilence) return;
    clear_ = snap_ = true;
    dcX_ = dcY_ = 0.0f;
}

void MutantOsc::control(const Control& c) {
    switch (model_) {
    case MutantModel::Super: superControl(c); break;
    case MutantModel::Analog: analogControl(c); break;
    case MutantModel::Folder: folderControl(c); break;
    case MutantModel::Fm: fmControl(c); break;
    case MutantModel::Harmonic: harmonicControl(c); break;
    case MutantModel::Formant: formantControl(c); break;
    case MutantModel::Speech: speechControl(c); break;
    case MutantModel::Chord: chordControl(c); break;
    case MutantModel::String: stringControl(c); break;
    case MutantModel::Modal: modalControl(c); break;
    case MutantModel::LoFi: lofiControl(c); break;
    case MutantModel::Noise: noiseControl(c); break;
    case MutantModel::PhaseDist: phaseDistControl(c); break;
    case MutantModel::Bass: bassControl(c); break;
    case MutantModel::Swarm: swarmControl(c); break;
    case MutantModel::Glitch: glitchControl(c); break;
    case MutantModel::Pulsar: pulsarControl(c); break;
    case MutantModel::Growl: growlControl(c); break;
    case MutantModel::Metal: metalControl(c); break;
    case MutantModel::Drum: drumControl(c); break;
    }
    snap_ = struck_ = clear_ = false;
}

bool MutantOsc::render(float* l, float* r, unsigned n) {
    bool asymmetric = false;
    switch (model_) {
    case MutantModel::Super: superRender(l, r, n); break;
    case MutantModel::Analog: analogRender(l, n); break;
    case MutantModel::Folder: folderRender(l, n); asymmetric = true; break;
    case MutantModel::Fm: fmRender(l, n); break;
    case MutantModel::Harmonic: harmonicRender(l, n); break;
    case MutantModel::Formant: formantRender(l, n); break;
    case MutantModel::Speech: speechRender(l, n); break;
    case MutantModel::Chord: chordRender(l, r, n); break;
    case MutantModel::String: stringRender(l, n); asymmetric = true; break;
    case MutantModel::Modal: modalRender(l, n); break;
    case MutantModel::LoFi: lofiRender(l, n); break;
    case MutantModel::Noise: noiseRender(l, r, n); break;
    case MutantModel::PhaseDist: phaseDistRender(l, n); asymmetric = true; break;
    case MutantModel::Bass: bassRender(l, n); asymmetric = true; break;
    case MutantModel::Swarm: swarmRender(l, r, n); break;
    case MutantModel::Glitch: glitchRender(l, n); asymmetric = true; break;
    case MutantModel::Pulsar: pulsarRender(l, n); asymmetric = true; break;
    case MutantModel::Growl: growlRender(l, n); asymmetric = true; break;
    case MutantModel::Metal: metalRender(l, n); break;
    case MutantModel::Drum: drumRender(l, n); break;
    }
    if (asymmetric) { // an offset would thump through the envelope
        float x1 = dcX_, y1 = dcY_;
        for (unsigned i = 0; i < n; ++i) {
            y1 = l[i] - x1 + dcR_ * y1;
            x1 = l[i];
            l[i] = y1;
        }
        dcX_ = x1;
        dcY_ = y1;
    }
    return stereo();
}

// --- SUPERWAVE: seven detuned waves ------------------------------------------

void MutantOsc::superControl(const Control& c) {
    SuperState& s = super_;
    if (clear_) s.saws.randomize(rng_);
    s.saws.set(c.hz, c.timbre, c.shape, c.width, 7, invSr_);
    aim(s.second, secondSaw(c.wave));
    s.width = pulseFrom(c.wave);
}

void MutantOsc::superRender(float* l, float* r, unsigned n) {
    SuperState& s = super_;
    std::memset(l, 0, n * sizeof(float));
    std::memset(r, 0, n * sizeof(float));
    const float m0 = s.second.value, dm = s.second.inc;
    if (m0 < 1.0e-4f && absf(dm) < 1.0e-6f) { s.saws.addStereo(l, r, n, 1.0f); return; }
    for (unsigned o = 0; o < s.saws.count; ++o) {
        const PhaseInc f = s.saws.f[o];
        const float gl = s.saws.gL[o], gr = s.saws.gR[o];
        std::uint32_t p = s.saws.phase[o];
        float m = m0;
        for (unsigned i = 0; i < n; ++i, p += f.inc) {
            m += dm;
            const float v = blepSaw(p, f) - m * blepSaw(p - s.width, f);
            l[i] += v * gl;
            r[i] += v * gr;
        }
        s.saws.phase[o] = p;
        s.second.value = m; // summed step by step: the same however the tick is split
    }
}

// --- V-ANALOG: two oscillators, the first hard-synced to a hidden master -----

void MutantOsc::analogControl(const Control& c) {
    AnalogState& s = analog_;
    if (clear_) { s.master = s.slave = 0; s.other = rng_.nextU32(); s.held = 0.0f; }
    const float w = 3.0f * c.wave;
    const float square = unit(w - 1.0f);
    const float g = 1.0f - 0.35f * square; // a square is louder than a saw
    aim(s.tri, unit(1.0f - w) * 1.1f);
    aim(s.saw, unit(w) * g);
    aim(s.sq, square * g);
    s.width = pulseWidth(0.5f - 0.43f * unit(w - 2.0f));
    s.fm.setHz(c.hz, invSr_);
    const float ratio = exp2Fast(2.6f * maxf(0.0f, c.timbre - 0.02f));
    s.sync = ratio > 1.0005f;
    s.fs.setHz(c.hz * ratio, invSr_);
    // Osc 2: silent, beating up to 30 cents, then fifth, octave, twelfth, two octaves.
    static constexpr float kStops[] = {7.0f, 12.0f, 19.0f, 24.0f};
    const float x = c.shape;
    float semis = x < 0.4f ? 1.9f * x * x : stops((x - 0.4f) * (1.0f / 0.6f), kStops, 4) + 0.05f;
    if (x > 0.36f && x < 0.44f) semis = lerp(0.25f, 7.05f, smooth((x - 0.36f) * 12.5f));
    s.fo.setHz(c.hz * semisToRatio(semis), invSr_);
    aim(s.otherLevel, unit(x * 25.0f));
}

void MutantOsc::analogRender(float* out, unsigned n) {
    AnalogState& s = analog_;
    float held = s.held;
    for (unsigned i = 0; i < n; ++i) {
        const float tri = s.tri.next(), saw = s.saw.next(), sq = s.sq.next(), other = s.otherLevel.next();
        const auto wave = [&](std::uint32_t p) {
            const float v = rawSaw(p);
            return tri * (1.0f - 2.0f * absf(v)) + saw * v - sq * rawSaw(p - s.width);
        };
        // Every jump of the synced wave gets a two-sample polyBLEP: `h` high,
        // `t` samples ago. The first half goes to the sample still held back.
        float now = 0.0f;
        const auto step = [&](float h, float t) {
            held += 0.5f * h * t * t;
            now -= 0.5f * h * (1.0f - t) * (1.0f - t);
        };
        s.master += s.fm.inc;
        s.slave += s.fs.inc;
        if (s.sync && s.master < s.fm.inc) {
            const float t = static_cast<float>(s.master) * s.fm.rinc;
            const std::uint32_t after = static_cast<std::uint32_t>(static_cast<std::int32_t>(t * static_cast<float>(s.fs.inc)));
            const std::uint32_t end = s.slave - after, before = s.fs.inc - after;
            if (end < before) step(-2.0f * saw, minf(1.0f, t + static_cast<float>(end) * s.fs.rinc));
            const std::uint32_t end2 = end - s.width;
            if (end2 < before) step(2.0f * sq, minf(1.0f, t + static_cast<float>(end2) * s.fs.rinc));
            step(wave(0) - wave(end), t);
            s.slave = after;
        } else {
            if (s.slave < s.fs.inc) step(-2.0f * saw, static_cast<float>(s.slave) * s.fs.rinc);
            const std::uint32_t q = s.slave - s.width;
            if (q < s.fs.inc) step(2.0f * sq, static_cast<float>(q) * s.fs.rinc);
        }
        const float two = tri * triangle(s.other) + saw * blepSaw(s.other, s.fo) - sq * blepSaw(s.other - s.width, s.fo);
        s.other += s.fo.inc;
        out[i] = (held + other * two) * (1.0f - 0.3f * other);
        held = wave(s.slave) + now;
    }
    s.held = held;
}

// --- FOLDER: a sine or triangle folded by a sine, twice -----------------------

void MutantOsc::folderControl(const Control& c) {
    FolderState& s = folder_;
    if (clear_) s.phase = 0;
    s.inc = hzToInc(c.hz, invSr_);
    aim(s.tri, unit(2.0f * c.shape));
    aim(s.second, unit(2.0f * c.shape - 1.0f));
    aim(s.gain, minf(0.22f + 2.3f * c.wave * c.wave + 0.35f * c.wave, maxf(0.25f, 0.5f * indexLimit(c.hz))));
    aim(s.bias, 0.23f * c.timbre);
}

void MutantOsc::folderRender(float* out, unsigned n) {
    FolderState& s = folder_;
    std::uint32_t p = s.phase;
    for (unsigned i = 0; i < n; ++i) {
        const float sine = sinPhase(p);
        const float x = sine + (triangle(p + kQuarter) - sine) * s.tri.next();
        p += s.inc;
        const float y = sinPhase(turns(x * s.gain.next() + s.bias.next()));
        const float k = s.second.next();
        out[i] = k > 0.0f ? y + k * (sinPhase(turns(y * (0.25f + 0.45f * k))) - y) : y;
    }
    s.phase = p;
}

// --- 2-OP FM ------------------------------------------------------------------

void MutantOsc::fmControl(const Control& c) {
    FmState& s = fm_;
    if (clear_) { s.car = s.mod = 0; s.y1 = s.y2 = 0.0f; }
    static constexpr float kRatios[] = {0.5f, 1.0f, 1.414f, 1.5f, 2.0f, 2.756f, 3.0f, 3.5f, 4.0f, 5.0f, 7.0f, 11.0f};
    const float ratio = stops(c.wave, kRatios, 12);
    s.cInc = hzToInc(c.hz, invSr_);
    s.mInc = hzToInc(c.hz * ratio, invSr_);
    const float index = 1.9f * c.timbre * c.timbre + 0.12f * c.timbre;
    aim(s.index, minf(index, indexLimit(c.hz * ratio)));
    aim(s.feedback, minf(0.24f * c.shape, 0.5f * indexLimit(c.hz * ratio)));
}

void MutantOsc::fmRender(float* out, unsigned n) {
    FmState& s = fm_;
    for (unsigned i = 0; i < n; ++i) {
        const float m = sinPhase(s.mod + turns(s.feedback.next() * (s.y1 + s.y2)));
        s.y2 = s.y1;
        s.y1 = m;
        out[i] = sinPhase(s.car + turns(s.index.next() * m));
        s.car += s.cInc;
        s.mod += s.mInc;
    }
}

// --- HARMONIC: 24 partials summed with Clenshaw's recurrence ------------------

void MutantOsc::harmonicControl(const Control& c) {
    HarmonicState& s = harmonic_;
    if (clear_) s.phase = 0;
    s.inc = hzToInc(c.hz, invSr_);
    const float centre = 1.0f + 23.0f * c.wave * c.wave;
    const float width = 0.9f + 24.0f * c.timbre * c.timbre;
    const float invWidth = 1.0f / width;
    const float odd = 1.0f - unit(2.0f * c.shape), octaves = unit(2.0f * c.shape - 1.0f);
    // Partials 1, 2, 3, 4, 6, 8, 12, 16, 24: the drawbar set.
    static constexpr std::uint32_t kDrawbars = (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 6) | (1u << 8) |
                                               (1u << 12) | (1u << 16) | (1u << 24);
    const float room = 0.46f * sr_ / maxf(c.hz, 10.0f);
    float a[kPartials];
    float energy = 0.05f;
    for (unsigned k = 1; k <= kPartials; ++k) {
        const float x = (static_cast<float>(k) - centre) * invWidth;
        float w = maxf(0.0f, 1.0f - x * x);
        w *= w;
        const bool even = (k & 1u) == 0;
        const float plain = even ? odd : 1.0f;
        const float bars = (kDrawbars >> k) & 1u ? 1.0f : 0.0f;
        w *= plain + (bars - plain) * octaves;
        w *= unit(room - static_cast<float>(k)); // fades out below Nyquist
        if (k == 1) w = maxf(w, 0.22f);           // the note never disappears
        a[k - 1] = w;
        energy += w * w;
    }
    const float g = 1.0f / std::sqrt(energy);
    s.top = 0;
    for (unsigned k = 0; k < kPartials; ++k) {
        aim(s.amp[k], a[k] * g);
        if (a[k] > 0.0f || absf(s.amp[k].value) > 1.0e-5f) s.top = k + 1;
    }
}

void MutantOsc::harmonicRender(float* out, unsigned n) {
    HarmonicState& s = harmonic_;
    // sum a[k] sin(k t) = b1 sin t with b[k] = a[k] + 2 cos t b[k+1] - b[k+2]:
    // two additions and one product per partial, samples in the inner loop.
    float c2[kBlock], sn[kBlock], b1[kBlock], b2[kBlock];
    for (unsigned i = 0; i < n; ++i) {
        sn[i] = sinPhase(s.phase);
        c2[i] = 2.0f * sinPhase(s.phase + kQuarter);
        b1[i] = b2[i] = 0.0f;
        s.phase += s.inc;
    }
    for (unsigned k = s.top; k-- > 0;) {
        float a = s.amp[k].value;
        const float da = s.amp[k].inc;
        for (unsigned i = 0; i < n; ++i) {
            a += da;
            const float b = a + c2[i] * b1[i] - b2[i];
            b2[i] = b1[i];
            b1[i] = b;
        }
        s.amp[k].value = a;
    }
    for (unsigned i = 0; i < n; ++i) out[i] = b1[i] * sn[i];
}

// --- FORMANT: phase-aligned formants on a sung vowel ---------------------------
// Each formant is a pair of neighbouring harmonics under a periodic window
// cos^2n(t/2): always in tune, no filters, and no aliasing worth the name.

void MutantOsc::formantControl(const Control& c) {
    FormantState& s = formant_;
    if (clear_) s.phase = 0;
    s.inc = hzToInc(c.hz, invSr_);
    const float pos = c.wave * 4.0f;
    const unsigned v = std::min(3u, static_cast<unsigned>(pos));
    const float t = smooth(pos - static_cast<float>(v));
    const float size = exp2Fast(2.2f * c.timbre - 1.0f);
    const float invHz = 1.0f / maxf(c.hz, 10.0f);
    for (unsigned f = 0; f < kFormants; ++f) {
        const float hz = minf(lerp(kVowelHz[v][f], kVowelHz[v + 1][f], t) * size, 0.4f * sr_);
        const float gain = lerp(kVowelGain[v][f], kVowelGain[v + 1][f], t) * minf(1.0f, 1.5f * hz * invHz);
        const float centre = maxf(1.0f, hz * invHz);
        const std::uint32_t low = static_cast<std::uint32_t>(centre);
        const float frac = centre - static_cast<float>(low);
        const unsigned lowSlot = low & 1u;
        const std::uint32_t h[2] = {lowSlot ? low + 1u : low, lowSlot ? low : low + 1u};
        const float a[2] = {lowSlot ? frac : 1.0f - frac, lowSlot ? 1.0f - frac : frac};
        for (unsigned j = 0; j < 2; ++j) {
            if (h[j] != s.harm[f][j]) { s.harm[f][j] = h[j]; s.amp[f][j].snap(0.0f); } // silent when it moves
            const bool fits = static_cast<float>(h[j]) * c.hz < 0.47f * sr_;
            aim(s.amp[f][j], fits ? a[j] * gain : 0.0f);
        }
    }
    // Bandwidth 60 Hz .. 1.4 kHz: window power n = 2 (bw / f0)^2, stored as log2 + 1.
    aim(s.window, clampf(2.0f + 2.0f * (5.9f + 4.5f * c.shape - log2Fast(maxf(c.hz, 10.0f))), 0.0f, 6.999f));
}

void MutantOsc::formantRender(float* out, unsigned n) {
    FormantState& s = formant_;
    std::uint32_t p = s.phase;
    for (unsigned i = 0; i < n; ++i) {
        const float power = s.window.next();
        const unsigned lv = static_cast<unsigned>(power);
        const float c1 = 0.5f + 0.5f * sinPhase(p + kQuarter);
        float a = 1.0f, b = c1; // neighbouring window powers 0, 1, 2, 4, 8 ...
        for (unsigned k = 0; k < lv; ++k) { a = b; b *= b; }
        // Narrow windows carry less energy: +1.5 dB per halving.
        const float w = (a + (b - a) * (power - static_cast<float>(lv))) * (0.85f + 0.17f * power);
        float y = 0.0f;
        for (unsigned f = 0; f < kFormants; ++f)
            y += s.amp[f][0].next() * sinPhase(p * s.harm[f][0] + kQuarter)
               + s.amp[f][1].next() * sinPhase(p * s.harm[f][1] + kQuarter);
        out[i] = y * w;
        p += s.inc;
    }
    s.phase = p;
}

// --- SPEECH: glottal pulse and breath through a moving three-formant tract ----

void MutantOsc::speechControl(const Control& c) {
    SpeechState& s = speech_;
    if (clear_) { s.phase = 0; for (auto& f : s.tract) f.reset(); }
    if (struck_) {
        s.time = 0.0f;
        s.word = std::min(kWords - 1, static_cast<unsigned>(maxf(0.0f, c.aim) * static_cast<float>(kWords)));
    }
    // 1.5 .. 24 phonemes per second; the last one holds while the key is down.
    s.time = minf(s.time + 1.5f * exp2Fast(4.0f * c.timbre) * static_cast<float>(kBlock) * invSr_,
                  static_cast<float>(kWordLen - 1));
    const unsigned i = std::min(kWordLen - 2, static_cast<unsigned>(s.time));
    const float t = smooth((s.time - static_cast<float>(i) - 0.25f) * 1.6f);
    const Phoneme& a = kPhonemes[kWordTable[s.word][i]];
    const Phoneme& b = kPhonemes[kWordTable[s.word][i + 1]];
    const float size = exp2Fast(1.3f * c.shape - 0.45f);
    const float whisper = smooth(3.0f * c.shape - 2.0f);
    s.f.setHz(c.hz, invSr_);
    s.width = 0x38000000u;
    const float voiced = lerp(a.voiced, b.voiced, t);
    aim(s.voiced, voiced * (1.0f - 0.9f * whisper));
    aim(s.noise, 0.8f * lerp(a.noise, b.noise, t) + 0.5f * whisper * voiced + 0.02f * voiced);
    for (unsigned f = 0; f < 3; ++f) {
        const float hz = minf(lerp(a.hz[f], b.hz[f], t) * size, 0.42f * sr_);
        s.tract[f].set(hz, 0.93f, invSr_, 1.0f / static_cast<float>(kBlock));
        aim(s.gain[f], lerp(a.gain[f], b.gain[f], t));
    }
}

void MutantOsc::speechRender(float* out, unsigned n) {
    SpeechState& s = speech_;
    for (unsigned i = 0; i < n; ++i) {
        const float x = blepPulse(s.phase, s.width, s.f) * s.voiced.next() + rng_.next() * s.noise.next();
        s.phase += s.f.inc;
        float y = 0.0f;
        for (unsigned f = 0; f < 3; ++f) {
            s.tract[f].tick(0.25f * x);
            y += s.tract[f].bp * s.gain[f].next();
        }
        out[i] = y + 0.05f * x; // keeps notes above the first formant alive
    }
}

// --- CHORD: four voices of one key ----------------------------------------------

void MutantOsc::chordControl(const Control& c) {
    ChordState& s = chord_;
    if (clear_) for (auto& p : s.phase) p = rng_.nextU32();
    const float* chord = kChordTable[std::min(kChords - 1, static_cast<unsigned>(c.wave * (kChords - 1) + 0.5f))];
    // Voicings: close, 1st and 2nd inversion, open, wide with a low root.
    static constexpr float kVoicing[5][4] = {{0, 0, 0, 0}, {12, 0, 0, 0}, {12, 12, 0, 0}, {0, 12, 0, 0}, {-12, 12, 0, 0}};
    const float* voicing = kVoicing[std::min(4u, static_cast<unsigned>(c.shape * 4.99f))];
    for (unsigned k = 0; k < 4; ++k) {
        const float want = chord[k] + voicing[k];
        s.semis[k] = snap_ ? want : s.semis[k] + (want - s.semis[k]) * 0.12f; // a fast slide, not a click
        s.f[k].setHz(c.hz * semisToRatio(s.semis[k]), invSr_);
        static constexpr float kPan[4] = {-0.25f, 0.7f, -0.7f, 0.35f};
        s.gl[k] = 0.40f * (1.0f - kPan[k] * c.width);
        s.gr[k] = 0.40f * (1.0f + kPan[k] * c.width);
    }
    aim(s.second, secondSaw(c.timbre));
    s.width = pulseFrom(c.timbre);
}

void MutantOsc::chordRender(float* l, float* r, unsigned n) {
    ChordState& s = chord_;
    std::memset(l, 0, n * sizeof(float));
    std::memset(r, 0, n * sizeof(float));
    const float m0 = s.second.value, dm = s.second.inc;
    for (unsigned k = 0; k < 4; ++k) {
        const PhaseInc f = s.f[k];
        std::uint32_t p = s.phase[k];
        float m = m0;
        for (unsigned i = 0; i < n; ++i, p += f.inc) {
            m += dm;
            const float v = blepSaw(p, f) - m * blepSaw(p - s.width, f);
            l[i] += v * s.gl[k];
            r[i] += v * s.gr[k];
        }
        s.phase[k] = p;
        s.second.value = m;
    }
}

// --- STRING: a plucked or bowed delay-line string --------------------------------

void MutantOsc::stringControl(const Control& c) {
    StringState& s = string_;
    if (clear_) {
        std::fill(line_.begin(), line_.end(), 0.0f);
        s.lp = s.x1 = s.y1 = s.x2 = s.y2 = s.pickLp = 0.0f;
        s.pickLeft = s.backLeft = 0;
    }
    const float hz = clampf(c.hz, sr_ / static_cast<float>(s.mask - 16u), 0.2f * sr_);
    const float period = sr_ / hz;
    const std::uint32_t w = hzToInc(hz, invSr_);
    const float omega = kTwoPi * hz * invSr_, sn = sinPhase(w), cs = sinPhase(w + kQuarter);
    // Loop filter: from a muted thud to steel. Its delay, and the one of the two
    // dispersion all-passes, is taken out of the line so the string is in tune.
    const float b = 1.0f - exp2Fast(-9.0647f * minf(0.45f, hz * invSr_ * 2.5f * exp2Fast(6.5f * c.timbre)));
    const float q = 1.0f - b;
    float delay = period - atanFast(q * sn / (1.0f - q * cs)) / omega;
    const float stiff = -minf(0.82f * c.shape * (2.0f - c.shape), maxf(0.0f, 1.0f - 9.0f / period));
    delay -= 2.0f * (1.0f - 2.0f * atanFast(stiff * sn / (1.0f + stiff * cs)) / omega);
    aim(s.delay, clampf(delay, 2.0f, static_cast<float>(s.mask - 4u)));
    aim(s.damp, b);
    aim(s.stiff, stiff);
    const float t60 = 0.30f * exp2Fast(6.0f * c.timbre);
    const float loop = exp2Fast(-9.966f * period * invSr_ / t60);
    aim(s.loop, loop);
    const float bow = smooth(4.0f * c.wave - 3.0f);
    aim(s.bow, bow * 1.1f * std::sqrt(1.0f - loop * loop + 0.0004f));
    if (struck_) {
        // One period of noise, minus its own echo from the bridge: the comb
        // that tells a finger near the middle from a pick at the end.
        const std::uint32_t seed = rng_.nextU32();
        s.pick.seed(seed);
        s.pickBack.seed(seed);
        s.pickLeft = s.backLeft = static_cast<unsigned>(period);
        s.backWait = 1u + static_cast<unsigned>(period * (0.42f - 0.36f * minf(1.0f, 1.3f * c.wave)));
        const float bright = minf(1.0f, 1.3f * c.wave) * (0.6f + 0.4f * vel_);
        s.pickCoef = 0.04f + 0.96f * bright * bright;
        s.pickGain = 1.5f * minf(3.2f, std::sqrt((2.0f - s.pickCoef) / s.pickCoef)) * (1.0f - 0.7f * bow);
    }
}

void MutantOsc::stringRender(float* out, unsigned n) {
    StringState& s = string_;
    float* line = line_.data();
    for (unsigned i = 0; i < n; ++i) {
        const float d = s.delay.next();
        const std::uint32_t whole = static_cast<std::uint32_t>(d);
        const float f = d - static_cast<float>(whole);
        // Third-order Lagrange read: a plain linear one would eat the treble of
        // every note whose period is not a whole number of samples.
        const std::uint32_t at = s.pos - whole;
        const float xm = line[(at + 1u) & s.mask], x0 = line[at & s.mask];
        const float x1 = line[(at - 1u) & s.mask], x2 = line[(at - 2u) & s.mask];
        const float c1 = x1 - x0 * 0.5f - xm * (1.0f / 3.0f) - x2 * (1.0f / 6.0f);
        const float c2 = 0.5f * (xm + x1) - x0;
        const float c3 = (x2 - xm) * (1.0f / 6.0f) + (x0 - x1) * 0.5f;
        const float x = x0 + f * (c1 + f * (c2 + f * c3));
        s.lp += (x - s.lp) * s.damp.next();
        float y = s.lp * s.loop.next();
        const float g = s.stiff.next();
        const float a1 = g * (y - s.y1) + s.x1;
        s.x1 = y; s.y1 = a1;
        const float a2 = g * (a1 - s.y2) + s.x2;
        s.x2 = a1; s.y2 = a2;
        y = a2;
        float e = 0.0f;
        if (s.pickLeft > 0) { --s.pickLeft; e = s.pick.next(); }
        if (s.backWait > 0) --s.backWait;
        else if (s.backLeft > 0) { --s.backLeft; e -= s.pickBack.next(); }
        s.pickLp += (e * s.pickGain - s.pickLp) * s.pickCoef;
        y += s.pickLp + s.bow.next() * rng_.next();
        line[s.pos & s.mask] = y;
        ++s.pos;
        out[i] = y;
    }
}

// --- MODAL: ten struck modes ------------------------------------------------------

void MutantOsc::modalControl(const Control& c) {
    ModalState& s = modal_;
    if (clear_) for (unsigned k = 0; k < kModes; ++k) s.s[k] = s.q[k] = 0.0f;
    const float pos = c.wave * static_cast<float>(kBodies - 1);
    const unsigned b = std::min(kBodies - 2, static_cast<unsigned>(pos));
    const float t = pos - static_cast<float>(b);
    const float t60 = 0.20f * exp2Fast(6.2f * c.shape);
    const float tilt = 0.42f + 0.60f * c.timbre; // level of each mode against the one below
    const float decay = -9.966f * invSr_ / t60;
    float w = 1.0f, energy = 0.0f, weight[kModes];
    for (unsigned k = 0; k < kModes; ++k) {
        const float ratio = lerp(kBody[b][k], kBody[b + 1][k], t);
        const float turnsPerSample = c.hz * ratio * invSr_;
        if (turnsPerSample > 0.45f) { s.c[k] = s.d[k] = 0.0f; weight[k] = 0.0f; continue; }
        const std::uint32_t w32 = phaseOf(turnsPerSample);
        // A rotation that shrinks: exact pitch, and moving the pitch keeps the energy.
        const float loss = exp2Fast(decay * (1.0f + 0.30f * static_cast<float>(k)));
        s.c[k] = loss * sinPhase(w32 + kQuarter);
        s.d[k] = loss * sinPhase(w32);
        weight[k] = w;
        energy += w * w;
        w *= tilt;
    }
    const float g = 1.0f / std::sqrt(energy + 0.02f);
    for (unsigned k = 0; k < kModes; ++k) {
        aim(s.weight[k], weight[k] * g);
        if (struck_) s.q[k] = clampf(s.q[k] + 1.5f, -2.2f, 2.2f); // starts at a zero crossing: no click
    }
}

void MutantOsc::modalRender(float* out, unsigned n) {
    ModalState& s = modal_;
    std::memset(out, 0, n * sizeof(float));
    for (unsigned k = 0; k < kModes; ++k) {
        const float c = s.c[k], d = s.d[k], dw = s.weight[k].inc;
        float x = s.s[k], q = s.q[k], w = s.weight[k].value;
        for (unsigned i = 0; i < n; ++i) {
            const float nx = c * x + d * q;
            q = c * q - d * x;
            x = nx;
            w += dw;
            out[i] += w * x;
        }
        s.s[k] = x; s.q[k] = q; s.weight[k].value = w;
    }
}

// --- LO-FI: a cheap sampler playing chip waves --------------------------------------
// The aliasing is the sound: the wave is read at a low clock and held.

void MutantOsc::lofiControl(const Control& c) {
    LofiState& s = lofi_;
    if (clear_) { s.phase = s.clock = 0; s.clockInc = 0xFFFFFFFFu; s.y = 0.0f; }
    s.inc = hzToInc(c.hz, invSr_);
    aim(s.wave, c.wave * 3.999f);
    const float rate = 26000.0f * exp2Fast(-4.6f * c.timbre) * invSr_;
    s.clockInc = rate >= 1.0f ? 0xFFFFFFFFu : phaseOf(rate);
    s.steps = exp2Fast(7.0f - 6.4f * c.shape);
    s.invSteps = 1.0f / s.steps;
}

void MutantOsc::lofiRender(float* out, unsigned n) {
    LofiState& s = lofi_;
    const auto wave = [](unsigned k, std::uint32_t p) {
        switch (k) {
        case 0: return sinPhase(p);
        case 1: return triangle(p + kQuarter);
        case 2: return rawSaw(p);
        case 3: return p < 0x80000000u ? 0.8f : -0.8f;
        default: // saw bits crossed with the octave above
            return static_cast<float>(static_cast<int>((p >> 24) ^ ((p >> 22) & 0x7Fu)) - 128) * (1.0f / 128.0f);
        }
    };
    for (unsigned i = 0; i < n; ++i) {
        const float w = s.wave.next();
        s.phase += s.inc;
        const std::uint32_t before = s.clock;
        s.clock += s.clockInc;
        if (s.clock < before || s.clockInc == 0xFFFFFFFFu) {
            const unsigned k = static_cast<unsigned>(w);
            const float x = lerp(wave(k, s.phase), wave(k + 1, s.phase), smooth(4.0f * (w - static_cast<float>(k)) - 1.5f));
            const float q = x * s.steps;
            const int step = static_cast<int>(q + 1024.0f) - 1024; // floor
            s.y = (static_cast<float>(step) + 0.5f) * s.invSteps;
        }
        out[i] = s.y;
    }
}

// --- PARTICLE: dust and noise through two tuned resonators ----------------------------

void MutantOsc::noiseControl(const Control& c) {
    NoiseState& s = noise_;
    if (clear_) { s.a.reset(); s.b.reset(); s.ratio = 1.0f; }
    const float inv = 1.0f / static_cast<float>(kBlock);
    // 4 .. 4000 grains per second, then a crossfade to a continuous stream.
    const float log2Rate = 2.0f + 10.0f * minf(1.0f, 1.5f * c.wave);
    const float perSample = exp2Fast(log2Rate) * invSr_;
    s.density = phaseOf(minf(perSample, 0.5f));
    aim(s.white, smooth(3.0f * c.wave - 2.0f));
    aim(s.dust, exp2Fast(0.47f * (13.5f - log2Rate)) * (1.0f - smooth(3.0f * c.wave - 2.0f)));
    // SHAPE moves the second resonator away from the note, and lets it wander.
    if (struck_ || rng_.next() > 0.995f) s.target = 1.0f + rng_.next() * 0.5f * c.shape;
    s.ratio += (s.target - s.ratio) * 0.05f;
    const float res = 0.30f + 0.695f * c.timbre * (2.0f - c.timbre);
    s.a.set(minf(c.hz, 0.4f * sr_), res, invSr_, inv);
    s.b.set(minf(c.hz * (1.0f + 1.76f * c.shape) * s.ratio, 0.4f * sr_), res, invSr_, inv);
    const float k = 2.0f - 1.96f * res;
    // Makes up for the little noise power that fits through a band this narrow.
    aim(s.gain, minf(60.0f, 2.1f / std::sqrt(3.14f * maxf(c.hz, 20.0f) * invSr_ / k)));
    aim(s.direct, 0.35f * (1.0f - c.timbre) * (1.0f - c.timbre));
}

void MutantOsc::noiseRender(float* l, float* r, unsigned n) {
    NoiseState& s = noise_;
    for (unsigned i = 0; i < n; ++i) {
        const float white = rng_.next();
        float x = white * s.white.next();
        const float dust = s.dust.next();
        if (rng_.nextU32() < s.density) x += dust * white;
        s.a.tick(0.3f * x);
        s.b.tick(0.3f * x);
        const float g = s.gain.next(), d = s.direct.next() * x;
        const float a = satCubic(g * s.a.bp), b = satCubic(g * s.b.bp);
        l[i] = 0.75f * a + 0.35f * b + d;
        r[i] = 0.35f * a + 0.75f * b + d;
    }
}

// --- PHASE: phase distortion with a resonant wave ---------------------------------------

void MutantOsc::phaseDistControl(const Control& c) {
    PdState& s = pd_;
    if (clear_) s.phase = 0;
    s.inc = hzToInc(c.hz, invSr_);
    // Knees sharpen with TIMBRE, less so up the keyboard where they would alias.
    const float slew = minf(0.4f, 3.0f * c.hz * invSr_);
    const float a = c.timbre * (1.5f - 0.5f * c.timbre);
    aim(s.morph, 2.0f * c.wave);
    s.knee = maxf(slew, 0.5f - 0.48f * a);
    s.up = 0.5f / s.knee;
    s.down = 0.5f / (1.0f - s.knee);
    s.fast = 1.0f / maxf(2.0f * slew, 1.0f - 0.94f * a);
    s.burst = 1.0f / maxf(slew, 1.0f - 0.93f * a);
    aim(s.reso, c.shape);
    aim(s.ratio, minf(1.0f + 15.0f * a * a, maxf(1.0f, 0.4f * sr_ / maxf(c.hz, 10.0f))));
}

void MutantOsc::phaseDistRender(float* out, unsigned n) {
    PdState& s = pd_;
    for (unsigned i = 0; i < n; ++i) {
        const float p = static_cast<float>(s.phase >> 8) * (1.0f / 16777216.0f);
        s.phase += s.inc;
        const float half = p < 0.5f ? 0.0f : 0.5f;
        const float square = bump(half + 0.5f * minf(1.0f, 2.0f * (p - half) * s.fast));
        const float m = s.morph.next();
        float y;
        if (m < 1.0f) {
            const float saw = bump(p < s.knee ? p * s.up : 0.5f + (p - s.knee) * s.down);
            y = saw + (square - saw) * m;
        } else {
            y = square + (bump(minf(1.0f, p * s.burst)) - square) * (m - 1.0f);
        }
        const float reso = (1.0f - p) * 1.5f * sinPhase(turns(p * s.ratio.next()));
        out[i] = y + (reso - y) * s.reso.next();
    }
}

// --- BASS: self-modulated, folded and overdriven sine with a sub ---------------------------

void MutantOsc::bassControl(const Control& c) {
    BassState& s = bass_;
    if (clear_) { s.phase = s.sub = 0; s.y1 = s.y2 = 0.0f; }
    s.inc = hzToInc(c.hz, invSr_);
    aim(s.feedback, minf(0.135f * minf(1.0f, 1.6f * c.wave), 0.5f * indexLimit(c.hz)));
    aim(s.fold, minf(0.17f + 0.75f * maxf(0.0f, c.wave - 0.35f), maxf(0.2f, 0.5f * indexLimit(c.hz))));
    aim(s.drive, 1.0f + 11.0f * c.timbre * c.timbre);
    aim(s.bias, 0.28f * c.timbre);
    aim(s.comp, 1.0f - 0.32f * c.timbre);
    aim(s.subLevel, c.shape);
}

void MutantOsc::bassRender(float* out, unsigned n) {
    BassState& s = bass_;
    for (unsigned i = 0; i < n; ++i) {
        const float a = sinPhase(s.phase + turns(s.feedback.next() * (s.y1 + s.y2)));
        s.y2 = s.y1;
        s.y1 = a;
        s.phase += s.inc;
        const float body = satCubic((sinPhase(turns(a * s.fold.next())) + s.bias.next()) * s.drive.next()) * s.comp.next();
        const float level = s.subLevel.next();
        const float sub = satCubic(1.7f * sinPhase(s.sub));
        s.sub += s.inc >> 1;
        out[i] = body * (1.0f - 0.35f * level) + 0.9f * level * sub;
    }
}

// --- SWARM: six saw grains, each reborn at a new pitch and place ------------------------------

void MutantOsc::swarmControl(const Control& c) {
    SwarmState& s = swarm_;
    const float perTick = 0.35f * exp2Fast(7.5f * c.timbre) * static_cast<float>(kBlock) * invSr_;
    const float scatter = 0.12f + 11.9f * c.wave * c.wave;
    for (unsigned g = 0; g < kGrains; ++g) {
        const std::uint32_t before = s.env[g];
        bool born = false;
        if (clear_) {
            s.phase[g] = rng_.nextU32();
            s.env[g] = static_cast<std::uint32_t>(g) * 0x2AAAAAAAu + 0x18000000u;
            born = true;
        } else {
            s.env[g] += s.envInc[g];
            born = s.env[g] < before;
        }
        if (born) {
            const float jump = rng_.next();
            float octave = 0.0f;
            if (absf(jump) < c.shape) octave = jump > -0.35f * c.shape ? 12.0f : -12.0f;
            s.offset[g] = rng_.next() * scatter + octave;
            s.pan[g] = rng_.next();
            s.envInc[g] = phaseOf(minf(0.25f, perTick * (1.0f + 0.5f * rng_.next())));
        }
        s.f[g].setHz(c.hz * semisToRatio(s.offset[g]), invSr_);
        const float x = static_cast<float>(s.env[g]) * kInv32;
        aim(s.amp[g], 2.2f * x * (1.0f - x) * (1.0f + x * (1.0f - x)));
    }
    s.width = c.width;
}

void MutantOsc::swarmRender(float* l, float* r, unsigned n) {
    SwarmState& s = swarm_;
    std::memset(l, 0, n * sizeof(float));
    std::memset(r, 0, n * sizeof(float));
    for (unsigned g = 0; g < kGrains; ++g) {
        const PhaseInc f = s.f[g];
        const float gl = 1.0f - s.pan[g] * s.width, gr = 1.0f + s.pan[g] * s.width;
        std::uint32_t p = s.phase[g];
        float a = s.amp[g].value;
        const float da = s.amp[g].inc;
        for (unsigned i = 0; i < n; ++i, p += f.inc) {
            a += da;
            const float v = blepSaw(p, f) * a;
            l[i] += v * gl;
            r[i] += v * gr;
        }
        s.phase[g] = p;
        s.amp[g].value = a;
    }
}

// --- GLITCH: two counters and a logic unit ------------------------------------------------------

void MutantOsc::glitchControl(const Control& c) {
    GlitchState& s = glitch_;
    if (clear_) { s.a = s.b = s.slow = 0; s.lp = 0.0f; }
    static constexpr float kRatios[] = {1.0f, 1.007f, 1.5f, 2.0f, 2.52f, 3.0f, 4.0f, 5.33f, 8.0f};
    s.aInc = hzToInc(c.hz, invSr_);
    s.bInc = hzToInc(c.hz * stops(c.timbre, kRatios, 9), invSr_);
    s.slowInc = s.aInc >> 5;
    aim(s.morph, c.wave * 3.999f);
    s.mask = 0xFFFu & ~((1u << static_cast<unsigned>(c.shape * 11.0f)) - 1u); // fewer bits, coarser steps
}

void MutantOsc::glitchRender(float* out, unsigned n) {
    GlitchState& s = glitch_;
    const auto op = [](unsigned k, std::uint32_t a, std::uint32_t b, std::uint32_t t) -> std::uint32_t {
        switch (k) {
        case 0: return a ^ b;
        case 1: return (a * (b | 1u)) >> 12;
        case 2: return (a & b) + ((a | b) >> 1);
        case 3: return (a ^ (b & t)) + (t >> 2);
        default: return (a * ((t >> 7) | 1u)) ^ b;
        }
    };
    for (unsigned i = 0; i < n; ++i) {
        const float m = s.morph.next();
        s.a += s.aInc;
        s.b += s.bInc;
        s.slow += s.slowInc;
        const std::uint32_t a = s.a >> 20, b = (s.b >> 20) & s.mask, t = s.slow >> 20;
        const unsigned k = std::min(3u, static_cast<unsigned>(m));
        const float x = static_cast<float>(op(k, a, b, t) & 0xFFFu), y = static_cast<float>(op(k + 1, a, b, t) & 0xFFFu);
        const float v = (x + (y - x) * smooth(3.0f * (m - static_cast<float>(k)) - 1.0f)) * (1.0f / 2048.0f) - 1.0f;
        s.lp += (v - s.lp) * 0.72f; // takes the edge off the naive steps
        out[i] = s.lp;
    }
}

// --- PULSAR: a packet of waves in every period ---------------------------------------------------

void MutantOsc::pulsarControl(const Control& c) {
    PulsarState& s = pulsar_;
    if (clear_) { s.phase = 0; s.count = 0; }
    s.inc = hzToInc(c.hz, invSr_);
    const float ratio = minf(exp2Fast(5.2f * c.timbre), maxf(1.0f, 0.36f * sr_ / maxf(c.hz, 10.0f)));
    const float cycles = minf(ratio, 1.0f + 10.0f * minf(0.5f, c.wave)); // the packet always fits the period
    aim(s.ratio, ratio);
    aim(s.invCycles, 1.0f / cycles);
    aim(s.window, c.shape);
    const float skip = unit(4.0f * c.wave - 2.0f), rest = unit(4.0f * c.wave - 3.0f);
    aim(s.mask[0], 1.0f);
    aim(s.mask[1], 1.0f - skip);
    aim(s.mask[2], 1.0f - rest);
    aim(s.mask[3], 1.0f - skip);
    aim(s.gain, 1.25f * minf(2.6f, std::sqrt(ratio / cycles)) * (1.0f + 0.25f * skip + 0.3f * rest));
}

void MutantOsc::pulsarRender(float* out, unsigned n) {
    PulsarState& s = pulsar_;
    for (unsigned i = 0; i < n; ++i) {
        const float x = static_cast<float>(s.phase >> 8) * (1.0f / 16777216.0f) * s.ratio.next();
        float mask = 1.0f;
        for (unsigned k = 0; k < 4; ++k) {
            const float v = s.mask[k].next();
            if (k == s.count) mask = v;
        }
        const float u = x * s.invCycles.next(), w = s.window.next(), g = s.gain.next();
        float y = 0.0f;
        if (u < 1.0f) {
            const float bell = 4.0f * u * (1.0f - u), ring = (1.0f - u) * (1.0f - u);
            y = lerp(bell * bell, 1.35f * ring, w) * sinPhase(turns(x)) * mask * g;
        }
        out[i] = y;
        const std::uint32_t before = s.phase;
        s.phase += s.inc;
        if (s.phase < before) s.count = (s.count + 1u) & 3u;
    }
}

// --- GROWL: FM saw shouting through a two-formant mouth -------------------------------------------

void MutantOsc::growlControl(const Control& c) {
    GrowlState& s = growl_;
    if (clear_) { s.phase = s.half = 0; s.a.reset(); s.b.reset(); s.y1 = 0.0f; }
    s.inc = hzToInc(c.hz, invSr_);
    static constexpr float kPath[6][2] = {{190, 620}, {330, 900}, {620, 1150}, {780, 1650}, {480, 2100}, {300, 2900}};
    const float pos = c.wave * 5.0f;
    const unsigned v = std::min(4u, static_cast<unsigned>(pos));
    const float t = pos - static_cast<float>(v), inv = 1.0f / static_cast<float>(kBlock);
    const float res = 0.88f + 0.06f * c.shape;
    s.a.set(lerp(kPath[v][0], kPath[v + 1][0], t), res, invSr_, inv);
    s.b.set(lerp(kPath[v][1], kPath[v + 1][1], t), res, invSr_, inv);
    const float limit = indexLimit(c.hz);
    aim(s.depth, minf(1.1f * c.timbre, limit));
    aim(s.drive, 1.3f + 2.5f * c.shape);
    aim(s.bite, 1.0f + 5.0f * c.shape * c.shape);
    aim(s.low, 0.55f - 0.2f * c.shape);
}

void MutantOsc::growlRender(float* out, unsigned n) {
    GrowlState& s = growl_;
    for (unsigned i = 0; i < n; ++i) {
        // Modulator an octave down plus feedback: the spectrum fills in between the harmonics.
        const float m = sinPhase(s.half);
        const float y = sinPhase(s.phase + turns(s.depth.next() * m + 0.17f * s.y1));
        const float low = sinPhase(s.phase);
        s.y1 = y;
        s.phase += s.inc;
        s.half += s.inc >> 1;
        const float x = satCubic(y * s.drive.next());
        s.a.tick(0.5f * x);
        s.b.tick(0.5f * x);
        out[i] = satCubic((s.a.bp + 0.85f * s.b.bp) * s.bite.next()) + low * s.low.next();
    }
}

// --- METAL: six squares, summed or multiplied ------------------------------------------------------

void MutantOsc::metalControl(const Control& c) {
    MetalState& s = metal_;
    static constexpr float kTuned[6] = {1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
    static constexpr float kClang[6] = {1.0f, 1.483f, 1.932f, 2.546f, 2.63f, 3.897f};
    static constexpr float kWild[6] = {1.0f, 2.143f, 3.871f, 5.617f, 7.093f, 9.431f};
    if (clear_) for (auto& p : s.phase) p = rng_.nextU32();
    const bool upper = c.wave >= 0.5f;
    const float t = 2.0f * c.wave - (upper ? 1.0f : 0.0f);
    const float *a = upper ? kClang : kTuned, *b = upper ? kWild : kClang;
    for (unsigned k = 0; k < 6; ++k) s.inc[k] = hzToInc(c.hz * lerp(a[k], b[k], t), invSr_);
    aim(s.ring, c.timbre);
    aim(s.noise, c.shape);
}

void MutantOsc::metalRender(float* out, unsigned n) {
    MetalState& s = metal_;
    for (unsigned i = 0; i < n; ++i) {
        for (unsigned k = 0; k < 6; ++k) s.phase[k] += s.inc[k];
        const std::uint32_t* p = s.phase;
        const int sum = static_cast<int>((p[0] >> 31) + (p[1] >> 31) + (p[2] >> 31) + (p[3] >> 31) + (p[4] >> 31) + (p[5] >> 31));
        const int ring = static_cast<int>(((p[0] ^ p[1]) >> 31) + ((p[2] ^ p[3]) >> 31) + ((p[4] ^ p[5]) >> 31) +
                                          ((p[0] ^ p[3]) >> 31) + ((p[1] ^ p[4]) >> 31) + ((p[2] ^ p[5]) >> 31));
        const float tone = (static_cast<float>(sum) + (static_cast<float>(ring - sum)) * s.ring.next() - 3.0f) * (1.0f / 3.0f);
        const float mix = s.noise.next();
        out[i] = tone * (1.0f - 0.8f * mix) + 0.9f * mix * rng_.next();
    }
}

// --- DRUM: a swept body with drive or noise ----------------------------------------------------------

void MutantOsc::drumControl(const Control& c) {
    DrumState& s = drum_;
    if (clear_) { s.phase = 0; s.hp = 0.0f; }
    if (struck_) s.sweep = s.burst = 1.0f;
    const float tau = 0.004f * exp2Fast(6.5f * c.timbre); // 4 ms click .. 360 ms zap
    const float tick = static_cast<float>(kBlock) * invSr_;
    const float depth = 40.0f * c.wave * c.wave * c.wave + 2.0f * c.wave;
    const float hz = minf(c.hz * (1.0f + depth * s.sweep * s.sweep), 0.3f * sr_);
    if (struck_ && !clear_) s.freq.snap(hz * invSr_);
    aim(s.freq, hz * invSr_);
    s.sweep *= exp2Fast(-0.72f * tick / tau);
    const float rattle = unit(2.0f * c.shape - 1.0f), push = minf(1.0f, 2.0f * c.shape);
    s.burst *= exp2Fast(-1.44f * tick / (0.05f + 0.25f * c.timbre));
    aim(s.drive, 1.05f + 5.0f * push * push);
    aim(s.body, 1.0f - 0.45f * rattle);
    aim(s.noise, 1.1f * rattle * s.burst);
}

void MutantOsc::drumRender(float* out, unsigned n) {
    DrumState& s = drum_;
    for (unsigned i = 0; i < n; ++i) {
        const float body = satCubic(sinPhase(s.phase) * s.drive.next()) * s.body.next();
        s.phase += phaseOf(s.freq.next());
        const float white = rng_.next();
        s.hp += (white - s.hp) * 0.12f;
        out[i] = body + (white - s.hp) * s.noise.next();
    }
}

} // namespace zero
