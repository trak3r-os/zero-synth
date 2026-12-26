// ZERO-OS — HYPERSAW: super-saw machine for trance and EDM.
// Inspired by the late-90s oscillator that stacked seven detuned saws: every
// voice plays a stereo stack of up to nine, plus a second layer (sub, octave,
// fifth), through a key-tracked resonant high-pass and a low-pass, with an
// attack pitch envelope. The whole engine then runs through PUMP: a ducking
// curve or a rhythmic gate at a free rate, shared by all voices.
#pragma once

#include "dsp/stereo_filter.h"
#include "engines/va_engine_base.h"

namespace zero {

class HypersawEngine final : public VaEngineBase {
public:
    HypersawEngine();

    static constexpr unsigned kVoices = 8;

    // Parameter ids, stable: presets and MIDI maps refer to them.
    enum Id : ParameterId {
        kSaws = 1, kDetune = 2, kMix = 3, kSpread = 4, kNoise = 5, kPhase = 6,
        kLayer = 7, kLayerLevel = 8, kLayerDetune = 9, kOctave = 10, kPitchAmt = 11, kPitchTime = 12, kGlide = 13,
        kHpf = 14, kHpReso = 15, kCutoff = 16, kReso = 17, kType = 18, kDrive = 19, kEnvAmt = 20,
        kTrack = 25, kVelCut = 26,
        kFAttack = 27, kFDecay = 28, kFSustain = 29, kFRelease = 30,
        kAttack = 31, kDecay = 32, kSustain = 33, kRelease = 34, kPunch = 35, kVelAmp = 36,
        kLfoRate = 37, kLfoShape = 38, kLfoFade = 39, kLfoPitch = 40, kLfoCut = 41, kLfoDetune = 42, kLfoPan = 43,
        kPump = 44, kPumpRate = 45, kPumpMode = 46, kPumpShape = 47, kPumpCut = 48, kPumpSync = 49,
        kPlayMode = 50, kVolume = 51,
    };

protected:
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
    enum LayerKind : int { kLayerOff, kLayerSubSine, kLayerSubSquare, kLayerOctDown, kLayerFifth, kLayerOctUp, kLayerOctFifth };

    struct Voice {
        bool active = false, dying = false, snap = true;
        float note = 60.0f, pitch = 60.0f, velocity = 1.0f, pitchEnv = 0.0f, punch = 0.0f;
        dsp::AnalogEnv fenv, aenv; // on the control clock
        dsp::Lfo lfo;
        dsp::SuperSaw<9> stack;
        dsp::SuperSaw<5> layer;
        dsp::VaOsc sub;
        dsp::NoiseGen noise;
        dsp::StereoSvf hpf, svf;
        dsp::StereoLadderFilter ladder;
        dsp::Ramp layerGain, noiseGain, drive, gL, gR;
    };

    float pumpGain(); // control rate: position of the ducking curve or gate, 0..1

    Voice voice_[kVoices];
    dsp::NoiseGen rng_;
    float lastPitch_ = 60.0f;
    float cutOct_ = 0.0f, hpfOct_ = 0.0f, vibrato_ = 0.0f;
    std::uint32_t vibPhase_ = 0, pumpPhase_ = 0;
    unsigned pumpStep_ = 0;
    float duck_ = 0.0f;       // current gain reduction 0..1, slewed
    dsp::Ramp pumpRamp_{1.0f, 0.0f};
    float pitchDecay_ = 0.9f, punchDecay_ = 0.96f;
    unsigned saws_ = 7;
    int layerKind_ = 0, type_ = 0, pumpMode_ = 0;
    bool mono_ = false, legato_ = false, resetPhase_ = false, pumpKey_ = false;

    // Dense parameter indices, in definition order.
    unsigned iSaws_, iDetune_, iMix_, iSpread_, iNoise_, iPhase_, iLayer_, iLayerLevel_, iLayerDetune_, iOctave_, iPitchAmt_,
        iPitchTime_, iGlide_, iHpf_, iHpReso_, iCutoff_, iReso_, iType_, iDrive_, iEnvAmt_, iTrack_, iVelCut_, iFAttack_,
        iFDecay_, iFSustain_, iFRelease_, iAttack_, iDecay_, iSustain_, iRelease_, iPunch_, iVelAmp_, iLfoRate_, iLfoShape_,
        iLfoFade_, iLfoPitch_, iLfoCut_, iLfoDetune_, iLfoPan_, iPump_, iPumpRate_, iPumpMode_, iPumpShape_, iPumpCut_,
        iPumpSync_, iPlayMode_, iVolume_;
};

} // namespace zero
