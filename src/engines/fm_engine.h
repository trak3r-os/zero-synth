// ZERO-OS — FM engine: four operators, eight voices, nine algorithms.
// Phase modulation with six operator waveforms, per-operator envelopes,
// velocity and detune, wide or fixed frequency ranges, feedback on either end
// of the stack, a detuned stereo double of the whole stack, a resonant
// low-pass, key scaling, pitch envelope and LFO. Modulation depth is
// limited per voice so that the side bands stay below Nyquist: high keys lose
// index instead of folding back as inharmonic noise.
// Macros (stable IDs 21..24): RATIO / INDEX / FEEDBACK / DECAY.
#pragma once

#include "dsp/fm_ops.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace fm_param {
// Enum of 9. CHAIN, PAIRS and MULTI MOD were the only three options once;
// they sit at 0, 4 and 8 so that their stored values (0, 0.5, 1) still match.
constexpr ParameterId kTopology = 1;
constexpr ParameterId kVolume = 2;
constexpr ParameterId kOpRatio1 = 3;
constexpr ParameterId kOpRatio2 = 4;
constexpr ParameterId kOpRatio3 = 5;
constexpr ParameterId kOpRatio4 = 6;
constexpr ParameterId kOpLevel1 = 7;
constexpr ParameterId kOpLevel2 = 8;
constexpr ParameterId kOpLevel3 = 9;
constexpr ParameterId kOpLevel4 = 10;
constexpr ParameterId kOpDecay1 = 11;
constexpr ParameterId kOpDecay2 = 12;
constexpr ParameterId kOpDecay3 = 13;
constexpr ParameterId kOpDecay4 = 14;
constexpr ParameterId kFeedback = 15; // bounded 0..0.9
constexpr ParameterId kSustain = 16;  // op envelope sustain level (held chords)
constexpr ParameterId kRelease = 17;
constexpr ParameterId kKeyIndex = 18;
constexpr ParameterId kKeyDecay = 19;
constexpr ParameterId kFeedbackOp = 20;
constexpr ParameterId kMacroRatio = 21;  // fine ratio multiplier on op2
constexpr ParameterId kMacroIndex = 22;  // global index scale
constexpr ParameterId kMacroFeedback = 23; // alias of FEEDBACK
constexpr ParameterId kMacroDecay = 24;  // global decay scale
constexpr ParameterId kOpAttack1 = 25;   // per-operator blocks of four
constexpr ParameterId kOpSustain1 = 29;  // added to SUSTAIN
constexpr ParameterId kOpVelocity1 = 33;
constexpr ParameterId kOpDetune1 = 37;
constexpr ParameterId kOpWave1 = 41;
constexpr ParameterId kPitchEnv = 45;
constexpr ParameterId kPitchTime = 46;
constexpr ParameterId kLfoRate = 47;
constexpr ParameterId kVibrato = 48;
constexpr ParameterId kLfoIndex = 49;
constexpr ParameterId kLfoDelay = 50;
constexpr ParameterId kMode = 51;
constexpr ParameterId kGlide = 52;
constexpr ParameterId kSpread = 53;
constexpr ParameterId kOpRange1 = 54;    // x1, x2, x4 or fixed frequency (RATIO x 100 Hz)
constexpr ParameterId kDual = 58;        // second, detuned operator stack on the other side
constexpr ParameterId kCutoff = 59;      // low-pass after the operators, 18 kHz = off
constexpr ParameterId kResonance = 60;
constexpr ParameterId kFilterEnv = 61;   // octaves, follows the envelope of OP1
} // namespace fm_param

class FmEngine final : public VaEngineBase {
public:
    FmEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].active; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kOps = 4;
    struct Op {
        std::uint32_t phase = 0, inc = 0;
        std::uint32_t phase2 = 0, inc2 = 0; // the DUAL copy
        dsp::Ramp amp;       // turns for a modulator, output level for a carrier
        dsp::AnalogEnv env;  // runs per control tick
    };
    struct Voice {
        bool active = false, ending = false;
        bool fresh = false;  // started from silence, ramps not primed yet
        float velocity = 0.0f;
        float lfoFade = 1.0f;
        dsp::GlidePitch pitch;
        dsp::DecayEnv pitchEnv;
        dsp::Ramp feedback;
        float history[2] = {0.0f, 0.0f}, history2[2] = {0.0f, 0.0f};
        dsp::SvfFilter filter[2];
        dsp::DcBlocker dc[2];
        bool filtered = false, stereo = false;
        std::array<Op, kOps> op;
        std::array<float, kOps> panL{}, panR{};
    };
    void setEnvelopes(Voice& v);
    void renderStack(Voice& v, bool second, float* l, float* r, unsigned n);

    std::array<Voice, 8> voices_{};
    unsigned algorithm_ = 0;
    std::array<float, kOps> ratio_{};     // relative to the note, or Hz when fixed
    std::array<bool, kOps> fixed_{};
    std::array<dsp::OpWave, kOps> wave_{};
    unsigned feedbackOp_ = 3;
    float dualRatio_ = 1.0f, dualGain_ = 1.0f;
    bool dual_ = false;
    float glideCoef_ = 1.0f, pitchCoef_ = 0.0f, lfo_ = 0.0f;
    float lastNote_ = -1.0f;
    bool envDirty_ = false;
    dsp::Lfo lfoGen_;

    // Dense parameter indexes, in definition order.
    unsigned topology_, volume_, feedback_, fbSrc_, index_, macroRatio_;
    unsigned ratioP_[kOps], range_[kOps], detune_[kOps], level_[kOps], waveP_[kOps], vel_[kOps];
    unsigned attack_[kOps], decay_[kOps], opSustain_[kOps];
    unsigned sustain_, release_, macroDecay_, keyIndex_, keyDecay_;
    unsigned pitchEnv_, pitchTime_, lfoRate_, vibrato_, lfoIndex_, lfoDelay_, mode_, glide_, spread_;
    unsigned dualP_, cutoff_, resonance_, filterEnv_;
};

} // namespace zero
