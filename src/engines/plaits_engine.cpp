#include "engines/plaits_engine.h"

// Same setting as the plaits_dsp library: portable C++ instead of Cortex-M asm.
#ifndef TEST
#define TEST
#endif
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-local-typedefs"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "plaits/dsp/fx/diffuser.h"
#include "plaits/dsp/physical_modelling/string.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/utils/random.h"
#pragma GCC diagnostic pop

#include <algorithm>
#include <cmath>
#include <cstring>

namespace zero {

using namespace dsp;

namespace {

enum Model { kString, kModal, kParticle };
constexpr unsigned kLine = plaits::kDelayLineSize, kStringFloats = kLine + kLine / 4;

// log2 for the waiting times of random impulses: |error| < 0.01, x > 0.
float log2Rough(float x) {
    std::uint32_t b;
    std::memcpy(&b, &x, sizeof(b));
    const float e = static_cast<float>(static_cast<std::int32_t>(b >> 23) - 127);
    b = (b & 0x7FFFFFu) | 0x3F800000u;
    std::memcpy(&x, &b, sizeof(x));
    return e + (x - 1.0f) * (1.34f - 0.34f * (x - 1.0f));
}
// Samples until the next impulse of a random train with `rate` per sample:
// the same statistics as drawing a number at every sample, for one draw.
unsigned waitFor(NoiseGen& rng, float rate) {
    const float u = (static_cast<float>(rng.nextU32() >> 8) + 1.0f) * (1.0f / 16777216.0f);
    return 1u + static_cast<unsigned>(std::min(-0.6931472f * log2Rough(u) / rate, 1.0e7f));
}
float uniform(NoiseGen& rng) { return static_cast<float>(rng.nextU32() >> 8) * (1.0f / 16777216.0f); }

// Plaits' stiffness law (lut_stiffness): below 0.25 the partials are squeezed,
// up to 0.3 harmonic, above that stretched.
float stiffness(float s) {
    if (s < 0.25f) return -(0.25f - s) * 0.25f;
    if (s < 0.3f) return 0.0f;
    if (s < 0.9f) return (s - 0.3f) / 0.6f;
    s = (s - 0.9f) * 10.0f;
    return 1.5f - 0.5f * sinTurnsBipolar(0.25f - 0.5f * s * s);
}

// Upstream's string is sharp: by up to 90 cents in the bass when it is stiff,
// because its dispersion all-pass is shorter than the correction assumes, and
// by about 10 cents because of the phase of the DC and damping filters. This
// returns the pitch to ask for so that the loop is one period long at f.
float stringPitch(float f, float amount) {
    f -= 1.149e-5f + 0.2f * f * f;
    if (amount <= 0.0f) return f;
    const float a = 0.618f * amount / (0.15f + amount), point = amount * (2.0f - amount) * 0.225f;
    const float period = 1.0f / f;
    float d = period;
    for (int i = 0; i < 2; ++i) {
        const float ap = d * point, corr = clampf(160.0f / 44100.0f * d, 1.0f, 2.1f);
        const float main = d - ap * (0.408f - point * 0.308f) * corr;
        if (ap < 4.0f || main < 4.0f) return f; // too short: upstream leaves the all-pass out
        const float turns = ap * f;
        const float t = a * sinTurnsBipolar(turns) / (1.0f + a * sinTurnsBipolar(0.25f - turns)), t2 = t * t;
        const float lag = turns - t * (1.0f - t2 * (0.3333333f - 0.2f * t2)) * (1.0f / kPi); // of the all-pass at f, in turns
        d *= period / (main + lag * period);
    }
    return 1.0f / d;
}

constexpr float kLoud = 1.3f; // strings and bars at the level of the other engines

float accented(float x, float vel) { return x + 0.25f * vel * (1.0f - x); }

} // namespace

struct PlaitsEngine::Upstream {
    plaits::String string[kVoices][2];
    stmlib::Svf excite[kVoices];
    plaits::Diffuser diffuser[2];
    float lines[kVoices][2 * kStringFloats]; // delay memory of the strings
    std::uint16_t memory[2][8192];           // and of the diffusers
};

PlaitsEngine::~PlaitsEngine() = default;

PlaitsEngine::PlaitsEngine() : VaEngineBase("plaits", "PLAITS", EngineCategory::Physical, kVoices) {
    using namespace plaits_param;
    info_.author = "ZERO-OS contributors (DSP: Emilie Gillet, Mutable Instruments, MIT)";
    info_.license = "MIT (ZERO-OS adapter); DSP MIT (Plaits/stmlib)";
    info_.tagline = "STRINGS BELLS CLOUDS";
    info_.minSampleRate = info_.maxSampleRate = 44100.0; // the vendored tables are for this rate

    section("MODEL");
    model_ = addEnum(kModel, "MODEL", {"STRING", "MODAL", "PARTICLE"}, 0);
    harm_ = add(kHarmonics, "HARMONICS", 0.0f, 1.0f, 0.5f);
    timbre_ = add(kTimbre, "TIMBRE", 0.0f, 1.0f, 0.5f);
    morph_ = add(kMorph, "MORPH", 0.0f, 1.0f, 0.5f);
    decay_ = add(kDecay, "DECAY", 0.0f, 1.0f, 0.5f);
    tune_ = add(kTune, "TUNE", -24.0f, 24.0f, 0.0f, "st");

    section("COURSE");
    course_ = addEnum(kCourse, "COURSE", {"OFF", "UNISON", "OCTAVE", "FIFTH", "SUB OCT"}, 0);
    detune_ = add(kDetune, "DETUNE", 0.0f, 50.0f, 7.0f, "ct");
    courseLevel_ = add(kCourseLevel, "COURSE LVL", 0.0f, 1.0f, 0.8f);
    width_ = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.4f);
    sub_ = add(kSub, "SUB", 0.0f, 1.0f, 0.0f);

