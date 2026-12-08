// ZERO-OS — WEST COAST engine (mono, first delivery).
// Carrier + modulator oscillators with audio-rate phase modulation,
// wavefolder, and a low-pass gate (LPG) that closes volume and brightness
// together. A short "strike" envelope can pulse the LPG.
// Macros (stable IDs 21..24): FOLD / RATIO / STRIKE / DECAY.
// Velocity drives both level and timbre (modulation index).
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"
#include "dsp/filter.h"
#include "dsp/smoother.h"

namespace zero {

namespace wc_param {
constexpr ParameterId kWave = 1;       // carrier waveform (enum)
constexpr ParameterId kCutoff = 2;     // LPG base cutoff, Hz
constexpr ParameterId kVolume = 3;
constexpr ParameterId kLfoRate = 4;    // Hz
constexpr ParameterId kLfoDepth = 5;   // LFO -> fold drive
constexpr ParameterId kModIndex = 6;   // base PM index (macro/velocity add on top)
constexpr ParameterId kMacroFold = 21;   // wavefolder drive
constexpr ParameterId kMacroRatio = 22;  // modulator:carrier ratio
constexpr ParameterId kMacroStrike = 23; // LPG strike pulse amount
constexpr ParameterId kMacroDecay = 24;  // LPG decay time
} // namespace wc_param

class WestCoastEngine final : public SynthEngine {
public:
    WestCoastEngine();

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
    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;

    // Mono voice state.
    float carPhase_ = 0.0f;
    float modPhase_ = 0.0f;
    AdsrEnvelope lpgEnv_;      // gates volume + filter cutoff together
    float strike_ = 0.0f;      // short pulse added to the LPG env
    float strikeDecay_ = 0.0f;
    StateVariableFilter lpg_;
    float lfoPhase_ = 0.0f;
    float velocity_ = 0.0f;
    int note_ = -1;
    float baseFreq_ = 440.0f;
    int pitchBend_ = 0;

    // Smoothed macro values (automation-safe).
    OnePoleSmoother smFold_, smRatio_, smStrike_, smDecay_, smCutoff_;

    std::vector<float> blockBuffer_;
    double sampleRate_ = 48000.0;
    float masterVolume_ = 0.8f;

    float carrierSample(float mod) const;
    float noteFrequency() const;
};

} // namespace zero
