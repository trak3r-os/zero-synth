// ZERO-OS — PADSYNTH engine: evolving stereo spectral pads.
// Each patch prepares two band-limited loop tables (inverse-DFT of a seeded
// harmonic spectrum — PADsynth-style, original implementation). A held note
// crossfades between the two profiles (live MORPH); stereo width comes from
// two slightly detuned readers per voice (SPREAD). Table rebuilds happen on
// patch/seed changes (control thread), never in process(). 4 voices.
// Macros (stable IDs 21..24): MORPH / BRIGHTNESS / SPREAD / RELEASE.
#pragma once

#include "core/engine.h"
#include "core/voice_gain.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"
#include "dsp/smoother.h"

#include <array>
#include <vector>

namespace zero {

namespace pad_param {
constexpr ParameterId kSeedA = 1;    // enum: 6 spectral profiles
constexpr ParameterId kSeedB = 2;    // enum: 6 spectral profiles
constexpr ParameterId kRolloff = 3;  // generated-spectrum brightness 0..1
constexpr ParameterId kAttack = 4;   // s
constexpr ParameterId kDecay = 5;    // s
constexpr ParameterId kSustain = 6;
constexpr ParameterId kRelease = 7;  // s
constexpr ParameterId kVolume = 8;
constexpr ParameterId kDetune = 9;   // base detune cents 0..20
constexpr ParameterId kMacroMorph = 21;   // profile blend 0..1 (live)
constexpr ParameterId kMacroBright = 22;  // live low-pass, scale 0..1
constexpr ParameterId kMacroSpread = 23;  // stereo detune width 0..1
constexpr ParameterId kMacroRelease = 24; // 0..1 -> 0.005..3 s (live)
} // namespace pad_param

class PadsynthEngine final : public SynthEngine {
public:
    PadsynthEngine();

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
    static constexpr unsigned int kMaxVoices = 4;
    static constexpr unsigned int kTableLen = 2048;
    static constexpr unsigned int kHarmonics = 48;

    struct Voice {
        AdsrEnvelope env;
        float phase = 0.0f;
        float lpL = 0.0f, lpR = 0.0f; // per-channel low-pass state
        float baseFreq = 440.0f;
        float velocity = 0.0f;
    };

    EngineInfo info_;
    ParameterSet params_;
    AdaptiveVoiceGain voiceGain_;
    VoiceManager voices_{kMaxVoices};
    std::array<Voice, kMaxVoices> dspVoices_{};
    // Prepared spectral tables: [profile A, profile B].
    std::array<std::array<float, kTableLen>, 2> tables_{};
    std::vector<float> blockBuffer_;
    OnePoleSmoother smMorph_, smBright_, smSpread_, smRelease_;
    double sampleRate_ = 44100.0;
    float masterVolume_ = 0.8f;
    int pitchBend_ = 0;

    void buildTables(); // called at initialize and on seed/rolloff changes
    float readTable(const std::array<float, kTableLen>& tab, float phase) const;
    void startVoice(unsigned int slot, int note, float velocity);
};

} // namespace zero