    section("EXCITER");
    exciter_ = addEnum(kExciter, "EXCITER", {"STRIKE", "DUST", "BOTH"}, 0);
    dust_ = add(kDust, "DUST RATE", 0.0f, 1.0f, 0.7f);
    attack_ = addExp(kAttack, "ATTACK", 0.003f, 4.0f, 0.005f, "s");
    grainTone_ = add(kGrainTone, "GRAIN TONE", 0.0f, 7.0f, 0.0f, "oct");
    velTimbre_ = add(kVelTimbre, "VEL>TIMB", 0.0f, 1.0f, 0.0f);

    section("FILTER");
    filter_ = addEnum(kFilter, "FLT TYPE", {"OFF", "LP", "BP", "HP"}, 0);
    cutoff_ = addExp(kCutoff, "CUTOFF", 40.0f, 16000.0f, 2500.0f, "Hz");
    reso_ = add(kReso, "RESO", 0.0f, 1.0f, 0.2f);
    fltEnv_ = add(kFilterEnv, "FLT ENV", -4.0f, 6.0f, 0.0f, "oct");
    fltDecay_ = addExp(kFilterDecay, "FLT DECAY", 0.02f, 8.0f, 0.4f, "s");
    keyTrack_ = add(kKeyTrack, "KEY TRACK", 0.0f, 1.0f, 0.5f);
    velFilter_ = add(kVelFilter, "VEL>FLT", 0.0f, 1.0f, 0.0f);

