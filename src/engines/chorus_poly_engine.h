// ZERO-OS — CHORUS POLY engine: Juno-style polyphonic pad/keys voice.
// Per voice: phase-stable band-limited saw + pulse (PWM) oscillator, an
// octave-down sub, amp ADSR and a filter ADSR driving a resonant SVF
// low-pass. The voice sum goes through a gentle high-pass and a pair of
// LFO-modulated delay taps (stereo chorus) with a centered dry mode.
// 6 voices with release overlap. Macros (stable IDs 21..24): CUTOFF /
// PWM / CHORUS / RELEASE. CC 64 sustain, CC 120/123 panic.
#pragma once

#include "core/engine.h"
#include "core/voice_gain.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"
#include "dsp/filter.h"
#include "dsp/oscillator.h"
#include "dsp/smoother.h"

#include <array>
#include <vector>

namespace zero {

namespace chorus_param {
constexpr ParameterId kWave = 1;      // enum: 0 SAW, 1 PULSE, 2 SAW+PULSE
constexpr ParameterId kCutoff = 2;    // Hz
constexpr ParameterId kResonance = 3; // 0..0.9
constexpr ParameterId kSub = 4;       // sub-octave mix 0..1
constexpr ParameterId kPwmBase = 5;   // base pulse width 0.05..0.95
constexpr ParameterId kAttack = 6;    // s
constexpr ParameterId kDecay = 7;     // s
constexpr ParameterId kSustain = 8;   // 0..1
constexpr ParameterId kFiltEnv = 9;   // filter envelope amount 0..1
constexpr ParameterId kVolume = 10;
constexpr ParameterId kMacroCutoff = 21;  // cutoff scale 0..1 (live)
constexpr ParameterId kMacroPwm = 22;     // PWM depth 0..1 (live)
constexpr ParameterId kMacroChorus = 23;  // chorus mix 0..1, 0 = centered dry
constexpr ParameterId kMacroRelease = 24; // release time 0.005..3 s (live)
} // namespace chorus_param

class ChorusPolyEngine final : public SynthEngine {
public:
    ChorusPolyEngine();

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
    static constexpr unsigned int kMaxVoices = 6;
    static constexpr unsigned int kDelayMax = 2048; // ~46 ms at 44.1 kHz

    struct Voice {
        Oscillator osc;       // saw or pulse (phase kept across retrigger)
        Oscillator pulse;     // second pulse osc when WAVE = SAW+PULSE
        Oscillator sub;       // octave down
        AdsrEnvelope ampEnv;
        AdsrEnvelope filtEnv;
        StateVariableFilter filter;
        float pan = 0.5f;     // 0 left .. 1 right
        float baseFreq = 440.0f;
        float velocity = 0.0f;
    };

    EngineInfo info_;
    ParameterSet params_;
    AdaptiveVoiceGain voiceGain_;
    VoiceManager voices_{kMaxVoices};
    std::array<Voice, kMaxVoices> dspVoices_{};
    std::vector<float> blockBuffer_;
    // Stereo chorus: two modulated delay taps + high-pass on the wet path.
    std::array<float, kDelayMax> delayL_{}, delayR_{};
    unsigned int delayPos_ = 0;
    float chorusPhaseL_ = 0.0f, chorusPhaseR_ = 0.5f;
    float hpL_ = 0.0f, hpR_ = 0.0f; // high-pass state of the wet path
    OnePoleSmoother smCutoff_, smPwm_, smChorus_, smRelease_;
    double sampleRate_ = 44100.0;
    float masterVolume_ = 0.8f;
    int pitchBend_ = 0; // -8192..8191

    void startVoice(unsigned int slot, int note, float velocity);
    void applyEnvelopeParams(Voice& v);
};

} // namespace zero
