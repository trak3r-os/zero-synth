// ZERO-OS — LADDER MONO engine: Moog-style monophonic bass/lead voice.
// Two band-limited oscillators (saw + pulse/saw mix) plus a third detuned
// oscillator in the DETUNE wave mode, a sub octave, portamento with
// continuous phase through legato, last-note priority with a held-note
// stack. Driven mixer into a bounded nonlinear four-pole resonant low-pass
// ladder with amp and filter contours and keyboard tracking.
// Macros (stable IDs 21..24): CUTOFF / RESONANCE / DRIVE / GLIDE.
// CC 1 = vibrato depth, CC 64 sustain, CC 120/123 panic.
#pragma once

#include "core/engine.h"
#include "dsp/envelope.h"
#include "dsp/oscillator.h"
#include "dsp/smoother.h"

#include <array>
#include <vector>

namespace zero {

namespace ladder_param {
constexpr ParameterId kWave = 1;      // enum: 0 SAW, 1 PULSE, 2 SAW+PLS, 3 DETUNE
constexpr ParameterId kOscMix = 2;    // saw/pulse balance 0..1
constexpr ParameterId kSub = 3;       // sub-octave mix 0..1
constexpr ParameterId kCutoff = 4;    // Hz
constexpr ParameterId kResonance = 5; // 0..0.95
constexpr ParameterId kDrive = 6;     // 0..1
constexpr ParameterId kFiltEnv = 7;   // filter contour amount 0..1
constexpr ParameterId kKTrack = 8;    // keyboard tracking 0..1
constexpr ParameterId kAttack = 9;    // s
constexpr ParameterId kDecay = 10;    // s
constexpr ParameterId kSustain = 11;  // 0..1
constexpr ParameterId kVolume = 12;
constexpr ParameterId kMacroCutoff = 21;  // cutoff scale 0..1 (live)
constexpr ParameterId kMacroResonance = 22; // 0..0.95 (live)
constexpr ParameterId kMacroDrive = 23;   // 0..1 (live)
constexpr ParameterId kMacroGlide = 24;   // portamento 0..2 s (next note)
} // namespace ladder_param

class LadderMonoEngine final : public SynthEngine {
public:
    LadderMonoEngine();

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
    static constexpr unsigned int kPoles = 4;

    EngineInfo info_;
    ParameterSet params_;

    Oscillator oscA_;    // saw
    Oscillator oscB_;    // pulse (mixed by OSC MIX)
    Oscillator oscC_;    // detuned third (DETUNE mode)
    Oscillator sub_;
    AdsrEnvelope ampEnv_;
    AdsrEnvelope filtEnv_;
    std::array<float, kPoles> ladder_{}; // four one-pole low-pass states
    float currentFreq_ = 0.0f;
    float targetFreq_ = 0.0f;
    float velocity_ = 0.0f;
    int pitchBend_ = 0;
    float vibratoPhase_ = 0.0f;
    float vibratoRamp_ = 0.0f;
    float modWheel_ = 0.0f; // CC 1
    bool sustain_ = false;

    std::array<int, kMaxStack> noteStack_{};
    std::array<bool, kMaxStack> pedaled_{};
    unsigned int stackSize_ = 0;

    OnePoleSmoother smCutoff_, smResonance_, smDrive_, smGlide_;
    std::vector<float> blockBuffer_;
    double sampleRate_ = 44100.0;
    float masterVolume_ = 0.8f;

    float stackTopFrequency() const;
    void pushNote(int note);
    void removeNote(int note);
    float ladderLowpass(float in, float cutoffHz, float resonance);
};

} // namespace zero
