// ZERO-OS — CHORUS POLY engine: six-voice DCO poly in the spirit of the
// classic Japanese chorus synths.
// Per voice: one digitally stable oscillator whose saw, pulse (manual, LFO or
// envelope PWM) and square sub share a phase, an optional detuned second DCO
// (LAYER), shared noise, a 24 dB resonant
// low-pass that self-oscillates and one ADSR for filter and amplifier (the
// amplifier can follow the gate instead). The voice sum goes through the
// four-position high-pass (first position = bass boost) and the stereo
// bucket-brigade chorus (I, II, I+II). Voices run at twice the sample rate.
// Macros (stable ids 21..24): CUTOFF scale / PWM / CHORUS / RELEASE.
// Ids 1..10 and 21..24 keep the ranges and roles of the first version, so its
// presets and TRACK3R songs still load; everything added later defaults to
// "as before".
#pragma once

#include "dsp/bbd_chorus.h"
#include "dsp/edge_osc.h"
#include "dsp/oversample.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace chorus_param {
constexpr ParameterId kWave = 1;      // enum: 0 SAW, 1 PULSE, 2 SAW+PULSE
constexpr ParameterId kCutoff = 2;    // Hz
constexpr ParameterId kResonance = 3; // 0..0.9 (self-oscillates near the top)
constexpr ParameterId kSub = 4;       // sub-octave mix 0..1
constexpr ParameterId kPwmBase = 5;   // base pulse width 0.05..0.95
constexpr ParameterId kAttack = 6;    // s
constexpr ParameterId kDecay = 7;     // s
constexpr ParameterId kSustain = 8;   // 0..1
constexpr ParameterId kFiltEnv = 9;   // filter envelope amount 0..1
constexpr ParameterId kVolume = 10;
constexpr ParameterId kLfoRate = 11;
constexpr ParameterId kLfoDelay = 12;
constexpr ParameterId kLfoWave = 13;
constexpr ParameterId kRange = 14;
constexpr ParameterId kPwmMode = 15;
constexpr ParameterId kVibrato = 16;
constexpr ParameterId kNoise = 17;
constexpr ParameterId kHpf = 18;
constexpr ParameterId kEnvType = 19;
constexpr ParameterId kLfoVcf = 20;
constexpr ParameterId kMacroCutoff = 21;  // cutoff scale 0..1 (live)
constexpr ParameterId kMacroPwm = 22;     // PWM: width offset or modulation depth, see kPwmMode
constexpr ParameterId kMacroChorus = 23;  // chorus mix 0..1, 0 = centered dry
constexpr ParameterId kMacroRelease = 24; // release time 0.005..3 s (live)
constexpr ParameterId kKeyTrack = 25;
constexpr ParameterId kVelVcf = 26;
constexpr ParameterId kRelease = 27;      // = kMacroRelease
constexpr ParameterId kVcaMode = 28;
constexpr ParameterId kVelocity = 29;
constexpr ParameterId kMode = 30;
constexpr ParameterId kPorta = 31;
constexpr ParameterId kSpread = 32;
constexpr ParameterId kChorusMode = 33;
constexpr ParameterId kPwm = 34;          // = kMacroPwm
constexpr ParameterId kChorus = 35;       // = kMacroChorus
constexpr ParameterId kLayer = 36;        // level of the second, detuned DCO
constexpr ParameterId kLayerDetune = 37;  // cents
} // namespace chorus_param

class ChorusPolyEngine final : public VaEngineBase {
public:
    ChorusPolyEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].sounding; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kOver = 2;
    static constexpr unsigned kSteps = kTick * kOver; // inner samples per control interval
    static constexpr float kInvSteps = 1.0f / static_cast<float>(kSteps);

    struct Voice {
        struct Dco {
            std::uint32_t phase = 0; // of the sub: the DCO runs at exactly twice its rate
            std::uint32_t inc = 16;  // sub increment
            float rinc = 1.0f;       // 1 / DCO increment
        } dco, layer;
        std::uint32_t width = 0x80000000u;
        std::int32_t widthInc = 0;
        dsp::EdgeLine line;
        dsp::LadderFilter filter;
        dsp::AnalogEnv env, gate;
        dsp::Ramp amp;
        float gainL = 0.7f, gainR = 0.7f;
        float note = 60.0f, target = 60.0f;
        float velocity = 1.0f;
        float tolerance = 0.0f;  // filter spread between the voice boards, octaves
        bool held = false;
        bool sounding = false;
    };

    // A value that moves linearly over the control interval, shared by all voices.
    struct Shared {
        float value = 0.0f, inc = 0.0f;
        void to(float t) { value += inc * static_cast<float>(kSteps); inc = (t - value) * kInvSteps; }
        void snap(float t) { value = t; inc = 0.0f; }
    };
    struct Mix { float saw, dSaw, pulse, dPulse, sub, dSub; }; // gains and their steps per inner sample
    static void renderDco(Voice::Dco& d, std::uint32_t width, std::int32_t widthInc, Mix m, float* b, unsigned n);
    void updateEnvelopes();
    void mixerTargets(float& saw, float& pulse, float& sub, float& noise) const;

    std::array<Voice, kVoices> voices_{};
    dsp::Lfo lfo_;
    dsp::NoiseGen noiseGen_;
    dsp::BbdChorus chorus_;
    float noise_[kSteps] = {};
    float busL_[kSteps] = {}, busR_[kSteps] = {};
    dsp::Decimator2<kTick> decimL_, decimR_;
    float invInner_ = 1.0f / 88200.0f;
    Shared gSaw_, gPulse_, gSub_, gNoise_, gLayer_, volume_;
    unsigned offset_ = 0; // inner samples rendered since the last control tick
    float lfoValue_ = 0.0f;
    float hpfZ_[2] = {}, hpfCoef_ = 0.02f, hpfCoefTarget_ = 0.02f, hpfMixTarget_ = 0.0f;
    dsp::Ramp hpfMix_;

    unsigned iWave_, iCutoff_, iReson_, iSub_, iPw_, iAttack_, iDecay_, iSustain_, iFiltEnv_, iVolume_;
    unsigned iLfoRate_, iLfoDelay_, iLfoWave_, iRange_, iPwmMode_, iPwm_, iVibrato_, iNoise_, iHpf_, iEnvType_, iLfoVcf_;
    unsigned iScale_, iKeyTrack_, iVelVcf_, iRelease_, iVcaMode_, iVelocity_, iMode_, iPorta_, iSpread_, iChorusMode_, iChorus_, iLayer_, iLayerDetune_;
};

} // namespace zero