    section("MOTION");
    lfoRate_ = addExp(kLfoRate, "LFO RATE", 0.03f, 16.0f, 0.4f, "Hz");
    lfoShape_ = addEnum(kLfoShape, "LFO SHAPE", {"SINE", "TRI", "SAW", "RAMP", "SQUARE", "S+H", "DRIFT"}, 0);
    lfoHarm_ = add(kLfoHarm, "LFO>HARM", -1.0f, 1.0f, 0.0f);
    lfoTimbre_ = add(kLfoTimbre, "LFO>TIMB", -1.0f, 1.0f, 0.0f);
    lfoMorph_ = add(kLfoMorph, "LFO>MORPH", -1.0f, 1.0f, 0.0f);
    lfoFilter_ = add(kLfoFilter, "LFO>FLT", -1.0f, 1.0f, 0.0f);
    vibrato_ = add(kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);

    section("OUT");
    drive2_ = add(kDrive, "DRIVE", 0.0f, 1.0f, 0.0f);
    diffuseP_ = add(kDiffuse, "DIFFUSE", 0.0f, 1.0f, 0.0f);
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    aliasMacro(kMacroTimbre, "TIMBRE", kTimbre);
    aliasMacro(kMacroMorph, "MORPH", kMorph);
    aliasMacro(kMacroHarmonics, "HARMONICS", kHarmonics);
    aliasMacro(kMacroDecay, "DECAY", kDecay);
}

bool PlaitsEngine::onInitialize() {
    up_ = std::make_unique<Upstream>();
    pluckNoise_.build();
    for (unsigned i = 0; i < kVoices; ++i) {
        stmlib::BufferAllocator alloc(up_->lines[i], sizeof(up_->lines[i]));
        for (auto& s : up_->string[i]) s.Init(&alloc);
    }
    for (unsigned c = 0; c < 2; ++c) {
        up_->diffuser[c].Init(up_->memory[c]);
        up_->diffuser[c].Reset();
    }
    for (Voice& v : v_) v.env.setSampleRate(sampleRate() / static_cast<float>(kTick)); // runs once per tick
    return true;
}

void PlaitsEngine::onReset() {
    lfo_.reset();
    lfo_.seed(77);
    vib_.reset();
    lfoValue_ = vibValue_ = 0.0f;
    tick_ = 0;
    drive_.snap(1.0f);
    driveBack_.snap(1.0f);
    driveMix_.snap(0.0f);
    if (diffusing_)
        for (auto& d : up_->diffuser) d.Reset();
    diffusing_ = false;
}

void PlaitsEngine::voiceKill(unsigned i) {
    Voice& v = v_[i];
    for (unsigned c = 0; c < 2; ++c) {
        v.bank[c].reset();
        up_->string[i][c].Reset();
        v.flt[c].reset();
        for (auto& o : v.post[c]) o.reset();
    }
    up_->excite[i].Init();
    v.rng.seed(700 + i * 13);
    v.random = 9001u + i * 7919u;
    for (unsigned g = 0; g < kGrains; ++g) {
        v.grain[g].x = v.grain[g].y = 0.0f;
        v.grain[g].rng.seed(100 + i * 17 + g);
        v.grain[g].wait = 0;
    }
    v.env.reset();
    v.used = v.gate = v.exciting = v.grainSync = false;
    v.level = v.gather = 0.0f;
    v.damper = 1.0f;
    v.pluck.left = 0;
    v.impulse = 0.0f;
    v.pos = kQuantum;
}

// Another model cannot take over a sounding voice: silence it.
void PlaitsEngine::onParameter(unsigned index) {
    if (index == model_)
        for (unsigned i = 0; i < kVoices; ++i) voiceKill(i);
}

void PlaitsEngine::voiceStart(unsigned i, int note, float velocity, bool) {
    Voice& v = v_[i];
    if (!v.used) {
        v.fresh = true;
        v.pos = kQuantum;
        v.level = v.gather = 0.0f;
        v.flt[0].reset();
        v.flt[1].reset();
        up_->excite[i].Init();
        v.env.reset();
        if (pi(model_) == kString)
            for (auto& s : up_->string[i]) s.Reset();
    } else if (v.damper < 1.0f) {
        // A damped string is struck again: what is left in it must not come
        // back up when the damper lifts.
        for (float& s : up_->lines[i]) s *= v.damper;
    }
    v.damper = 1.0f;
    v.note = static_cast<float>(note);
    v.vel = velocity;
    v.used = v.gate = true;
    v.age = 0;
    v.fltEnv = 1.0f;
    v.env.noteOn();
    v.dustWait = 0;
}

