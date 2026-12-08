// ZERO-OS — Plaits-model engine over the vendored MIT DSP
// (third_party/plaits: Mutable Instruments Plaits string/modal/particle
// engines at 44.1 kHz). The upstream Voice wrapper (16 engines + full
// resources) is not used; this original adapter drives the model engines
// directly through Engine::Render(EngineParameters, ...) with a 12-sample
// block buffered inside. 6 voices, 44.1 kHz. Parameter ids base 0x30000.
// Macros 21..24 alias TIMBRE, MORPH, HARMONICS, DECAY.
#pragma once

#include "core/engine.h"
#include "core/voice_manager.h"
#include "dsp/envelope.h"

#include <memory>
#include <vector>

namespace plaits { class Engine; }

// plaits::Engine's destructor is non-virtual upstream (they never delete
// through the base), so we hold the concrete type and delete via it.
namespace zero::detail {
struct PlaitsEngineHolder {
    plaits::Engine* ptr = nullptr;
    int which = 0; // 0 string, 1 modal, 2 particle
    PlaitsEngineHolder() = default;
    PlaitsEngineHolder(const PlaitsEngineHolder&) = delete;
    PlaitsEngineHolder& operator=(const PlaitsEngineHolder&) = delete;
    PlaitsEngineHolder(PlaitsEngineHolder&& o) noexcept : ptr(o.ptr), which(o.which) { o.ptr = nullptr; }
    PlaitsEngineHolder& operator=(PlaitsEngineHolder&& o) noexcept {
        if (this != &o) { destroy(); ptr = o.ptr; which = o.which; o.ptr = nullptr; }
        return *this;
    }
    ~PlaitsEngineHolder() { destroy(); }
    void destroy();
};
} // namespace zero::detail

namespace zero {

namespace plaits_param {
constexpr ParameterId kBase = 0x30000;
constexpr ParameterId kModel = kBase + 0;      // enum: 0 STRING, 1 MODAL, 2 PARTICLE
constexpr ParameterId kHarmonics = kBase + 1;  // 0..1
constexpr ParameterId kTimbre = kBase + 2;     // 0..1
constexpr ParameterId kMorph = kBase + 3;      // 0..1
constexpr ParameterId kDecay = kBase + 4;      // 0..1 envelope decay (sustained models)
constexpr ParameterId kVolume = kBase + 5;     // 0..1
constexpr ParameterId kMacroTimbre = 21;       // alias of TIMBRE
constexpr ParameterId kMacroMorph = 22;        // alias of MORPH
constexpr ParameterId kMacroHarmonics = 23;    // alias of HARMONICS
constexpr ParameterId kMacroDecay = 24;        // alias of DECAY
} // namespace plaits_param

class PlaitsEngine final : public SynthEngine {
public:
    PlaitsEngine();
    ~PlaitsEngine() override;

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
    struct Voice {
        detail::PlaitsEngineHolder engine;
        std::vector<std::uint8_t> arena; // BufferAllocator backing store
        AdsrEnvelope env;                // for sustained models (particle)
        int note = -1;
        float velocity = 0.0f;
        bool pendingTrig = false;
        unsigned int quiet = 0;
    };

    EngineInfo info_;
    ParameterSet params_;
    VoiceManager voices_;
    std::vector<Voice> dspVoices_;
    std::vector<float> blockBuffer_;
    std::vector<float> acc_;
    std::size_t accFill_ = 0; // samples of acc_ already delivered
    std::vector<float> tmpOut_, tmpAux_;
    int model_ = 0;
    float masterVolume_ = 0.8f;
    int pitchBend_ = 0;

    void rebuildEngines();
    void renderQuantum();
    static ParameterId canonicalOf(ParameterId id);
};

} // namespace zero
