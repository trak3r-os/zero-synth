// ZERO-OS — physical-modeling engine over the vendored MIT DSP
// (third_party/phys-dsp/phys_dsp.c: DaisySP resonator/string, fixed-point
// port) through the original bridge src/engines/physical/phys_bridge.c.
// Three models (MODAL bar/tine, MEMB membrane, STRING), 6 voices, 44.1 kHz,
// 32-sample blocks buffered in the bridge. Stable parameter ids at base
// 0x20000. Macros 21..24 alias BRIGHTNESS, DECAY, STRUCTURE, ACCENT.
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "engines/physical/phys_bridge.h"

#include <vector>

namespace zero {

namespace phys_param {
constexpr ParameterId kBase = 0x20000;
constexpr ParameterId kModel = kBase + 0;      // enum: 0 MODAL, 1 MEMB, 2 STRING
constexpr ParameterId kStructure = kBase + 1;  // 0..1
constexpr ParameterId kBrightness = kBase + 2; // 0..1
constexpr ParameterId kDecay = kBase + 3;      // 0..1 (damping)
constexpr ParameterId kAccent = kBase + 4;     // 0..1 (strike)
constexpr ParameterId kPosition = kBase + 5;   // 0..1 strike/pluck position
constexpr ParameterId kBow = kBase + 6;        // 0..1 sustain level
constexpr ParameterId kHarm = kBase + 7;       // 0..1 MEMB head blend
constexpr ParameterId kVolume = kBase + 8;     // 0..1
constexpr ParameterId kMacroBrightness = 21;   // alias of BRIGHTNESS
constexpr ParameterId kMacroDecay = 22;        // alias of DECAY
constexpr ParameterId kMacroStructure = 23;    // alias of STRUCTURE
constexpr ParameterId kMacroAccent = 24;       // alias of ACCENT
} // namespace phys_param

class PhysicalEngine final : public SynthEngine {
public:
    PhysicalEngine();
    ~PhysicalEngine() override;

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
    unsigned int activeVoiceCount() const override;

private:
    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;
    phys_inst_t* inst_ = nullptr;
    std::vector<int32_t> intBuf_;
    std::vector<float> blockBuffer_;
    float masterVolume_ = 0.8f;
    int pitchBend_ = 0;

    void applyParam(ParameterId id);
    static ParameterId canonicalOf(ParameterId id);
};

} // namespace zero
