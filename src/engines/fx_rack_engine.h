// ZERO-OS — effects rack shared by every engine.
// Decorates any SynthEngine with a stereo chain (drive, bass, chorus, phaser,
// ping-pong delay, reverb) exposed as ordinary parameters with stable ids
// 101..109, so presets, TRACK3R LINK snapshots and the panel handle them like
// the engine's own. With every amount at 0 (the default) the rack is bypassed
// and the output is bit-identical to the bare engine; each unit costs CPU only
// while its amount is above 0.
#pragma once

#include "core/engine.h"
#include "dsp/fx.h"

#include <array>
#include <memory>
#include <vector>

namespace zero {

namespace fx_param {
constexpr ParameterId kFirst = 101;
constexpr ParameterId kDrive = 101;
constexpr ParameterId kBass = 102;
constexpr ParameterId kChorus = 103;
constexpr ParameterId kPhaser = 104;
constexpr ParameterId kDelayTime = 105;
constexpr ParameterId kDelayFeedback = 106;
constexpr ParameterId kDelayMix = 107;
constexpr ParameterId kReverbSize = 108;
constexpr ParameterId kReverbMix = 109;
constexpr ParameterId kLast = 109;
} // namespace fx_param

class FxRackEngine final : public SynthEngine {
public:
    explicit FxRackEngine(std::unique_ptr<SynthEngine> inner);

    bool initialize(double sampleRate, unsigned int maxBlockSize) override;
    void reset() override;
    void noteOn(int note, float velocity, std::uint32_t sampleOffset = 0) override {
        inner_->noteOn(note, velocity, sampleOffset);
    }
    void noteOff(int note, std::uint32_t sampleOffset = 0) override { inner_->noteOff(note, sampleOffset); }
    void handleEvent(const MidiEvent& event) override;
    void setParameter(ParameterId id, float normalizedValue) override;
    float getParameter(ParameterId id) const override;
    const std::vector<ParameterDescriptor>& parameterDescriptors() const override { return descriptors_; }
    const EngineInfo& info() const override { return inner_->info(); }
    void process(float* left, float* right, unsigned int frames) override;
    // While only an echo or reverb tail is audible the rack reports one voice.
    unsigned int activeVoiceCount() const override;

    SynthEngine& inner() { return *inner_; }

private:
    enum Unit { kDriveU, kBassU, kChorusU, kPhaserU, kDelayU, kReverbU, kUnits };
    static bool isFx(ParameterId id) { return id >= fx_param::kFirst && id <= fx_param::kLast; }
    bool bypassed() const;
    void clearFx();
    void control();

    std::unique_ptr<SynthEngine> inner_;
    std::vector<ParameterDescriptor> descriptors_;
    ParameterSet params_;
    std::vector<float> bufL_, bufR_;
    float amountTarget_[kUnits] = {}, amount_[kUnits] = {};
    bool on_[kUnits] = {};
    float delayTime_ = 0.35f, delayFb_ = 0.35f, revSize_ = 0.5f;
    float sr_ = 44100.0f;
    unsigned tick_ = 0;
    unsigned quiet_ = 0;
    bool tail_ = false;
    dsp::StereoChorus chorus_;
    dsp::Phaser phaser_;
    dsp::StereoDelay delay_;
    dsp::FdnReverb reverb_;
    dsp::OnePole bassL_, bassR_;
    dsp::DcBlocker driveDcL_, driveDcR_; // saturating an asymmetric wave shifts its mean
    float driveGain_ = 1.0f, driveComp_ = 1.0f, driveMix_ = 0.0f;
};

} // namespace zero
