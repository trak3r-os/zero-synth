// ZERO-OS — ORACLE 5 engine: five-voice analog poly synth in the spirit of the
// Californian and New York programmable polys of around 1980. Original DSP.
//
//   OSC A (hard sync to B), OSC B (audio, LO, fixed pitch), noise
//     -> 24 dB ladder or 12 dB state-variable filter (LP - notch - HP morph)
//     -> two RC envelopes per voice, stereo voice pan
// Oscillators and filters run 2x oversampled, so sync, audio-rate poly mod and
// high resonance stay free of audible aliasing.
//
// POLY MOD: filter envelope and OSC B (audio rate) to the pitch of A, its pulse
// width and the cutoff. UNISON stacks all five voices on one key. VINTAGE gives
// every voice its own tuning, cutoff, pulse width and envelope errors.
// Macros 21..24: CUTOFF / RESO / ENV AMT / POLY MOD (OSC B amount).
// CC 1 = LFO vibrato, channel pressure = brightness and a little vibrato.
#pragma once

#include "dsp/va_classic.h"
#include "engines/va_engine_base.h"

namespace zero {

namespace oracle_param {
constexpr ParameterId kWaveA = 1;
constexpr ParameterId kRangeA = 2;
constexpr ParameterId kSemiA = 3;
constexpr ParameterId kWidthA = 4;
constexpr ParameterId kSync = 5;
constexpr ParameterId kWaveB = 6;
constexpr ParameterId kRangeB = 7;   // LO 32' 16' 8' 4' 2'
constexpr ParameterId kSemiB = 8;
constexpr ParameterId kFineB = 9;
constexpr ParameterId kWidthB = 10;
constexpr ParameterId kKeysB = 11;
constexpr ParameterId kLoRate = 12;
constexpr ParameterId kLevelA = 13;
constexpr ParameterId kLevelB = 14;
constexpr ParameterId kNoise = 15;
constexpr ParameterId kDrive = 16;
constexpr ParameterId kPmEnv = 17;
constexpr ParameterId kPmOscB = 18;
constexpr ParameterId kPmDest = 19;
constexpr ParameterId kFilter = 20;
constexpr ParameterId kMacroCutoff = 21;
constexpr ParameterId kMacroReson = 22;
constexpr ParameterId kMacroEnv = 23;
constexpr ParameterId kMacroPolyMod = 24;
constexpr ParameterId kCutoff = 25;
constexpr ParameterId kReson = 26;
constexpr ParameterId kMorph = 27;   // state-variable filter: 0 LP, 0.5 notch, 1 HP
constexpr ParameterId kEnvAmt = 28;
constexpr ParameterId kKTrack = 29;
constexpr ParameterId kVelCut = 30;
constexpr ParameterId kFAttack = 31;
constexpr ParameterId kFDecay = 32;
constexpr ParameterId kFSustain = 33;
constexpr ParameterId kFRelease = 34;
constexpr ParameterId kAttack = 35;
constexpr ParameterId kDecay = 36;
constexpr ParameterId kSustain = 37;
constexpr ParameterId kRelease = 38;
constexpr ParameterId kVelocity = 39;
constexpr ParameterId kVolume = 40;
constexpr ParameterId kLfoShape = 41;
constexpr ParameterId kLfoRate = 42;
constexpr ParameterId kLfoPitch = 43;
constexpr ParameterId kLfoWidth = 44;
constexpr ParameterId kLfoCut = 45;
constexpr ParameterId kLfoFade = 46;
constexpr ParameterId kMode = 47;    // POLY / UNISON / UNI LEG
constexpr ParameterId kUniDetune = 48;
constexpr ParameterId kGlide = 49;
constexpr ParameterId kVintage = 50;
constexpr ParameterId kSpread = 51;
} // namespace oracle_param

class OracleEngine final : public VaEngineBase {
public:
    static constexpr unsigned kVoices = 5;
    OracleEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voice_[v].active; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    struct Index {
        unsigned waveA, rangeA, semiA, widthA, sync, waveB, rangeB, semiB, fineB, widthB, keysB, loRate, levelA, levelB,
            noise, drive, pmEnv, pmOscB, pmDest, filter, cutoff, reson, morph, envAmt, ktrack, velCut, fA, fD, fS, fR,
            a, d, s, r, velocity, volume, lfoShape, lfoRate, lfoPitch, lfoWidth, lfoCut, lfoFade, mode, uniDetune,
            glide, vintage, spread;
    } ix_{};

    // Oscillators and filter of one voice card.
    struct Card {
        dsp::ClassicOsc a, b;
        dsp::LadderFilter ladder;
        dsp::SvfFilter svf;
        dsp::Lfo drift;
        float tune = 0.0f, cut = 0.0f, pw = 0.0f, time = 0.0f; // fixed -1..1 component errors
        dsp::Ramp gl, gr;
        void silence() { ladder.reset(); svf.reset(); gl.snap(0.0f); gr.snap(0.0f); }
    };
    struct Voice {
        dsp::AnalogEnv amp, filt;
        float note = 60.0f, pitch = 60.0f;
        float velocity = 1.0f, struck = 1.0f; // slewed towards the struck value: a restrike must not step
        bool active = false, held = false, sounded = false;
    };

    void updateEnvelopes(unsigned v);
    void controlCard(Card& c, const Voice& v, float env, float amp, float detune, float pan);
    void renderCard(Card& c, unsigned n);

    Card card_[kVoices];
    Voice voice_[kVoices];
    // The cards run 2x oversampled into this bus; one decimator per side serves all.
    float osL_[2 * kTick] = {}, osR_[2 * kTick] = {};
    dsp::HalfbandDecimator decim_[2];
    dsp::Lfo lfo_;
    dsp::NoiseGen rng_;

    // Shared per-tick state.
    bool unison_ = false, svf_ = false, sync_ = false;
    bool pmPitch_ = false, pmWidth_ = false, pmCut_ = false;
    float lfoNow_ = 0.0f, vib_ = 0.0f, octA_ = 0.0f, octB_ = 0.0f;
    float pmTune_ = 1.0f; // undoes the pitch rise of the exponential poly-mod
    struct { float depth = -1.0f, width = 0.0f; int wave = -1; } tuned_; // what pmMean_ was computed for
    float pmMean_ = 1.0f;
    float pmB_ = 0.0f, resonance_ = 0.0f, gain_ = 1.0f, post_ = 1.0f;
    float mixA_ = 0.0f, mixB_ = 0.0f, mixN_ = 0.0f; // tick-start values of the mixer ramps
    float stepA_ = 0.0f, stepB_ = 0.0f, stepN_ = 0.0f;
    float lpW_ = 1.0f, hpW_ = 0.0f;
    unsigned tickOffset_ = 0; // samples already rendered in this tick
    bool mixPrimed_ = false;
};

} // namespace zero
