// ZERO-OS — SINE engine: polyphonic sine oscillator with ADSR, velocity,
// pitch bend and 8 macros. Reference engine to validate MIDI -> audio.
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"
#include "dsp/oscillator.h"

#include <array>
#include <vector>

namespace zero {

// Parameter IDs (stable, independent of display names).
namespace sine_param {
constexpr ParameterId kAttack = 1;
constexpr ParameterId kDecay = 2;
constexpr ParameterId kSustain = 3;
constexpr ParameterId kRelease = 4;
constexpr ParameterId kVolume = 5;
constexpr ParameterId kPan = 6;
constexpr ParameterId kGlide = 7;
constexpr ParameterId kDetune = 8;
constexpr ParameterId kMacro1 = 20;
constexpr ParameterId kMacro2 = 21;
constexpr ParameterId kMacro3 = 22;
constexpr ParameterId kMacro4 = 23;
constexpr ParameterId kMacro5 = 24;
constexpr ParameterId kMacro6 = 25;
constexpr ParameterId kMacro7 = 26;
constexpr ParameterId kMacro8 = 27;
} // namespace sine_param

class SineEngine final : public SynthEngine {
public:
    SineEngine();

    bool initialize(double sampleRate, unsigned int maxBlockSize) override;
    void reset() override;

    void noteOn(int note, float velocity, std::uint32_t sampleOffset = 0) override;
    void noteOff(int note, std::uint32_t sampleOffset = 0) override;
    void handleEvent(const MidiEvent& event) override;

    void setParameter(ParameterId id, float normalizedValue) override;
    float getParameter(ParameterId id) const override;
    const std::vector<ParameterDescriptor>& parameterDescriptors() const override { return params_.descriptors(); }

    const EngineInfo& info() const override { return info_; }

    void process(float* left, float* right, unsigned int frames) override;
    unsigned int activeVoiceCount() const override { return voices_.activeCount(); }

private:
    struct Voice {
        Oscillator osc;
        AdsrEnvelope env;
        int note = -1;
        float baseFreq = 440.0f;
        float velocity = 0.0f;
        float pan = 0.0f;
        float glideTarget = 0.0f;
        float currentFreq = 0.0f;
        float lfoPhase = 0.0f;
        bool gliding = false;
    };

    void applyParametersToVoices();
    void startVoice(unsigned int slot, int note, float velocity);
    float voiceFrequency(const Voice& v) const;

    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;
    std::vector<Voice> dspVoices_;
    std::vector<float> blockBuffer_; // preallocated mono scratch
    double sampleRate_ = 48000.0;
    int pitchBend_ = 0; // -8192..8191
    float bendRangeSemitones_ = 2.0f;
    float masterVolume_ = 0.8f;
};

} // namespace zero
