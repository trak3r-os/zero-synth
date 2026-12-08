// ZERO-OS — DIGITAL engine (MicroFreak-inspired timbral variety).
// Two models, selectable: FORMANT (3 band-pass resonators morphing between
// vowels A/E/I/O/U with own coefficient tables) and WAVETABLE (own
// band-limited tables, morphing). Macros (stable IDs 21..24):
// VOWEL/MORPH / STRIKE / DECAY / RESON. Velocity -> excitation brightness.
// MONO: one phase/envelope/filter bank; maxVoices is 1 until separate
// per-voice state actually exists. DECAY (id 23) is applied at the next
// note trigger, not live on a held note.
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"
#include "dsp/filter.h"
#include "dsp/smoother.h"

#include <array>
#include <vector>

namespace zero {

namespace dig_param {
constexpr ParameterId kModel = 1; // enum: 0 formant, 1 wavetable
constexpr ParameterId kVolume = 2;
constexpr ParameterId kExcitation = 3; // excitation brightness (strike filter cutoff)
constexpr ParameterId kMacroVowel = 21;  // formant vowel morph / wavetable morph
constexpr ParameterId kMacroStrike = 22; // excitation punch
constexpr ParameterId kMacroDecay = 23;  // amplitude decay
constexpr ParameterId kMacroReson = 24;  // formant Q / wavetable drive
} // namespace dig_param

class DigitalEngine final : public SynthEngine {
public:
    DigitalEngine();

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
    static constexpr unsigned int kTableSize = 256;
    static constexpr unsigned int kNumTables = 4;

    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;

    // Voice state.
    // DC blocker after the wavefolder (morphing two tables then folding gives an
    // asymmetric wave, i.e. DC). One-pole high-pass, ~10 Hz.
    float dcX_ = 0.0f, dcY_ = 0.0f;
    float phase_ = 0.0f;
    AdsrEnvelope ampEnv_;
    StateVariableFilter excFilter_; // excitation brightness
    std::array<StateVariableFilter, 3> formants_; // F1..F3 band-pass resonators
    std::array<float, 3> formantGain_{};
    float velocity_ = 0.0f;
    int note_ = -1;
    float baseFreq_ = 440.0f;
    int pitchBend_ = 0;

    // Own wavetables, band-limited by construction (generated at init).
    std::array<std::array<float, kTableSize>, kNumTables> tables_{};
    void buildTables();

    OnePoleSmoother smVowel_, smStrike_, smDecay_, smReson_;
    std::vector<float> blockBuffer_;
    double sampleRate_ = 48000.0;
    float masterVolume_ = 0.8f;

    float noteFrequency() const;
    float wavetableSample(float morph) const;
    float formantSample(float exc, float vowel, float reson);
};

} // namespace zero
