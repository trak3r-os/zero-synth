// ZERO-OS — base class for the virtual-analog engine family.
// Owns everything that is not sound design: descriptors and parameter
// smoothing, MIDI, voice allocation / stealing / sustain, mono and legato note
// priority, the control-rate clock, DC blocking and the output limiter. A
// derived engine only starts, controls and renders voices.
//
// Timing model: controls run every kTick samples on an absolute sample clock,
// so the output does not depend on the host block size. voiceControl() sets
// per-sample ramps that reach their target in kTick samples; voiceRender() is
// then called with n <= kTick and must only use those ramps.
//
// Real-time rules: nothing here allocates after initialize(); derived hooks
// must not allocate, lock, log or call libm per sample.
#pragma once

#include "core/engine.h"
#include "core/parameter.h"
#include "dsp/analog_env.h"
#include "dsp/fast_math.h"
#include "dsp/va_filter.h"
#include "dsp/va_osc.h"

#include <array>
#include <vector>

namespace zero {

enum class VoiceMode : std::uint8_t { Poly, Mono, Legato };

class VaEngineBase : public SynthEngine {
public:
    static constexpr unsigned kTick = 16;      // control interval in samples
    static constexpr float kInvTick = 1.0f / 16.0f;
    static constexpr unsigned kMaxVoiceSlots = 16;

    bool initialize(double sampleRate, unsigned int maxBlockSize) final;
    void reset() final;
    void noteOn(int note, float velocity, std::uint32_t sampleOffset = 0) final;
    void noteOff(int note, std::uint32_t sampleOffset = 0) final;
    void handleEvent(const MidiEvent& event) final;
    void setParameter(ParameterId id, float normalizedValue) final;
    float getParameter(ParameterId id) const final { return params_.getNormalized(id); }
    const std::vector<ParameterDescriptor>& parameterDescriptors() const final { return params_.descriptors(); }
    const EngineInfo& info() const final { return info_; }
    void process(float* left, float* right, unsigned int frames) final;
    unsigned int activeVoiceCount() const final;

protected:
    VaEngineBase(const char* id, const char* name, EngineCategory category, unsigned maxVoices);

    // --- parameters (constructor only) -------------------------------------
    // section() names the panel page of the parameters added after it.
    void section(const char* group) { group_ = group; }
    // Each call returns the parameter's dense index for p()/pi(). Continuous
    // parameters are smoothed (~8 ms) at control rate; p() is in real units.
    unsigned add(ParameterId id, const char* name, float min, float max, float def, const char* unit = "");
    // Exponential mapping (times, frequencies): min must be > 0.
    unsigned addExp(ParameterId id, const char* name, float min, float max, float def, const char* unit = "");
    unsigned addEnum(ParameterId id, const char* name, std::vector<std::string> options, unsigned def);
    // Macro (id 21..24): a second handle on an existing parameter. Both ids
    // read and write the same value, so presets, CC and panel always agree.
    void aliasMacro(ParameterId macroId, const char* name, ParameterId target);

    float p(unsigned index) const { return smooth_[index]; }              // smoothed real value
    float target(unsigned index) const { return target_[index]; }         // unsmoothed real value
    int pi(unsigned index) const { return static_cast<int>(target_[index] + 0.5f); } // enum index

    // --- engine hooks -------------------------------------------------------
    virtual bool onInitialize() { return true; }             // allocate here
    virtual void onReset() {}
    virtual void onParameter(unsigned /*index*/) {}          // a value changed
    virtual void onControl() {}                              // every kTick samples, before the voices
    virtual void voiceStart(unsigned v, int note, float velocity, bool legato) = 0;
    virtual void voiceRelease(unsigned v) = 0;
    virtual void voiceKill(unsigned v) = 0;                  // immediate silence
    virtual bool voiceActive(unsigned v) const = 0;
    virtual void voiceControl(unsigned v) = 0;               // set ramps for the next kTick samples
    virtual void voiceRender(unsigned v, float* l, float* r, unsigned n) = 0; // adds into l/r, n <= kTick
    // Engine-specific bus processing (ensemble, drive...). Runs while any
    // voice sounds and until its own output has decayed.
    virtual void onBus(float* /*l*/, float* /*r*/, unsigned /*n*/) {}

    // --- shared state for the hooks ----------------------------------------
    void setVoiceMode(VoiceMode m);
    void setVoiceLimit(unsigned n);       // <= maxVoices, e.g. unison modes
    void setOutputGain(float g) { outGain_ = g; }
    float sampleRate() const { return sr_; }
    float invSampleRate() const { return invSr_; }
    float tickSeconds() const { return static_cast<float>(kTick) * invSr_; }
    float bend() const { return bend_; }          // semitones (+-2), smoothed
    float modWheel() const { return modWheel_; }  // 0..1, smoothed
    float pressure() const { return pressure_; }  // 0..1, smoothed
    unsigned voiceCount() const { return info_.maxVoices; }

    EngineInfo info_;

private:
    void settle();
    void startSlot(unsigned v, int note, float velocity, bool legato);
    void controlTick();
    void monoNoteOn(int note, float velocity);
    void monoNoteOff(int note);
    void pedal(bool down);
    bool anyVoiceActive() const;
    void writeParameter(ParameterId id, float normalized);

    struct Alias { ParameterId macro; ParameterId target; };
    struct Slot {
        int note = -1;
        bool used = false;      // allocated: held, pedalled or releasing
        bool held = false;      // key down
        bool pedalled = false;  // key up, kept by the sustain pedal
        std::uint32_t age = 0;
    };
    unsigned allocate(int note);

    ParameterSet params_;
    std::string group_;
    std::vector<float> target_, smooth_;
    std::vector<bool> smoothed_;
    std::vector<int> dense_; // descriptor position -> index in target_/smooth_, -1 for a macro
    std::vector<Alias> aliases_;
    std::array<Slot, kMaxVoiceSlots> slots_{};
    std::uint32_t ageCounter_ = 0;
    bool sustain_ = false;
    VoiceMode mode_ = VoiceMode::Poly;
    unsigned voiceLimit_ = 1;

    static constexpr unsigned kStack = 16;
    std::array<int, kStack> stack_{};
    std::array<float, kStack> stackVel_{};
    unsigned stackSize_ = 0;

    float sr_ = 44100.0f, invSr_ = 1.0f / 44100.0f, paramCoef_ = 0.05f;
    unsigned tickPos_ = 0;
    float bendTarget_ = 0.0f, bend_ = 0.0f;
    float modTarget_ = 0.0f, modWheel_ = 0.0f;
    float pressTarget_ = 0.0f, pressure_ = 0.0f;
    float outGain_ = 1.0f;
    dsp::DcBlocker dc_[2];
    unsigned quiet_ = 0;      // samples of silence on the bus since the last voice ended
    bool busActive_ = false;
};

} // namespace zero
