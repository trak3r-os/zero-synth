// ZERO-OS — LADDER MONO engine: three-oscillator monophonic bass / lead synth
// in the tradition of the first American stage monosynths. Original DSP.
//
//   OSC 1 (+ sub), OSC 2 (hard sync to 1), OSC 3 (audio or LFO), noise
//     -> mixer that overdrives the filter, output-to-input feedback loop
//     -> 24 dB transistor ladder with saturation in every stage; SPACING and
//        WIDTH switch in a second one for a stereo pair
//     -> loudness contour
//
// Everything up to the filter runs 2x oversampled. OSC 3 and/or noise modulate
// pitch and cutoff, at audio rate when OSC 3 is in an audible range.
// Glide keeps the oscillator phases running; last-note priority with a held
// note stack (VaEngineBase). Macros 21..24: CUTOFF / RESO / DRIVE / GLIDE.
// CC 1 = vibrato, channel pressure opens the filter.
#pragma once

#include "dsp/va_classic.h"
#include "engines/va_engine_base.h"

namespace zero {

namespace ladder_param {
// Ids 1..12 and 21..24 exist since the first version: presets and TRACK3R songs
// store them normalized, so range, curve and option spacing must not change.
constexpr ParameterId kWave = 1;      // 10 options; 0, 1/3, 2/3, 1 = SAW, PULSE, SAW+PLS, DETUNE
constexpr ParameterId kOscMix = 2;    // saw/pulse balance of SAW+PLS
constexpr ParameterId kSub = 3;       // sine one octave below OSC 1
constexpr ParameterId kCutoff = 4;    // Hz
constexpr ParameterId kResonance = 5; // 0..0.95, oscillates from ~0.85
constexpr ParameterId kDrive = 6;     // mixer gain into the ladder, level compensated
constexpr ParameterId kFiltEnv = 7;   // filter contour amount
constexpr ParameterId kKTrack = 8;    // 1 = the cutoff follows the keyboard
constexpr ParameterId kAttack = 9;    // s
constexpr ParameterId kDecay = 10;    // s
constexpr ParameterId kSustain = 11;
constexpr ParameterId kVolume = 12;
constexpr ParameterId kRange1 = 13;   // 32' 16' 8' 4' 2'
constexpr ParameterId kDrift = 14;
constexpr ParameterId kWave2 = 15;
constexpr ParameterId kRange2 = 16;
constexpr ParameterId kSemi2 = 17;
constexpr ParameterId kFine2 = 18;    // cents
constexpr ParameterId kSync = 19;     // OSC 2 hard-synced to OSC 1
constexpr ParameterId kWave3 = 20;
constexpr ParameterId kMacroCutoff = 21;  // cutoff scale on top of CUTOFF
constexpr ParameterId kMacroResonance = 22;
constexpr ParameterId kMacroDrive = 23;
constexpr ParameterId kMacroGlide = 24;   // portamento time constant 0..2 s
constexpr ParameterId kRange3 = 25;   // LO 32' 16' 8' 4' 2'
constexpr ParameterId kSemi3 = 26;
constexpr ParameterId kFine3 = 27;
constexpr ParameterId kKeys3 = 28;    // OSC 3 follows the keyboard
constexpr ParameterId kLoRate = 29;   // Hz, OSC 3 rate in LO
constexpr ParameterId kLevel1 = 30;
constexpr ParameterId kLevel2 = 31;
constexpr ParameterId kLevel3 = 32;
constexpr ParameterId kNoise = 33;
constexpr ParameterId kNoiseColor = 34;
constexpr ParameterId kFeedback = 35; // output back into the mixer
constexpr ParameterId kModMix = 36;   // OSC 3 .. noise
constexpr ParameterId kPitchMod = 37;
constexpr ParameterId kFiltMod = 38;
constexpr ParameterId kVibRate = 39;  // Hz, mod-wheel vibrato
constexpr ParameterId kSlope = 40;    // 24 / 18 / 12 / 6 dB per octave
constexpr ParameterId kVelCut = 41;
constexpr ParameterId kContour = 42;  // AS AMP: the filter follows ATTACK..RELEASE; OWN: F ATTACK..
constexpr ParameterId kFAttack = 43;
constexpr ParameterId kFDecay = 44;
constexpr ParameterId kFSustain = 45;
constexpr ParameterId kFRelease = 46;
constexpr ParameterId kRelease = 47;
constexpr ParameterId kVelocity = 48; // velocity -> loudness
constexpr ParameterId kGlide = 49;    // same value as the GLIDE macro
constexpr ParameterId kGlideMode = 50;
constexpr ParameterId kTrigger = 51;
constexpr ParameterId kSpacing = 52;  // two ladders, left and right cutoff up to 2 octaves apart
constexpr ParameterId kWidth = 53;    // OSC 2 to the left ladder, OSC 3 to the right one
constexpr ParameterId kEnvOsc2 = 54;  // filter contour to the pitch of OSC 2: sync sweeps
constexpr ParameterId kEnvPitch = 55; // filter contour to all pitches: zaps and kicks
} // namespace ladder_param

class LadderMonoEngine final : public VaEngineBase {
public:
    LadderMonoEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned) const override { return active_; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    struct Index { // dense parameter indices
        unsigned wave, oscMix, sub, range1, drift, wave2, range2, semi2, fine2, sync, wave3, range3, semi3, fine3,
            keys3, loRate, level1, level2, level3, noise, color, feedback, drive, modMix, pitchMod, filtMod, vibRate,
            cutoff, reson, slope, filtEnv, ktrack, velCut, contour, fA, fD, fS, fR, a, d, s, r, velocity, volume,
            glide, glideMode, trigger, macroCutoff, spacing, width,
            envOsc2, envPitch;
    } ix_{};

    void updateEnvelopes();

    dsp::ClassicOsc osc1_, osc1b_, osc2_, osc3_, sub_; // 1b: second saw of DETUNE
    struct Channel {
        dsp::TransistorLadder ladder;
        dsp::HalfbandDecimator decim;
        dsp::OnePole hp; // removes the offset of the asymmetric drive
        void reset() { ladder.reset(); decim.reset(); hp.reset(); }
    } ch_[2];
    dsp::PinkNoise pink_;
    dsp::NoiseGen rng_;
    dsp::AnalogEnv ampEnv_, filtEnv_;
    dsp::Lfo drift_[3], vib_;

    bool active_ = false, held_ = false, sounded_ = false;
    float note_ = 60.0f, pitch_ = 60.0f; // target and gliding pitch, semitones
    float velocity_ = 1.0f, velNow_ = 1.0f; // struck and slewed (a retrigger must not step)

    // Per-tick state used by the renderer.
    dsp::Ramp f_[2], k_, amp_, gain_, scale_, l1_, l1b_, l2_, l3_, ls_, ln_, fb_, bias_, width_;
    float pitchTune_ = 1.0f, pitchMean_ = 1.0f; // undo the pitch rise of exponential FM
    struct { float depth = -1.0f; int wave = -1; } tuned_; // what pitchMean_ was computed for
    float pitchDepth_ = 0.0f, filtDepth_ = 0.0f, modMix_ = 0.0f;
    float out_ = 0.0f, mod3_ = 0.0f;
    unsigned pole_ = 3;
    bool syncOn_ = false, audioMod_ = false, stereo_ = false;
};

} // namespace zero