void PlaitsEngine::voiceRelease(unsigned i) {
    v_[i].gate = false;
    v_[i].env.noteOff();
}

// Partials of one course: Plaits' resonator (strike position 0.015, a decay
// that shortens faster the duller the timbre). The fundamental is kept on the
// played note; upstream lowers it as the partials stretch, by up to 13 st.
void PlaitsEngine::setModes(Voice& v, unsigned course) {
    const float f = v.f[course];
    const float bright = accented(v.bright, v.vel), ring = accented(v.ring, v.vel);
    const float bb = bright * (1.0f - 0.3f * v.harm) * (1.0f - 0.3f * ring);
    const float loss = bb * (2.0f - bb) * 0.85f + 0.15f;
    // Q = 500 * 2^(13.28 ring) as a -60 dB time; the damper shortens it.
    float t60 = std::min(1100.0f * exp2Fast(13.28f * ring), 30.0f * sampleRate());
    const float damper = 0.25f * exp2Fast(6.6f * p(decay_)) * sampleRate();
    const float cut = 2.0f * exp2Fast((bright * (2.0f - bright) - 0.5f) * 5.0f); // mallet, in harmonics
    float stretch = 1.0f, stiff = stiffness(v.harm), power = 1.0e-6f;
    float gain[kModes], freq[kModes];
    const float rcut2 = 1.0f / (cut * cut);
    float cosA = 1.0f, cosB = 0.9955620f; // cos(2 pi 0.015 i), by recursion
    for (unsigned i = 0; i < kModes; ++i) {
        const float r = static_cast<float>(i + 1) * stretch, fr = f * r;
        stretch += stiff;
        stiff *= stiff < 0.0f ? 0.93f : 0.98f;
        float g = 0.0f;
        if (fr < 0.49f) g = (0.5f + 0.5f * cosA) * (1.0f - 2.0f * fr) / (1.0f + r * r * rcut2);
        const float next = 2.0f * 0.9955620f * cosB - cosA;
        cosA = cosB;
        cosB = next;
        gain[i] = g;
        freq[i] = fr;
        power += g * g;
    }
    // Same strength for every spectrum; short notes a little louder.
    if (course == 0) v.norm = (0.33f + 0.25f * (1.0f - v.ring) * (1.0f - v.ring)) / std::sqrt(power);
    for (unsigned i = 0; i < kModes; ++i) {
        float t = std::max(t60, 60.0f);
        if (!v.gate) t = std::min(t, damper / std::sqrt(freq[i] / f));
        v.bank[course].setMode(i, std::min(freq[i], 0.49f), freq[i] < 0.49f ? t : 0.0f, gain[i]);
        t60 *= loss;
    }
}

// The strike itself, once the parameters of the note are known.
void PlaitsEngine::strike(Voice& v) {
    v.impulse = 0.0f;
    v.pluck.left = 0;
    v.dustWait = waitFor(v.rng, v.dustRate);
    if (pi(model_) == kParticle) { v.grainSync = true; return; }
    if (pi(exciter_) == 1) return; // dust only
    v.exciting = true;
    if (pi(model_) == kModal) { v.impulse = 1.0f; return; }
    // One period of noise; a dull pick lets less of it through and hits harder.
    v.pluck = pluckNoise_.start(1.0f / v.f[0], 1.0f, v.rng);
}

