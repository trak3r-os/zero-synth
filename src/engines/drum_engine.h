// ZERO-OS — DRUM: a compact three-piece analog kit (kick, snare, hats) with six
// global knobs. Note map: below 38 kick, 38..41 snare, 42 and above hats, of
// which 44 and 46 are open; a closed hat chokes an open one. One-shots, six
// voices, velocity-sensitive. Parameter ids base 0x40000; macros 21..24 alias
// TUNE, TONE, DECAY and ACCENT.
//
// Uses the project's own percussion voice (dsp/drum_voice.h). Up to 0.1.0 this
// engine ran the vendored DaisySP drums, whose per-sample powf() calls cost
// 93 % of a Pi Zero.
#pragma once

#include "core/engine.h"
#include "dsp/drum_voice.h"

#include <array>
#include <vector>

namespace zero {

namespace drum_param {
constexpr ParameterId kBase = 0x40000;
constexpr ParameterId kTune = kBase + 0;   // kick base freq, 30..200 Hz (the snare follows)
constexpr ParameterId kTone = kBase + 1;   // beater, snare wires and hat colour, 0..1
constexpr ParameterId kDecay = kBase + 2;  // decay, 0..1
constexpr ParameterId kAccent = kBase + 3; // strike force: pitch sweep, beater, drive, 0..1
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

    bool initialize(double sampleRate, unsigned int maxBlockSize) override;
    void reset() override;
    void noteOn(int note, float velocity, std::uint32_t sampleOffset = 0) override;
    void noteOff(int, std::uint32_t = 0) override {} // one-shots
    void handleEvent(const MidiEvent& event) override;
    void setParameter(ParameterId id, float normalizedValue) override;
    float getParameter(ParameterId id) const override;
    const std::vector<ParameterDescriptor>& parameterDescriptors() const override {
        return params_.descriptors();
    }
    const EngineInfo& info() const override { return info_; }
    void process(float* left, float* right, unsigned int frames) override;
    unsigned int activeVoiceCount() const override;

private:
    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kTick = dsp::DrumVoice::kTick;
    enum class Drum : std::uint8_t { Kick, Snare, HatClosed, HatOpen };
    struct Voice {
        dsp::DrumVoice dsp;
        Drum drum = Drum::Kick;
        int note = -1;
        float gain = 1.0f, tuneSt = 0.0f; // tuneSt: TUNE when the hit was struck, in semitones
        std::uint32_t age = 0;
    };

    static Drum drumForNote(int note);
    static ParameterId canonicalOf(ParameterId id);
    dsp::DrumPatch patchFor(Drum drum, float velocity) const;
    unsigned allocate(int note) const;
    void controlVoice(Voice& v);
    void controlTick();

    EngineInfo info_;
    ParameterSet params_;
    std::array<Voice, kVoices> voices_;
    dsp::DcBlocker dc_[2];
    float tune_ = 55.0f, tone_ = 0.5f, decay_ = 0.5f, accent_ = 0.7f, hatHz_ = 8000.0f;
    float volume_ = 0.8f, volumeTarget_ = 0.8f, volumeCoef_ = 0.05f;
    float tuneSt_ = 0.0f;                              // TUNE as semitones from 55 Hz
    float bendTarget_ = 0.0f, bend_ = 0.0f, stretch_ = 1.0f; // pitch bend (semitones), mod wheel (decay factor)
    std::uint32_t age_ = 0;
    unsigned tickPos_ = 0;
    unsigned quiet_ = 0;
};

} // namespace zero
