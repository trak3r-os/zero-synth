// ZERO-OS — SINE engine: additive sub / drawbar synthesizer, 8 voices.
// Eight phase-locked partials (sub octave to the 8th harmonic), a waveshaper
// that goes from pure through tube warmth or sine folding, a pitch-drop
// envelope, key click, second/third-harmonic percussion and breath noise. With
// everything at its default it is still one clean sine per note.
#pragma once

#include "dsp/fm_ops.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

// Parameter IDs (stable, independent of display names).
namespace sine_param {
constexpr ParameterId kAttack = 1;
constexpr ParameterId kDecay = 2;
constexpr ParameterId kSustain = 3;
constexpr ParameterId kRelease = 4;
constexpr ParameterId kVolume = 5;
constexpr ParameterId kPan = 6;
constexpr ParameterId kGlide = 7;
constexpr ParameterId kDetune = 8;
constexpr ParameterId kSub = 9;        // partial levels: 0.5x, 1.5x, 1x, 2x, 3x, 4x, 6x, 8x
constexpr ParameterId kFifth = 10;
constexpr ParameterId kFund = 11;
constexpr ParameterId kH2 = 12;
constexpr ParameterId kH3 = 13;
constexpr ParameterId kH4 = 14;
constexpr ParameterId kH6 = 15;
constexpr ParameterId kH8 = 16;
constexpr ParameterId kPerc = 17;
constexpr ParameterId kPercHarm = 18;
constexpr ParameterId kClick = 19;
constexpr ParameterId kMacro1 = 20;    // vibrato depth
constexpr ParameterId kMacro2 = 21;    // SHAPE
constexpr ParameterId kMacro3 = 22;    // COLOR
constexpr ParameterId kMacro4 = 23;    // DROP
constexpr ParameterId kMacro5 = 24;    // DECAY
// 25..27 were unassigned macros stored as 0.5 in every preset, so what they
// control now is bipolar and neutral at the centre.
constexpr ParameterId kMacro6 = 25;    // modulation envelope -> SHAPE
constexpr ParameterId kMacro7 = 26;    // level key tracking
constexpr ParameterId kMacro8 = 27;    // velocity -> SHAPE
constexpr ParameterId kShape = 28;
constexpr ParameterId kColor = 29;
constexpr ParameterId kDrop = 30;
constexpr ParameterId kModDecay = 31;
constexpr ParameterId kDropTime = 32;
constexpr ParameterId kWidth = 33;
constexpr ParameterId kAir = 34;
constexpr ParameterId kVibRate = 35;
constexpr ParameterId kTremolo = 36;
constexpr ParameterId kVelAmount = 37;
constexpr ParameterId kMode = 38;
} // namespace sine_param

class SineEngine final : public VaEngineBase {
public:
    SineEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override { voices_[v].env.noteOff(); }
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].active; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kPartials = 8;
    // Frequencies as multiples of half the note frequency: one 32-bit phase
    // at f/2 times these integers keeps every partial locked for free.
    static constexpr std::uint32_t kMult[kPartials] = {1, 3, 2, 4, 6, 8, 12, 16};

    struct Voice {
        bool active = false;
        bool ending = false;             // envelope finished, last ramp to zero pending
        bool fresh = false;              // started from silence, ramps not primed yet
        float note = 60.0f, velocity = 0.0f;
        std::uint32_t phase[2] = {0, 0}; // half-frequency master, left and right
        std::uint32_t inc[2] = {0, 0};
        dsp::GlidePitch pitch;
        dsp::AnalogEnv env;
        dsp::DecayEnv mod, drop, click;
        dsp::Ramp gain[kPartials];
        dsp::Ramp amp, drive, mix, bias, clickAmp, air;
        dsp::Ramp offset;                // static output of the biased saturator, removed
        bool asym = false;               // which shaper law this tick uses
        float clickLp = 0.0f;
        dsp::NoiseGen noise;
        dsp::SvfFilter airFilter;
    };
    void renderSide(Voice& voice, unsigned side, dsp::Ramp (&gain)[kPartials], float* out, unsigned n) const;

    std::array<Voice, 8> voices_{};
    std::array<float, kPartials> level_{};   // partial levels after COLOR, normalised
    float percLevel_ = 0.0f;
    unsigned percIndex_ = 4;
    float panL_ = 0.7071f, panR_ = 0.7071f;
    float glideCoef_ = 1.0f, modCoef_ = 0.0f, dropCoef_ = 0.0f, clickCoef_ = 0.0f;
    float vibrato_ = 0.0f, tremolo_ = 1.0f;
    float lastNote_ = -1.0f;                 // portamento starts from the last key
    bool stereo_ = false;
    bool envDirty_ = true;
    dsp::Lfo lfo_;

    // Dense parameter indexes, in definition order.
    unsigned attack_, decay_, sustain_, release_, velAmount_, mode_, glide_;
    unsigned sub_, fifth_, fund_, h2_, h3_, h4_, h6_, h8_;
    unsigned shape_, color_, shapeEnv_, velShape_, modDecay_, perc_, percHarm_;
    unsigned drop_, dropTime_, click_, air_, detune_, vibrato0_, vibRate_, tremoloP_;
    unsigned volume_, pan_, width_, keyLevel_;
};

} // namespace zero