void PlaitsEngine::setTargets(unsigned i) {
    Voice& v = v_[i];
    const int model = pi(model_);
    v.harm = clampf(p(harm_) + p(lfoHarm_) * lfoValue_ * 0.5f, 0.0f, 1.0f);
    const float timbre = clampf(p(timbre_) + p(lfoTimbre_) * lfoValue_ * 0.5f + p(velTimbre_) * (v.vel - 0.75f) +
                                0.25f * (modWheel() + pressure()), 0.0f, 1.0f);
    v.bright = model == kString ? timbre * timbre : timbre;
    v.ring = clampf(p(morph_) + p(lfoMorph_) * lfoValue_ * 0.5f, 0.0f, 1.0f);
    const float semis = v.note + p(tune_) + bend() + vibValue_ * (0.4f * p(vibrato_) + 0.3f * modWheel());
    static constexpr float kInterval[5] = {0.0f, 0.0f, 12.0f, 7.0f, -12.0f};
    const float cents = pi(course_) > 0 ? p(detune_) * 0.01f : 0.0f;
    v.f[0] = std::min(noteToHz(semis - 0.5f * cents) * invSampleRate(), 0.24f);
    v.f[1] = std::min(noteToHz(semis + kInterval[pi(course_)] + 0.5f * cents) * invSampleRate(), 0.24f);
    v.subInc = hzToInc(noteToHz(semis - 12.0f), invSampleRate());
    v.dustRate = 2.0f * exp2Fast(12.0f * p(dust_)) * invSampleRate();
    if (model == kString) {
        const float b = accented(v.bright, v.vel);
        const float cut = std::min(4.0f * v.f[0] * exp2Fast((b * (2.0f - b) - 0.5f) * 6.0f), 0.499f);
        const float band = clampf(2.6f * cut, 0.004f, 1.0f);
        up_->excite[i].set_f_q<stmlib::FREQUENCY_DIRTY>(cut, pi(exciter_) == 0 ? 0.5f : 1.0f);
        v.pluckAmp = 0.42f / std::sqrt(band);
        v.norm = 1.8f + 0.6f * (1.0f - v.ring); // short notes a little louder
        v.dustAmp = std::min(0.10f / std::sqrt(v.dustRate), 5.0f);
    } else if (model == kModal) {
        v.dustAmp = std::min(0.05f / std::sqrt(v.dustRate), 1.2f);
    }
}

void PlaitsEngine::onControl() {
    ++tick_;
    lfoValue_ = lfo_.tick(p(lfoRate_), tickSeconds(), static_cast<LfoShape>(pi(lfoShape_)));
    vibValue_ = vib_.tick(5.2f, tickSeconds(), LfoShape::Sine);
    const float d = p(drive2_);
    const float push = 1.0f + 9.0f * d * d;
    drive_.to(push, kInvTick);
    driveBack_.to(exp2Fast(-0.55f * log2Rough(push)), kInvTick); // louder, but not by the whole gain
    driveMix_.to(std::min(1.0f, 4.0f * d), kInvTick);
    // Upstream diffuses the particles more the noisier they are.
    float amount = p(diffuseP_);
    if (pi(model_) == kParticle && p(morph_) < 0.5f) {
        const float raw = (1.0f - 2.0f * p(morph_)) * (1.0f - 2.0f * p(morph_));
        amount = std::max(amount, raw);
    }
    diffuse_ = amount;
}

