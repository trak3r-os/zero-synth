// ZERO-OS — SOLINE: 70s string machine and paraphonic ensemble. Sixteen keys on
// a divide-down generator: twelve master phases run freely and every octave is
// a bit shift of them, so octaves are phase-locked as in the original
// circuits. Keys feed three foot-buses (16', 8', 4'); fixed filters turn the
// buses into the registers (contrabass, cello, viola, violin, trumpet, horn,
// choir), then one shared resonant ladder with its own envelope, the triple
// bucket-brigade ensemble and a slow phaser.
//
// Mod wheel: vibrato. Pressure: swell (level and brightness). Velocity: VEL.
#pragma once

#include "dsp/string_fx.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace soline_param {
constexpr ParameterId kBass = 1, kCello = 2, kViola = 3, kViolin = 4, kTrumpet = 5, kHorn = 6, kChoir = 7, kPerc = 8;
constexpr ParameterId kVowel = 9, kPercHarm = 10, kPercDecay = 11, kDetune = 12, kAge = 13;
constexpr ParameterId kAttack = 30, kDecay = 31, kSustain = 32, kRelease = 33, kVelocity = 34;
constexpr ParameterId kCutoff = 40, kReso = 41, kEnvAmount = 42, kFAttack = 43, kFDecay = 44, kFSustain = 45, kFTrig = 46,
                      kFLfo = 47;
constexpr ParameterId kEnsemble = 50, kEnsRate = 51, kEnsSlow = 52, kEnsFast = 53, kEnsTone = 54, kWidth = 55;
constexpr ParameterId kPhaser = 60, kPhRate = 61, kPhDepth = 62, kPhColor = 63;
constexpr ParameterId kLfoRate = 70, kVibrato = 71, kVibDelay = 72, kTremolo = 73, kVolume = 74;
} // namespace soline_param

class SolineEngine final : public VaEngineBase {
public:
    SolineEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override { voices_[v].env.noteOff(); }
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].env.active(); }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kVoices = 16;
    enum Param : unsigned {
        pBass, pCello, pViola, pViolin, pTrumpet, pHorn, pChoir, pPerc,
        pVowel, pPercHarm, pPercDecay, pDetune, pAge,
        pAttack, pDecay, pSustain, pRelease, pVelocity,
        pCutoff, pReso, pEnvAmount, pFAttack, pFDecay, pFSustain, pFTrig, pFLfo,
        pEnsemble, pEnsRate, pEnsSlow, pEnsFast, pEnsTone, pWidth,
        pPhaser, pPhRate, pPhDepth, pPhColor,
        pLfoRate, pVibrato, pVibDelay, pTremolo, pVolume
    };
    struct Voice {
        dsp::AnalogEnv env;          // runs at control rate
        dsp::Ramp amp, perc;
        unsigned cls = 0, octave = 0; // pitch class, octave shift of the 16' phase
        float level = 1.0f, percEnv = 0.0f, percAttack = 0.0f;
        bool foot[3] = {};            // 16', 8', 4' below Nyquist
    };
    struct Divider { // one top-octave generator: 16' phase of every pitch class
        std::uint32_t phase[12] = {}, inc[12] = {};
        float rinc[12] = {};
    };
    void tuneDividers();
    void setFormants();

    std::array<Voice, kVoices> voices_;
    Divider div_[2];
    float classHz_[12] = {}, drift_[12] = {}, driftTarget_[12] = {};
    unsigned driftClass_ = 0;
    dsp::NoiseGen rng_;
    dsp::Lfo lfo_;
    float vibFade_ = 0.0f;
    bool foot_[3] = {}, dual_ = false, percOn_ = false, choirOn_ = false;
    float percCoef_ = 0.99f, dualGain_ = 1.0f;

    float bus_[3][kTick] = {}; // 16', 8', 4'
    float percBus_[kTick] = {};
    dsp::Ramp gain_[8];
    dsp::SvfFilter bassLp_, celloLp_, trumpetBp_, hornLp_, formant_[4];
    dsp::OnePole violaHp_, violaLp_, violinHp_, violinLp_;
    float formantGain_[4] = {};
    dsp::LadderFilter ladder_;
    dsp::AnalogEnv filterEnv_;
    unsigned keysDown_ = 0;
    dsp::BbdEnsemble ensemble_;
    dsp::StringPhaser phaser_;
    dsp::Ramp ensMix_, width_, tremolo_, hiss_, chordGain_;
    bool phaserOn_ = false;
    float phaserMix_ = 0.0f;
};

} // namespace zero
