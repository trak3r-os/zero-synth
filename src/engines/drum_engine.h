// ZERO-OS — drum kit engine over the vendored DaisySP drums (MIT):
// analog bass drum (kick), analog snare, hi-hat. Note mapping: < 38 kick,
// 38..41 snare, >= 42 hat (44 open). 6 voices round-robin over the three
// drum types. Parameter ids base 0x40000; macros 21..24 alias TUNE, TONE,
// DECAY, ACCENT.
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"

#include "Drums/analogbassdrum.h"
#include "Drums/analogsnaredrum.h"
#include "Drums/hihat.h"

#include <memory>
#include <vector>

namespace zero {

namespace drum_param {
constexpr ParameterId kBase = 0x40000;
constexpr ParameterId kTune = kBase + 0;   // kick/snare base freq, 30..200 Hz
constexpr ParameterId kTone = kBase + 1;   // filter tone, 0..1
constexpr ParameterId kDecay = kBase + 2;  // decay, 0..1
constexpr ParameterId kAccent = kBase + 3; // strike accent, 0..1
constexpr ParameterId kHatFreq = kBase + 4;// hat brightness freq, 4..12 kHz
constexpr ParameterId kVolume = kBase + 5; // 0..1
constexpr ParameterId kMacroTune = 21;     // alias of TUNE
constexpr ParameterId kMacroTone = 22;     // alias of TONE
constexpr ParameterId kMacroDecay = 23;    // alias of DECAY
constexpr ParameterId kMacroAccent = 24;   // alias of ACCENT
} // namespace drum_param

class DrumEngine final : public SynthEngine {
public:
    DrumEngine();
    ~DrumEngine() override;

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
    enum class Drum { Kick = 0, Snare, Hat };
    struct Voice {
        Drum drum = Drum::Kick;
        int note = -1;
        float velocity = 0.0f;
        std::unique_ptr<daisysp::AnalogBassDrum> kick;
        std::unique_ptr<daisysp::AnalogSnareDrum> snare;
        std::unique_ptr<daisysp::HiHat<>> hat;
        bool pending = false;
        unsigned int quiet = 0;
    };

    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;
    std::vector<Voice> dspVoices_;
    std::vector<float> blockBuffer_;
    double sampleRate_ = 44100.0;
    float masterVolume_ = 0.8f;

    static Drum drumForNote(int note);
    void applyParamsTo(Voice& v);
    static ParameterId canonicalOf(ParameterId id);
};

} // namespace zero
