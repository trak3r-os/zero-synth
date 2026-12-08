// ZERO-OS — SynthEngine adapter over the vendored Felucca-Engines cores
// (ANALOG / PHASE / LOFI / TRIO / NOISE / WHEEL, MIT). One C++ engine class,
// registered once per core under its stable id ("analog", "phase", "lofi",
// "trio", "noise", "wheel"). Fixed-point DSP at 44.1 kHz, 8 voices,
// 32-frame render quantum buffered inside the C bridge. Parameter IDs:
// 1..8 = the engine's EDIT params E0..E7, 9 ATK, 10 DEC, 11 SUS, 12 REL,
// 13 FTYPE (analog filter type), 14 VOLUME. Macros 21..24 map to four EDIT
// params per engine (see felucca_port_engine.cpp). Macro ids and their EDIT
// targets are aliases of one canonical value: every write (CC, panel,
// preset, renderer) updates both ids, and reads of either return the same
// normalized value. A v1 preset containing both ids of a pair resolves the
// conflict in favor of the EDIT target (loadPresetIntoEngine applies ids in
// descending order, so the lower, canonical id wins), preserving the audible
// values of the shipped patches.
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "engines/felucca/felucca_bridge.h"

#include <vector>

namespace zero {


class FeluccaPortEngine final : public SynthEngine {
public:
    // engineIndex: FE_ENGINE_* (0..5); id/name set accordingly.
    FeluccaPortEngine(int engineIndex, const char* id, const char* displayName);
    ~FeluccaPortEngine() override;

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
    fe_inst_t* inst_ = nullptr;
    int engineIndex_;
    int pitchBend_ = 0; // -8192..8191
    float masterVolume_ = 0.8f;
    std::vector<int32_t> intBuf_;
    std::vector<float> blockBuffer_;
    double sampleRate_ = 44100.0;

    void applyParam(ParameterId id);
};

} // namespace zero
