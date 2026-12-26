// ZERO-OS — COMPLEX OSCILLATOR engine ("westcoast"), six voices.
// Two oscillators with audio-rate phase, amplitude and ring modulation and
// cross feedback, a wavefolder rendered at twice the sample rate, and a
// low-pass gate whose control follows a vactrol: it opens in about a
// millisecond and closes fast from the top and ever slower towards the end,
// which is what makes struck notes sound like wood and skin. A function
// generator (one-shot, held or cycling) moves fold, index and pitch.
// Macros (stable IDs 21..24): FOLD / RATIO / STRIKE / DECAY.
// Velocity drives level, modulation index and how far the gate opens.
#pragma once

#include "dsp/fm_ops.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace wc_param {
// Enum of 5. SINE, TRI and SAW were the only options once; they sit at 0, 2
// and 4 so that their stored values (0, 0.5, 1) still match.
constexpr ParameterId kWave = 1;
constexpr ParameterId kCutoff = 2;     // LPG base cutoff, Hz
constexpr ParameterId kVolume = 3;
constexpr ParameterId kLfoRate = 4;    // Hz
constexpr ParameterId kLfoDepth = 5;   // LFO -> fold drive
constexpr ParameterId kModIndex = 6;   // base PM index (velocity adds on top)
constexpr ParameterId kRing = 7;       // carrier -> amplitude -> ring modulation
constexpr ParameterId kSymmetry = 8;   // folder bias: even harmonics
constexpr ParameterId kFolder = 9;     // SINE, TRI, DEEP (two stages)
constexpr ParameterId kSub = 10;       // sine one octave down, before the folder
constexpr ParameterId kNoise = 11;
constexpr ParameterId kCross = 12;     // folder output -> modulator phase
constexpr ParameterId kModWave = 13;
constexpr ParameterId kModFine = 14;   // cents
constexpr ParameterId kResonance = 15;
constexpr ParameterId kGateMode = 16;  // BOTH, FILTER, VCA
constexpr ParameterId kSustain = 17;   // gate level while the key is held
constexpr ParameterId kRelease = 18;
constexpr ParameterId kDrift = 19;     // small per-strike differences
constexpr ParameterId kAttack = 20;    // gate opening time; the shortest is the bare vactrol
constexpr ParameterId kMacroFold = 21;   // wavefolder drive
constexpr ParameterId kMacroRatio = 22;  // modulator:carrier ratio
constexpr ParameterId kMacroStrike = 23; // LPG strike pulse amount
constexpr ParameterId kMacroDecay = 24;  // LPG decay time
constexpr ParameterId kFgRise = 25;
constexpr ParameterId kFgFall = 26;
constexpr ParameterId kFgMode = 27;    // ONCE, HOLD, CYCLE
constexpr ParameterId kFgFold = 28;
constexpr ParameterId kFgIndex = 29;
constexpr ParameterId kFgPitch = 30;   // semitones
constexpr ParameterId kMode = 31;      // POLY, MONO, LEGATO
constexpr ParameterId kGlide = 32;
constexpr ParameterId kWidth = 33;     // opposite folder bias left and right, voice pan
} // namespace wc_param

class WestCoastEngine final : public VaEngineBase {
public:
    WestCoastEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override { voices_[v].held = false; }
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].active; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kHistory = 10;          // decimator memory, 2x samples
    static constexpr unsigned kOver = 2 * kTick;      // 2x samples per tick
    enum class Fg : std::uint8_t { Idle, Rise, Hold, Fall };

    struct Voice {
        bool active = false, ending = false, held = false;
        bool fresh = false;  // started from silence, ramps not primed yet
        float velocity = 0.0f;
        float gate = 0.0f;   // vactrol state, 0 dark .. 1 fully lit
        bool lighting = false;
        dsp::DecayEnv strike;
        Fg fgStage = Fg::Idle;
        float fg = 0.0f;
        float driftPitch = 0.0f, driftTone = 1.0f; // new for every strike
        dsp::GlidePitch pitch;
        std::uint32_t carrier = 0, modulator = 0, sub = 0; // phases
        std::uint32_t carrierInc = 0, modulatorInc = 0;    // per 2x sample
        dsp::Ramp depth, ring, subLevel, fold, bias, spread, cross, noise, amp;
        float crossState = 0.0f;
        float history[2][kHistory] = {};
        dsp::DcBlocker dc[2];
        dsp::SvfFilter filter[2];
        float panL = 1.0f, panR = 1.0f;
        dsp::NoiseGen rng;
    };

    float runFunction(Voice& v) const;
    void renderOscillators(Voice& v, float* x, unsigned m);
    void foldAndDecimate(Voice& v, const float* x, unsigned side, dsp::Ramp fold, dsp::Ramp bias, float* out, unsigned n);
    float carrierWave(std::uint32_t phase, const dsp::PhaseInc& f) const;
    void carrierWave4(const std::uint32_t* phases, const dsp::PhaseInc& f, float* out) const;
    float foldOne(float x, float drive, float bias) const;

    std::array<Voice, 6> voices_{};
    unsigned wave_ = 0, modWave_ = 0, folder_ = 0, gateMode_ = 0;
    bool stereo_ = false;
    float glideCoef_ = 1.0f, strikeCoef_ = 0.0f;
    float fgUp_ = 1.0f, fgDown_ = 0.0f;
    float decayRate_ = 0.0f, releaseRate_ = 0.0f, attackCoef_ = 0.5f;
    float lfo_ = 0.0f, modFine_ = 1.0f;
    float lastNote_ = -1.0f;
    dsp::Lfo lfoGen_;

    // Dense parameter indexes, in definition order.
    unsigned waveP_, ratio_, fine_, modWaveP_, index_, ring_, cross_, sub_;
    unsigned fold_, folderP_, symmetry_, width_, lfoRate_, lfoDepth_;
    unsigned cutoff_, resonance_, gateModeP_, strike_, attack_, decay_, sustain_, release_, noise_;
    unsigned fgRise_, fgFall_, fgMode_, fgFold_, fgIndex_, fgPitch_;
    unsigned mode_, glide_, drift_, volume_;
};

} // namespace zero
