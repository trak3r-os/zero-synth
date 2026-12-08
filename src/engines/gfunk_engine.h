// ZERO-OS — G-FUNK engine: dedicated monophonic voice for the G-funk bank.
// One voice with portamento (glide) that keeps oscillator phase continuous
// through legato note changes, last-note priority with a held-note stack,
// delayed vibrato, sub-octave mix, and a resonant low-pass with its own
// envelope amount. Macros (stable IDs 21..24): GLIDE / VIBRATO / BRIGHTNESS /
// RELEASE — the OLED lead defaults. CC 21..24 map to these, CC 64 sustain,
// CC 120/123 panic.
#pragma once

#include "core/engine.h"
#include "dsp/envelope.h"
#include "dsp/filter.h"
#include "dsp/oscillator.h"
#include "dsp/smoother.h"

#include <array>
#include <vector>

namespace zero {

namespace gfunk_param {
constexpr ParameterId kWave = 1;        // enum: 0 sine, 1 tri, 2 saw, 3 pulse
constexpr ParameterId kCutoff = 2;      // filter base cutoff, Hz
constexpr ParameterId kVolume = 3;
constexpr ParameterId kResonance = 4;   // 0..0.9
constexpr ParameterId kSub = 5;         // sub-octave mix 0..1
constexpr ParameterId kAttack = 6;      // s
constexpr ParameterId kDecay = 7;       // s
constexpr ParameterId kSustain = 8;     // 0..1
constexpr ParameterId kFiltEnv = 9;     // filter envelope amount 0..1
constexpr ParameterId kMacroGlide = 21;      // portamento 0..2 s
constexpr ParameterId kMacroVibrato = 22;    // depth 0..1, delayed ~0.4 s
constexpr ParameterId kMacroBrightness = 23; // cutoff scale 0..1
constexpr ParameterId kMacroRelease = 24;    // release time, applied live
} // namespace gfunk_param

class GfunkEngine final : public SynthEngine {
public:
    GfunkEngine();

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
    unsigned int activeVoiceCount() const override { return stackSize_ == 0 && !ampEnv_.active() ? 0u : 1u; }

private:
    static constexpr unsigned int kMaxStack = 8;

    EngineInfo info_;
    ParameterSet params_;

    // Mono voice state.
    Oscillator osc_;      // main oscillator (phase never reset on legato)
    Oscillator sub_;      // sub-octave oscillator
    AdsrEnvelope ampEnv_;
    StateVariableFilter filter_;
    float currentFreq_ = 0.0f;   // slewed frequency (glide state)
    float targetFreq_ = 0.0f;    // frequency of the top of the note stack
    float velocity_ = 0.0f;
    int pitchBend_ = 0;          // -8192..8191
    float vibratoPhase_ = 0.0f;
    float vibratoRamp_ = 0.0f;   // delayed vibrato: 0..1 after note-on
    bool sustain_ = false;

    // Held-note stack for last-note priority (top = sounding note).
    std::array<int, kMaxStack> noteStack_{};
    std::array<bool, kMaxStack> pedaled_{};
    unsigned int stackSize_ = 0;

    OnePoleSmoother smGlide_, smVibrato_, smBrightness_, smRelease_;
    std::vector<float> blockBuffer_;
    double sampleRate_ = 48000.0;
    float masterVolume_ = 0.8f;

    float stackTopFrequency() const;
    void pushNote(int note);
    void removeNote(int note);
};

} // namespace zero
