// ZERO-OS — G-FUNK engine: monophonic lead / bass voice for west-coast hip-hop:
// whistling portamento leads, worm leads, talking leads and round basses.
// Original DSP.
//
//   OSC 1 (+ sub), OSC 2 at a musical interval, breath noise
//     -> transistor ladder (6..24 dB/oct), 2x oversampled with the oscillators
//     -> TALK: three moving formants, the "tube in the mouth" sound
//     -> loudness contour
//
// The performance side is what makes it the genre: portamento (exponential or
// constant time) with running phases, SCOOP into the first note, vibrato that
// fades in and also moves the brightness. Last-note priority with a held-note
// stack (VaEngineBase). Macros 21..24: GLIDE / VIBRATO / BRIGHT / RELEASE.
// CC 1 = extra vibrato, channel pressure = brightness and vowel.
#pragma once

#include "dsp/va_classic.h"
#include "engines/va_engine_base.h"

namespace zero {

namespace gfunk_param {
// Ids 1..9 and 21..24 exist since the first version: presets and TRACK3R songs
// store them normalized, so range, curve and option spacing must not change.
constexpr ParameterId kWave = 1;        // 10 options; 0, 1/3, 2/3, 1 = SINE, TRI, SAW, PULSE
constexpr ParameterId kCutoff = 2;      // Hz
constexpr ParameterId kVolume = 3;
constexpr ParameterId kResonance = 4;   // 0..0.9
constexpr ParameterId kSub = 5;         // one octave below OSC 1
constexpr ParameterId kAttack = 6;      // s
constexpr ParameterId kDecay = 7;       // s
constexpr ParameterId kSustain = 8;
constexpr ParameterId kFiltEnv = 9;
constexpr ParameterId kSubWave = 10;    // SAME (as OSC 1) / SINE / SQUARE
constexpr ParameterId kWave2 = 11;
constexpr ParameterId kPitch2 = 12;     // interval in semitones
constexpr ParameterId kDetune2 = 13;    // cents
constexpr ParameterId kLevel2 = 14;
constexpr ParameterId kBreath = 15;
constexpr ParameterId kDrive = 16;
constexpr ParameterId kSlope = 17;
constexpr ParameterId kFDecay = 18;
constexpr ParameterId kContour = 19;    // AS AMP / OWN (F DECAY, F SUSTAIN)
constexpr ParameterId kFSustain = 20;
constexpr ParameterId kMacroGlide = 21;      // portamento 0..2 s
constexpr ParameterId kMacroVibrato = 22;    // depth 0..1 = 0..0.5 semitones, fades in
constexpr ParameterId kMacroBrightness = 23; // cutoff scale 0..1
constexpr ParameterId kMacroRelease = 24;    // s, applied live
constexpr ParameterId kKTrack = 25;
constexpr ParameterId kVelCut = 26;
constexpr ParameterId kGlide = 27;      // same value as the GLIDE macro
constexpr ParameterId kGlideMode = 28;
constexpr ParameterId kGlideCurve = 29; // EXPO: time constant; LINEAR: arrives after exactly GLIDE seconds
constexpr ParameterId kScoop = 30;      // semitones below a detached note where it starts
constexpr ParameterId kTrigger = 31;
constexpr ParameterId kVibrato = 32;    // same value as the VIBRATO macro
constexpr ParameterId kVibRate = 33;
constexpr ParameterId kVibDelay = 34;
constexpr ParameterId kVibCut = 35;     // the vibrato also moves the cutoff
constexpr ParameterId kTalk = 36;
constexpr ParameterId kVowel = 37;      // U O A E I
constexpr ParameterId kTalkEnv = 38;    // the filter contour opens the vowel
constexpr ParameterId kRelease = 39;    // same value as the RELEASE macro
constexpr ParameterId kVelocity = 40;
constexpr ParameterId kDrift = 41;
} // namespace gfunk_param

class GfunkEngine final : public VaEngineBase {
public:
    GfunkEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned) const override { return active_; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    struct Index {
        unsigned wave, sub, subWave, wave2, pitch2, detune2, level2, breath, drive, cutoff, reson, slope, filtEnv,
            ktrack, velCut, contour, fD, fS, a, d, s, r, velocity, volume, glide, glideMode, glideCurve, scoop, trigger,
            vibrato, vibRate, vibDelay, vibCut, talk, vowel, talkEnv, drift, bright;
    } ix_{};

    void updateEnvelopes();
    void applyWaves();
    void aim(float note); // new glide target

    dsp::ClassicOsc osc1_, oct_, osc2_, sub_; // oct_: the octave partial of SIN+OCT
    dsp::TransistorLadder ladder_;
    dsp::HalfbandDecimator decim_;
    dsp::SvfFilter formant_[3];
    dsp::OnePole hp_, breathTone_;
    dsp::NoiseGen rng_;
    dsp::AnalogEnv ampEnv_, filtEnv_;
    dsp::Lfo vibLfo_, drift_[2];

    bool active_ = false, held_ = false, sounded_ = false;
    float note_ = 60.0f, pitch_ = 60.0f, glideRate_ = 0.0f;
    float velocity_ = 1.0f, velNow_ = 1.0f; // struck and slewed (a retrigger must not step)

    dsp::Ramp f_, k_, amp_, gain_, scale_, l2_, ls_, breath_, bias_, talk_, fg_[3];
    unsigned pole_ = 3;
};

} // namespace zero