void PlaitsEngine::voiceControl(unsigned i) {
    Voice& v = v_[i];
    const float dt = tickSeconds();
    const int model = pi(model_);
    const bool struck = v.age == 0;

    const float now = std::sqrt(v.gather * kInvTick);
    v.gather = 0.0f;
    v.level += (now - v.level) * (now > v.level ? 0.35f : 0.05f);

    setTargets(i);
    if (struck) strike(v);
    if (model == kModal && (struck || v.fresh || ((tick_ + i) & 3u) == 0)) {
        setModes(v, 0);
        if (pi(course_) > 0) setModes(v, 1);
    }

    v.env.setAdsr(p(attack_), 1.0f, 1.0f, model == kParticle ? std::max(0.05f, p(decay_)) : 0.06f);
    const float env = v.env.next();
    float amp = v.vel * (0.35f + 0.65f * v.vel) * p(volume_) * v.norm * kLoud;
    if (model == kParticle) {
        amp = v.vel * (0.35f + 0.65f * v.vel) * p(volume_) * 1.15f * env * (1.0f + 0.4f * pressure());
    } else {
        // Dust pushes only as hard as it takes to reach its level.
        const float goal = (model == kString ? 0.17f : 0.27f / (v.norm + 0.1f)) * env * (0.8f + 0.5f * pressure());
        v.dustLevel = pi(exciter_) == 0 || goal < 1.0e-5f ? 0.0f : env * clampf(3.0f * (goal - v.level) / goal, 0.0f, 1.0f);
        if (!v.gate && model == kString) {
            v.damper *= exp2Fast(-9.97f * dt / (0.25f * exp2Fast(6.6f * p(decay_))));
            amp *= v.damper;
        }
    }

    // Two courses left and right (or odd and even partials, or particles).
    const bool pair = pi(course_) > 0;
    const bool split = pair || model != kString;
    const float lvl = pair ? p(courseLevel_) : 1.0f;
    const float g = pair ? amp / std::sqrt(1.0f + lvl * lvl) * (model == kParticle ? 1.25f : 1.0f) : amp;
    const float far = split ? 1.0f - 0.9f * p(width_) : 1.0f;
    const float to[2][2] = {{g, g * far}, {g * lvl * far, g * lvl}};
    for (unsigned c = 0; c < 2; ++c)
        for (unsigned s = 0; s < 2; ++s) {
            if (v.fresh) v.gain[c][s].snap(to[c][s]);
            else v.gain[c][s].to(to[c][s], kInvTick);
        }
    v.sub.to(p(sub_) * 1.6f * v.level * amp, kInvTick);

    if (pi(filter_) > 0) {
        const float oct = v.fltEnv * p(fltEnv_) + p(keyTrack_) * (v.note - 60.0f) * (1.0f / 12.0f) +
                          p(velFilter_) * (v.vel - 0.75f) * 4.0f + p(lfoFilter_) * lfoValue_ * 3.0f + 1.5f * modWheel();
        const float hz = p(cutoff_) * exp2Fast(oct);
        for (auto& f : v.flt) f.set(hz, p(reso_) * 0.97f, invSampleRate(), kInvTick);
    }
    v.fltEnv *= exp2Fast(-6.0f * dt / p(fltDecay_));

    ++v.age;
    v.fresh = false;
    if (model == kParticle) {
        if (!v.env.active()) v.used = false;
    } else {
        const bool fed = v.exciting || (pi(exciter_) > 0 && v.env.active());
        const bool ringing = model == kString ? v.level * v.damper > 3.0e-5f || v.age < 60u : v.bank[0].ringing() || v.bank[1].ringing();
        if (!fed && !ringing) v.used = false;
    }
}

// 16 samples of excitation for a string or a bar; false = silence.
bool PlaitsEngine::renderExciter(unsigned i, float* x) {
    Voice& v = v_[i];
    const bool dusty = v.dustLevel > 0.0f || (pi(exciter_) > 0 && v.env.active());
    if (!v.exciting && !dusty) return false;
    for (unsigned k = 0; k < kQuantum; ++k) x[k] = 0.0f;
    x[0] = v.impulse;
    v.impulse = 0.0f;
    for (unsigned k = 0; k < kQuantum && v.pluck.left > 0; ++k) x[k] += v.pluck.next() * v.pluckAmp;
    if (dusty) {
        unsigned k = v.dustWait;
        while (k < kQuantum) {
            x[k] += (uniform(v.rng) * 1.6f - 0.3f) * v.dustAmp * v.dustLevel;
            k += waitFor(v.rng, v.dustRate);
        }
        v.dustWait = k - kQuantum;
    }
    if (pi(model_) == kString) {
        up_->excite[i].Process<stmlib::FILTER_MODE_LOW_PASS>(x, x, kQuantum);
        v.exciting = v.pluck.left > 0 || std::fabs(x[kQuantum - 1]) > 1.0e-5f;
    } else {
        v.exciting = false;
    }
    return true;
}

