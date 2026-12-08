// ZERO-OS — FM engine, 4 operators with independent envelopes.
// Three topologies: CHAIN (1->2->3->4), PAIRS (1->3, 2->4), MULTI_MOD
// (1,2,3 -> 4). Per-op ratio/level/decay, bounded feedback on the last
// operator. Macros (stable IDs 21..24): RATIO / INDEX / FEEDBACK / DECAY.
// Velocity drives modulation index (timbre) and level.
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"
#include "dsp/smoother.h"

#include <array>

namespace zero {

namespace fm_param {
constexpr ParameterId kTopology = 1; // enum: 0 chain, 1 pairs, 2 multi-mod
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
constexpr ParameterId kMacroRatio = 21;  // fine ratio multiplier on op2
constexpr ParameterId kMacroIndex = 22;  // global index scale
constexpr ParameterId kMacroFeedback = 23;
constexpr ParameterId kMacroDecay = 24;  // global decay scale
} // namespace fm_param

class FmEngine final : public SynthEngine {
public:
    FmEngine();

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
    unsigned int activeVoiceCount() const override { return voices_.activeCount(); }

private:
    static constexpr unsigned int kOps = 4;
    struct Voice {
        std::array<float, kOps> phase{};
        std::array<AdsrEnvelope, kOps> env;
        std::array<float, kOps> out{};
        int note = -1;
        float velocity = 0.0f;
        float baseFreq = 440.0f;
        float fbState = 0.0f; // per-voice feedback history
    };

    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;
    std::vector<Voice> dspVoices_;
    std::vector<float> blockBuffer_;
    double sampleRate_ = 48000.0;
    float masterVolume_ = 0.8f;
    int pitchBend_ = 0;

    OnePoleSmoother smIndex_, smFeedback_, smDecay_, smRatio_;

    float voiceFrequency(const Voice& v) const;
    void startVoice(unsigned int slot, int note, float velocity);
};

} // namespace zero
