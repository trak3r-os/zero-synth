// ZERO-OS — BEATBOX: analog-modelled drum machine. Eight kits built from the
// same synthesis parts as the classic analog machines (decaying sine bodies
// with pitch sweeps, filtered noise, a bank of six detuned squares for the
// metal), with per-section controls and a master bus (compressor, drive,
// bit crusher, performance filter, kick-driven ducking).
//
// Note map (General MIDI drums, extended to all 128 keys):
//   0..26    the long kick played chromatically: note n sounds MIDI pitch n + 24
//   27..87   GM/GM2 kit (36 kick, 38 snare, 39 clap, 42/44/46 hats, 49 crash...)
//   88..127  keys 28..67 again, a fifth higher and tighter
// Hits are one-shots. Closed and pedal hats choke the open hat; kicks and the
// chromatic bass choke each other. Velocity is the accent.
#pragma once

#include "dsp/drum_voice.h"
#include "dsp/fx.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace beatbox_param {
constexpr ParameterId kKit = 1, kTune = 2, kDecay = 3, kAccent = 4, kDrift = 5, kSpread = 6;
constexpr ParameterId kKickTune = 10, kKickDecay = 11, kKickPunch = 12, kKickClick = 13, kKickDrive = 14, kKickTone = 15,
                      kKickLevel = 16;
constexpr ParameterId kSnareTune = 30, kSnareDecay = 31, kSnareSnappy = 32, kSnareTone = 33, kSnareLevel = 34,
                      kClapTone = 35, kClapDecay = 36, kClapLevel = 37;
constexpr ParameterId kHatTune = 40, kHatTone = 41, kHatDecay = 42, kOpenDecay = 43, kHatLevel = 44, kCymbalDecay = 45,
                      kCymbalLevel = 46;
constexpr ParameterId kTomTune = 50, kTomDecay = 51, kTomSweep = 52, kTomLevel = 53, kPercTune = 54, kPercDecay = 55,
                      kPercLevel = 56;
constexpr ParameterId kPunch = 60, kDrive = 61, kCrush = 62, kPump = 63, kFilter = 64, kVolume = 65;
} // namespace beatbox_param

class BeatboxEngine final : public VaEngineBase {
public:
    enum class Kit : std::uint8_t { K808, K909, Hard, LoFi, Synth, Trap, Rhythm, Fm, kCount };
    enum class Group : std::uint8_t { Kick, Snare, Clap, Hat, Open, Cymbal, Tom, Perc, kCount };

    BeatboxEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned) override {} // one-shots
    void voiceKill(unsigned v) override { voices_[v].dsp.kill(); }
    bool voiceActive(unsigned v) const override { return voices_[v].dsp.active(); }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kVoices = 12;
    static constexpr unsigned kGroups = static_cast<unsigned>(Group::kCount);
    enum Param : unsigned {
        pKit, pTune, pDecay, pAccent, pDrift, pSpread,
        pKickTune, pKickDecay, pKickPunch, pKickClick, pKickDrive, pKickTone, pKickLevel,
        pSnareTune, pSnareDecay, pSnareSnappy, pSnareTone, pSnareLevel, pClapTone, pClapDecay, pClapLevel,
        pHatTune, pHatTone, pHatDecay, pOpenDecay, pHatLevel, pCymbalDecay, pCymbalLevel,
        pTomTune, pTomDecay, pTomSweep, pTomLevel, pPercTune, pPercDecay, pPercLevel,
        pPunch, pDrive, pCrush, pPump, pFilter, pVolume
    };
    struct Voice {
        dsp::DrumVoice dsp;
        Group group = Group::Kick;
        std::uint8_t choke = 0;
        float gain = 1.0f, pan = 0.0f, wide = 0.0f, decay = 1.0f;
    };
    struct GroupMod { float tune = 0.0f, decay = 1.0f, gain = 1.0f; };

    std::array<Voice, kVoices> voices_;
    std::array<GroupMod, kGroups> mods_{};
    dsp::NoiseGen rng_;
    float duck_ = 0.0f, duckCoef_ = 0.99f;

    // Master bus. The kick has its own compressor and drive: on a shared bus a
    // saturated kick would swallow the hats and the snare wires.
    struct Dynamics {
        float peak = 0.0f, follow = 0.0f;
        dsp::Ramp gain;
    };
    void compress(Dynamics& d, float amount);
    void glide(dsp::Ramp& ramp, float to);
    float kick_[kTick] = {}, spare_[kTick] = {}, side_[kTick] = {};
    Dynamics kickDyn_, restDyn_;
    dsp::DelayLine diffuse_[2];
    unsigned diffuseLen_[2] = {};
    float width_ = 0.0f;
    float attack_ = 0.05f, releaseCoef_ = 0.004f;
    dsp::Ramp driveGain_, driveComp_, driveMix_;
    bool settle_ = true, driveOn_ = false, crushOn_ = false, filterOn_ = false;
    float steps_ = 0.0f, invSteps_ = 0.0f, holdRate_ = 1.0f, holdPhase_ = 1.0f, heldL_ = 0.0f, heldR_ = 0.0f;
    dsp::SvfFilter filter_[2];
    dsp::Ramp filterMix_;
    bool highPass_ = false;
};

} // namespace zero