// Particles: every impulse restarts a resonance at a random pitch around the
// note; two one-poles at the note (GRAIN TONE opens them) tame what lands above.
void PlaitsEngine::renderGrains(Voice& v) {
    float a[2][kQuantum] = {};
    const float t = v.bright;
    const float root = noteToHz(60.0f + t * t * 72.0f) * invSampleRate();
    const float rate = root * root * (1.0f / static_cast<float>(kGrains));
    const float qs = v.ring >= 0.5f ? exp2Fast((v.ring - 0.5f) * 20.0f) : 1.0f; // Q - 0.5
    const float spread = 48.0f * v.harm * v.harm;
    for (unsigned g = 0; g < kGrains; ++g) {
        Grain& q = v.grain[g];
        if (v.grainSync) q.wait = g * 5; // all of them at the strike, not on one sample
        else q.wait = std::min(q.wait, static_cast<unsigned>(8.0f / rate)); // TIMBRE was turned up
        float* o = a[g & 1u];
        unsigned k = 0;
        bool first = v.grainSync;
        while (k < kQuantum) {
            if (q.wait == 0) {
                const float f = std::min(v.f[pi(course_) > 0 ? g & 1u : 0u] * semisToRatio(spread * q.rng.next()), 0.25f);
                const float t60 = 2.2f * (0.5f + qs) / f;
                const float r = exp2Fast(-9.965784f / t60);
                const std::uint32_t ph = static_cast<std::uint32_t>(f * 4294967296.0f);
                q.c = r * sinPhase(ph + 0x40000000u);
                q.s = r * sinPhase(ph);
                // As many particles overlap as fall into a decay time: scaled
                // so that sparse drops and dense clouds are about as loud.
                const float overlap = rate * static_cast<float>(kGrains) * t60 * 0.08f;
                // Either polarity: a dense cloud of one-sided drops would be a
                // constant offset, which chokes the drive stage behind it.
                const float hit = first ? ((g & 2u) ? -1.0f : 1.0f) : (0.35f + 0.65f * uniform(q.rng)) * ((q.rng.nextU32() >> 31) ? -1.0f : 1.0f);
                q.x += hit * 1.15f / std::sqrt(1.0f + overlap);
                q.wait = waitFor(q.rng, rate);
                first = false;
            }
            const unsigned run = std::min(kQuantum - k, q.wait);
            float x = q.x, y = q.y;
            const float c = q.c, s = q.s;
            for (unsigned e = k + run; k < e; ++k) {
                const float nx = c * x - s * y;
                y = s * x + c * y;
                x = nx;
                o[k] += y;
            }
            q.x = x;
            q.y = y;
            q.wait -= run;
        }
    }
    v.grainSync = false;
    const float open = exp2Fast(p(grainTone_)); // corner above the note
    const float level = 0.5f + 0.5f / (open * open);
    for (unsigned c = 0; c < 2; ++c) {
        const float g = tanPi(std::min(v.f[pi(course_) > 0 ? c : 0u] * open, 0.45f)), k = g / (1.0f + g);
        OnePole &first = v.post[c][0], &second = v.post[c][1];
        first.a = second.a = std::min(1.0f, 2.0f * k);
        for (unsigned n = 0; n < kQuantum; ++n) v.out[c][n] = second.lp(first.lp(a[c][n])) * level;
    }
}

