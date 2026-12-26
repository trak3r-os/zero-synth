// ZERO-OS — FM6 engine: six-operator FM over the vendored Apache-2.0 core
// (third_party/fm6-core/fm6_core.c, a C port of msfa) through the original
// bridge src/engines/fm6/fm6_bridge.c. 44.1 kHz fixed-point operators, ten
// voices, 32 algorithms, exact frequency ratios, per-operator velocity, an
// optional detuned stereo double of every voice, key scaling, pitch envelope
// and an output level that follows the number of carriers.
//
// Stable parameter IDs live above 65535 (base 0x10000) to exercise the full
// 32-bit ParameterId space of the LINK protocol: 0x10000 ALG .. 0x1000F, then
// per operator (i = 0..5, base 0x10010 + 8*i) RATIO, LEVEL, ATTACK, DECAY,
// SUSTAIN, RELEASE, VEL, then 0x10040.. Macros 21..24 alias OP6 RATIO, OP6
// LEVEL, FEEDBACK and LFO DEPTH (every write to either id updates both).
#pragma once

#include "dsp/fm_ops.h"
#include "engines/fm6/fm6_bridge.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace fm6_param {
constexpr ParameterId kBase = 0x10000;
constexpr ParameterId kAlg = kBase + 0;        // enum 0..31 (32 algorithms)
constexpr ParameterId kFeedback = kBase + 1;   // 0..7
constexpr ParameterId kVolume = kBase + 2;     // 0..1
constexpr ParameterId kLfoRate = kBase + 3;    // 0..99
constexpr ParameterId kLfoDepth = kBase + 4;   // 0..99 (pitch mod depth)
constexpr ParameterId kLfoAmd = kBase + 5;     // 0..99 (amp mod depth)
constexpr ParameterId kLfoDelay = kBase + 6;   // 0..99
constexpr ParameterId kTranspose = kBase + 7;  // -24..+24 semitones
constexpr ParameterId kBright = kBase + 8;     // level offset of all modulators
constexpr ParameterId kKeyTone = kBase + 9;    // modulators softer up the keyboard
constexpr ParameterId kKeyRate = kBase + 10;   // envelopes faster up the keyboard
constexpr ParameterId kDual = kBase + 11;      // detuned second voice on the other side
constexpr ParameterId kLfoWave = kBase + 12;
constexpr ParameterId kMode = kBase + 13;      // POLY, MONO, LEGATO
constexpr ParameterId kGlide = kBase + 14;
constexpr ParameterId kSpread = kBase + 15;
constexpr ParameterId kOpBase = kBase + 0x10;  // per-op block of 8 ids
constexpr ParameterId kOpRatio = 0;   // +0, real 0.5..16
constexpr ParameterId kOpLevel = 1;   // +1, real 0..1
constexpr ParameterId kOpAttack = 2;  // +2, real 0..99 (rate)
constexpr ParameterId kOpDecay = 3;   // +3, real 0..99 (rate)
constexpr ParameterId kOpSustain = 4; // +4, real 0..1 (level)
constexpr ParameterId kOpRelease = 5; // +5, real 0..99 (rate)
constexpr ParameterId kOpVelocity = 6; // +6, real 0..7
constexpr ParameterId kPitchEnv = kBase + 0x40;  // semitones, falls to the note
constexpr ParameterId kPitchTime = kBase + 0x41;
constexpr ParameterId kMacroRatio = 21;  // alias of op 0 RATIO
constexpr ParameterId kMacroLevel = 22;  // alias of op 0 LEVEL
constexpr ParameterId kMacroFeedback = 23; // alias of FEEDBACK
constexpr ParameterId kMacroLfoDepth = 24; // alias of LFO DEPTH
constexpr ParameterId opParam(int op, ParameterId which) { return kOpBase + 8 * op + which; }
} // namespace fm6_param

class Fm6Engine final : public VaEngineBase {
public:
    Fm6Engine();
    ~Fm6Engine() override;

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
    static constexpr int kOps = 6;
    struct Voice {
        bool active = false;
        unsigned pos = FM6_QUANTUM;   // read position in the quantum
        dsp::GlidePitch pitch;
        dsp::DecayEnv pitchEnv;
        float logHz = 0.0f;           // log2 of the frequency, set per tick
        float toneOffset = 0.0f;      // key scaling of the modulators, octaves of level
        float hz = 440.0f;
        std::array<float, FM6_QUANTUM> left{}, right{};
        dsp::Ramp gainL, gainR;
        bool fresh = false;           // gains not primed yet
    };
    void renderQuantum(unsigned v);
    void updateLevels();

    fm6_inst_t* inst_ = nullptr;
    std::array<Voice, FM6_NVOICE> voices_{};
    std::array<float, kOps> ratioGoal_{}, ratio_{}; // log2 of the ratios; the second follows the first
    bool ratiosPrimed_ = false;
    float autoGain_ = 1.0f;
    float modLevel_ = 0.0f;          // BRIGHT, wheel and pressure, octaves of level
    float glideCoef_ = 1.0f, pitchCoef_ = 0.0f, wheelVibrato_ = 0.0f;
    float lastNote_ = -1.0f;
    bool dual_ = false;
    dsp::Lfo wheelLfo_;

    // Dense parameter indexes, in definition order.
    unsigned alg_, feedback_, bright_, keyTone_, keyRate_, dualP_, spread_, volume_;
    unsigned op_[kOps][7];
    unsigned lfoRate_, lfoDepth_, lfoAmd_, lfoDelay_, lfoWave_;
    unsigned transpose_, pitchEnv_, pitchTime_, mode_, glide_;
};

} // namespace zero
