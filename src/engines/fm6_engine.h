// ZERO-OS — FM6 engine: six-operator FM over the vendored Apache-2.0 core
// (third_party/fm6-core/fm6_core.c, a C port of msfa) through the original
// bridge src/engines/fm6/fm6_bridge.c. 44.1 kHz fixed-point, 6 voices,
// 32-frame render quantum buffered inside the bridge.
//
// Stable parameter IDs live above 65535 (base 0x10000) to exercise the full
// 32-bit ParameterId space of the LINK protocol: 0x10000 ALG .. 0x10007
// TRANSPOSE, then per operator (i = 0..5, base 0x10010 + 8*i) RATIO, LEVEL,
// ATTACK, DECAY, SUSTAIN, RELEASE. Macros 21..24 alias OP1 RATIO, OP1 LEVEL,
// FEEDBACK and LFO DEPTH (every write to either id updates both).
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "engines/fm6/fm6_bridge.h"

#include <vector>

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
constexpr ParameterId kOpBase = kBase + 0x10;  // per-op block of 8 ids
constexpr ParameterId kOpRatio = 0;   // +0, real 0.5..16
constexpr ParameterId kOpLevel = 1;   // +1, real 0..1
constexpr ParameterId kOpAttack = 2;  // +2, real 0..99 (rate)
constexpr ParameterId kOpDecay = 3;   // +3, real 0..99 (rate)
constexpr ParameterId kOpSustain = 4; // +4, real 0..1 (level)
constexpr ParameterId kOpRelease = 5; // +5, real 0..99 (rate)
constexpr ParameterId kMacroRatio = 21;  // alias of op 0 RATIO
constexpr ParameterId kMacroLevel = 22;  // alias of op 0 LEVEL
constexpr ParameterId kMacroFeedback = 23; // alias of FEEDBACK
constexpr ParameterId kMacroLfoDepth = 24; // alias of LFO DEPTH
constexpr ParameterId opParam(int op, ParameterId which) { return kOpBase + 8 * op + which; }
} // namespace fm6_param

class Fm6Engine final : public SynthEngine {
public:
    Fm6Engine();
    ~Fm6Engine() override;

    bool initialize(double sampleRate, unsigned int maxBlockSize) override;
    void reset() override;
    void noteOn(int note, float velocity, std::uint32_t sampleOffset = 0) override;
    void noteOff(int note, std::uint32_t sampleOffset = 0) override;
    void handleEvent(const MidiEvent& event) override;
    void setParameter(ParameterId id, float normalizedValue) override;
    float getParameter(ParameterId id) const override;
    const std::vector<ParameterDescriptor>& parameterDescriptors() const override {
        return params_.descriptors();
    }
    const EngineInfo& info() const override { return info_; }
    void process(float* left, float* right, unsigned int frames) override;
    unsigned int activeVoiceCount() const override;

private:
    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;
    fm6_inst_t* inst_ = nullptr;
    std::vector<int32_t> intBuf_;
    std::vector<float> blockBuffer_;
    double sampleRate_ = 44100.0;
    float masterVolume_ = 0.8f;
    int pitchBend_ = 0;   // -8192..8191
    int transpose_ = 0;   // semitones
    float dcX_ = 0.0f, dcY_ = 0.0f; // output DC blocker
    unsigned long clips_ = 0;       // samples clamped at the output

    void applyParam(ParameterId id);
    static ParameterId canonicalOf(ParameterId id); // macro alias -> canonical id
};

} // namespace zero