void PlaitsEngine::renderQuantum(unsigned i) {
    Voice& v = v_[i];
    const int model = pi(model_);
    const unsigned courses = pi(course_) > 0 ? 2 : 1;
    v.pos = 0;
    if (model == kParticle) { renderGrains(v); return; }
    float x[kQuantum];
    const bool driven = renderExciter(i, x);
    for (auto& o : v.out)
        for (float& s : o) s = 0.0f;
    if (model == kModal) {
        if (courses == 1) v.bank[0].process(driven ? x : nullptr, v.out[0], v.out[1], kQuantum);
        else
            for (unsigned c = 0; c < 2; ++c) v.bank[c].process(driven ? x : nullptr, v.out[c], v.out[c], kQuantum);
        return;
    }
    if (!driven)
        for (float& s : x) s = 0.0f;
    const float h = v.harm;
    const float bend = h < 0.24f ? (h - 0.24f) * 4.166f : (h > 0.26f ? (h - 0.26f) * 1.35135f : 0.0f);
    stmlib::Random::Seed(v.random); // upstream's generator is global: keep instances apart
    for (unsigned c = 0; c < courses; ++c)
        up_->string[i][c].Process(stringPitch(v.f[c], bend), bend, accented(v.bright, v.vel), accented(v.ring, v.vel), x, v.out[c], kQuantum);
    v.random = stmlib::Random::state();
}

void PlaitsEngine::voiceRender(unsigned i, float* outL, float* outR, unsigned n) {
    Voice& v = v_[i];
    float l[kTick], r[kTick];
    float sum = 0.0f;
    for (unsigned k = 0; k < n; ++k) {
        if (v.pos >= kQuantum) renderQuantum(i);
        const float a = v.out[0][v.pos], b = v.out[1][v.pos];
        ++v.pos;
        sum += a * a + b * b;
        l[k] = a * v.gain[0][0].next() + b * v.gain[1][0].next();
        r[k] = a * v.gain[0][1].next() + b * v.gain[1][1].next();
    }
    v.gather += sum;
    if (v.sub.value > 1.0e-6f || v.sub.inc > 0.0f) {
        for (unsigned k = 0; k < n; ++k) {
            const float s = sinPhase(v.subPh) * v.sub.next();
            v.subPh += v.subInc;
            l[k] += s;
            r[k] += s;
        }
    } else {
        v.sub.value += v.sub.inc * static_cast<float>(n);
    }
    const int type = pi(filter_);
    if (type > 0) {
        const SvfMode mode = static_cast<SvfMode>(type - 1);
        for (unsigned k = 0; k < n; ++k) {
            outL[k] += v.flt[0].process(l[k], mode);
            outR[k] += v.flt[1].process(r[k], mode);
        }
    } else {
        for (unsigned k = 0; k < n; ++k) { outL[k] += l[k]; outR[k] += r[k]; }
    }
}

void PlaitsEngine::onBus(float* l, float* r, unsigned n) {
    if (driveMix_.value > 1.0e-4f || driveMix_.inc > 0.0f) {
        for (unsigned k = 0; k < n; ++k) {
            const float g = drive_.next(), m = driveMix_.next(), back = driveBack_.next();
            l[k] += (tanhFast(l[k] * g) * back - l[k]) * m;
            r[k] += (tanhFast(r[k] * g) * back - r[k]) * m;
        }
    }
    if (diffuse_ > 0.002f || diffusing_) {
        // 12-bit delay memory: used four times hotter to keep its noise down.
        diffusing_ = true;
        for (unsigned k = 0; k < n; ++k) { l[k] *= 4.0f; r[k] *= 4.0f; }
        const float amount = 0.8f * diffuse_ * diffuse_, time = 0.25f + 0.5f * diffuse_;
        up_->diffuser[0].Process(amount, time, l, n);
        up_->diffuser[1].Process(amount, time, r, n);
        const float d2 = diffuse_ * diffuse_, back = 0.25f / (1.0f + 0.9f * d2 * d2); // the loop gathers level
        for (unsigned k = 0; k < n; ++k) { l[k] *= back; r[k] *= back; }
    }
}

} // namespace zero
