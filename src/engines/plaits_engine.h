// ZERO-OS — PLAITS engine: three physical-ish models after Mutable
// Instruments Plaits (MIT DSP in third_party/plaits), at 44.1 kHz.
//   STRING    the vendored delay-loop string: HARMONICS bends the bridge
//             (< 0.24, buzz) or stiffens the string (> 0.26), TIMBRE the pick,
//             MORPH how long it rings
//   MODAL     Plaits' 24-partial resonator law: HARMONICS stretches the
//             partials, TIMBRE the mallet, MORPH the ring
//   PARTICLE  clouds of enveloped resonances: HARMONICS spreads their pitch,
//             TIMBRE their density, MORPH from diffused noise to ringing tones
// Upstream's modal and particle loops are replaced by cheaper ones with the
// same laws (dsp/modal_bank.h; impulses scheduled instead of drawn per
// sample). Added here: a second course (detuned pair, octave...), dust as a
// sustained exciter, a filter, motion, sub, drive and one shared diffuser.
// 6 voices. Parameter ids base 0x30000; macros 21..24 alias TIMBRE, MORPH,
// HARMONICS, DECAY.
#pragma once

#include "dsp/modal_bank.h"
#include "dsp/pluck_noise.h"
#include "engines/va_engine_base.h"

#include <array>
#include <memory>

namespace zero {

namespace plaits_param {
constexpr ParameterId kBase = 0x30000;
constexpr ParameterId kModel = kBase + 0;      // enum: 0 STRING, 1 MODAL, 2 PARTICLE
constexpr ParameterId kHarmonics = kBase + 1;  // 0..1
constexpr ParameterId kTimbre = kBase + 2;     // 0..1
constexpr ParameterId kMorph = kBase + 3;      // 0..1
constexpr ParameterId kDecay = kBase + 4;      // 0..1 how long a note lasts after key-up
constexpr ParameterId kVolume = kBase + 5;     // 0..1
constexpr ParameterId kMacroTimbre = 21;       // alias of TIMBRE
constexpr ParameterId kMacroMorph = 22;        // alias of MORPH
constexpr ParameterId kMacroHarmonics = 23;    // alias of HARMONICS
constexpr ParameterId kMacroDecay = 24;        // alias of DECAY
constexpr ParameterId kTune = 30;
constexpr ParameterId kCourse = 31;    // enum: OFF, UNISON, OCTAVE, FIFTH, SUB OCT
constexpr ParameterId kDetune = 32;    // cents
constexpr ParameterId kCourseLevel = 33;
constexpr ParameterId kWidth = 34;
constexpr ParameterId kSub = 35;
constexpr ParameterId kExciter = 40;   // enum: STRIKE, DUST, BOTH
constexpr ParameterId kDust = 41;      // density of the dust
constexpr ParameterId kAttack = 42;    // of dust and particles, s
constexpr ParameterId kVelTimbre = 43;
constexpr ParameterId kGrainTone = 44; // corner of the particles' low-pass, octaves above the note
constexpr ParameterId kFilter = 50;    // enum: OFF, LP, BP, HP
constexpr ParameterId kCutoff = 51;
constexpr ParameterId kReso = 52;
constexpr ParameterId kFilterEnv = 53; // octaves
constexpr ParameterId kFilterDecay = 54;
constexpr ParameterId kKeyTrack = 55;
constexpr ParameterId kVelFilter = 56;
constexpr ParameterId kLfoRate = 60;
constexpr ParameterId kLfoShape = 61;
constexpr ParameterId kLfoHarm = 62;
constexpr ParameterId kLfoTimbre = 63;
constexpr ParameterId kLfoMorph = 64;
constexpr ParameterId kLfoFilter = 65;
constexpr ParameterId kVibrato = 66;
constexpr ParameterId kDrive = 70;
constexpr ParameterId kDiffuse = 71;
} // namespace plaits_param

class PlaitsEngine final : public VaEngineBase {
public:
    PlaitsEngine();
    ~PlaitsEngine() override;

private:
    struct Upstream; // the vendored objects, kept out of this header
    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kModes = 24;
    static constexpr unsigned kGrains = 6;
    static constexpr unsigned kQuantum = 16;

    // One particle: a resonance restarted at a new random pitch by impulses.
    struct Grain {
        float x = 0.0f, y = 0.0f, c = 0.0f, s = 0.0f;
        unsigned wait = 0; // samples to the next impulse
        dsp::NoiseGen rng;
    };

    struct Voice {
        dsp::ModalBank<kModes> bank[2];
        std::array<Grain, kGrains> grain;
        dsp::OnePole post[2][2];
        float note = 60.0f, vel = 1.0f;
        bool used = false, gate = false, fresh = true;
        unsigned age = 0;             // control ticks since the strike
        dsp::AnalogEnv env;           // particles and dust
        float damper = 1.0f;          // extra level after key-up
        float fltEnv = 0.0f;
        // Targets for the next quantum
        float f[2] = {};              // pitch of both courses, cycles per sample
        float harm = 0.5f, bright = 0.5f, ring = 0.5f; // Plaits' structure, brightness and damping
        float dustRate = 0.0f, dustAmp = 0.0f, dustLevel = 0.0f;
        unsigned dustWait = 0;
        bool grainSync = false;
        // Exciter
        float impulse = 0.0f;
        dsp::PluckNoise::Burst pluck;
        float pluckAmp = 0.0f;
        bool exciting = false;
        // The models render fixed quanta: this decouples them from tick and host block.
        float out[2][kQuantum] = {};  // the two courses
        unsigned pos = kQuantum;
        // Level and output
        float level = 0.0f, gather = 0.0f;
        float norm = 1.0f;
        std::uint32_t subPh = 0, subInc = 0;
        dsp::Ramp gain[2][2], sub;    // [course][side]
        dsp::SvfFilter flt[2];
        std::uint32_t random = 1;     // stmlib's generator, kept per voice
        dsp::NoiseGen rng;
    };

    std::array<Voice, kVoices> v_;
    std::unique_ptr<Upstream> up_;
    dsp::PluckNoise pluckNoise_;
    dsp::Lfo lfo_, vib_;
    float lfoValue_ = 0.0f, vibValue_ = 0.0f;
    unsigned tick_ = 0;
    dsp::Ramp drive_, driveBack_, driveMix_;
    float diffuse_ = 0.0f;
    bool diffusing_ = false;

    unsigned model_, harm_, timbre_, morph_, tune_, course_, detune_, courseLevel_, width_, exciter_, dust_, attack_, velTimbre_, grainTone_,
        decay_, filter_, cutoff_, reso_, fltEnv_, fltDecay_, keyTrack_, velFilter_, lfoRate_, lfoShape_, lfoHarm_, lfoTimbre_,
        lfoMorph_, lfoFilter_, vibrato_, sub_, drive2_, diffuseP_, volume_;

    void strike(Voice& v);
    void setModes(Voice& v, unsigned course);
    void renderQuantum(unsigned i);
    bool renderExciter(unsigned i, float* x);
    void renderGrains(Voice& v);
    void setTargets(unsigned i);

    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return v_[v].used; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;
};

} // namespace zero
