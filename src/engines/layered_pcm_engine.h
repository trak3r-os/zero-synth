// ZERO-OS — LAYERED PCM engine: JV-style two-tone layered voice.
// Each note plays two independently enveloped tones. A tone reads one of
// eight original loop tables (generated at initialize: strings, vowels,
// bell, mallet, synth pulse, air) with its own pitch offset, filter, gain,
// pan, key range and velocity range (soft fades at the edges). Tables are
// additive (band-limited by construction) and bounded; playback is a
// linear-interpolated loop reader. 6 voices x 2 tones.
// Macros (stable IDs 21..24): BALANCE / BRIGHTNESS / ATTACK / RELEASE.
#pragma once

#include "core/engine.h"
#include "core/voice_gain.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"
#include "dsp/smoother.h"

#include <array>
#include <vector>

namespace zero {

namespace pcm_param {
constexpr ParameterId kWaveA = 1;   // enum: 8 loop tables
constexpr ParameterId kWaveB = 2;   // enum: 8 loop tables
constexpr ParameterId kBalance = 3; // tone A/B mix 0..1
constexpr ParameterId kCentsB = 4;  // tone B pitch offset, cents
constexpr ParameterId kKeyLoB = 5;  // tone B key range, MIDI notes
constexpr ParameterId kKeyHiB = 6;
constexpr ParameterId kVelLoB = 7;  // tone B velocity range 0..1 (soft fade)
constexpr ParameterId kVelHiB = 8;
constexpr ParameterId kBright = 9;  // Hz, both tone filters
constexpr ParameterId kAttack = 10; // s
constexpr ParameterId kDecay = 11;  // s
constexpr ParameterId kSustain = 12;
constexpr ParameterId kRelease = 13; // s
constexpr ParameterId kVolume = 14;
constexpr ParameterId kMacroBalance = 21;
constexpr ParameterId kMacroBright = 22;
constexpr ParameterId kMacroAttack = 23;
constexpr ParameterId kMacroRelease = 24;
} // namespace pcm_param

class LayeredPcmEngine final : public SynthEngine {
public:
    LayeredPcmEngine();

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
    static constexpr unsigned int kTables = 8;
    static constexpr unsigned int kTableLen = 2048;

    struct Tone {
        AdsrEnvelope env;
        float lp = 0.0f;      // one-pole low-pass state
        float phase = 0.0f;   // loop position [0,1)
        float gain = 0.0f;    // computed at note-on (key/velocity ranges)
    };
    struct Voice {
        Tone a, b;
        float baseFreq = 440.0f;
        float velocity = 0.0f;
        int note = -1;
    };

    EngineInfo info_;
    ParameterSet params_;
    AdaptiveVoiceGain voiceGain_;
    VoiceManager voices_{kMaxVoices};
    std::array<Voice, kMaxVoices> dspVoices_{};
    std::array<std::array<float, kTableLen>, kTables> tables_{};
    std::vector<float> blockBuffer_;
    OnePoleSmoother smBalance_, smBright_, smAttack_, smRelease_;
    double sampleRate_ = 44100.0;
    float masterVolume_ = 0.8f;
    int pitchBend_ = 0;

    void buildTables();
    static float smoothstep(float x);
    float readTable(unsigned int t, float phase) const;
    void startVoice(unsigned int slot, int note, float velocity);
};

} // namespace zero
