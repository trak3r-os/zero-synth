// ZERO-OS — LAYERED PCM engine: attack transients spliced onto looped waves.
// Every note plays two tones, A and B. A tone is a short one-shot transient
// (bell, pluck, bow, breath, brass lip...) plus a sustained loop, with its own
// tuning, envelope, resonant filter and place in the stereo field; tone B also
// has a key and a velocity range. RING replaces B by the product of both.
// All waves are original: loops are spectra turned into band-limited tables
// (one-cycle classics, multi-cycle ensembles, inharmonic bells, two rhythm
// loops), transients are modal / noise renders. Everything is generated at
// initialize(). 6 voices x 2 tones.
// Macros (stable IDs 21..24): BALANCE / BRIGHT / ATTACK / RELEASE.
#pragma once

#include "dsp/table_synth.h"
#include "engines/va_engine_base.h"

#include <array>
#include <vector>

namespace zero {

namespace pcm_param {
constexpr ParameterId kWaveA = 1;   // enum: 8 classic single-cycle loops
constexpr ParameterId kWaveB = 2;
constexpr ParameterId kBalance = 3; // tone A/B mix 0..1
constexpr ParameterId kCentsB = 4;  // tone B pitch offset, cents
constexpr ParameterId kKeyLoB = 5;  // tone B key range, MIDI notes
constexpr ParameterId kKeyHiB = 6;
constexpr ParameterId kVelLoB = 7;  // tone B velocity range 0..1 (soft fade)
constexpr ParameterId kVelHiB = 8;
constexpr ParameterId kBright = 9;  // Hz, both tone filters
constexpr ParameterId kAttack = 10; // s
constexpr ParameterId kDecay = 11;  // s
constexpr ParameterId kSustain = 12;
constexpr ParameterId kRelease = 13; // s
constexpr ParameterId kVolume = 14;
constexpr ParameterId kMacroBalance = 21;
constexpr ParameterId kMacroBright = 22;
constexpr ParameterId kMacroAttack = 23;
constexpr ParameterId kMacroRelease = 24;
constexpr ParameterId kLoopA = 30;   // enum: 0 = the classic TONE, else a large loop
constexpr ParameterId kLoopB = 31;
constexpr ParameterId kPitchA = 32;  // semitones
constexpr ParameterId kPitchB = 33;
constexpr ParameterId kFineA = 34;   // cents
constexpr ParameterId kHitA = 40;    // enum: transient, 0 = off
constexpr ParameterId kHitB = 41;
constexpr ParameterId kHitLevelA = 42;
constexpr ParameterId kHitLevelB = 43;
constexpr ParameterId kHitPitch = 44; // semitones, both transients
constexpr ParameterId kHitVel = 45;   // velocity to transient level
constexpr ParameterId kRing = 50;
constexpr ParameterId kWidth = 51;
constexpr ParameterId kGrit = 52;     // converter resolution and rate
constexpr ParameterId kReso = 60;
constexpr ParameterId kFilterEnv = 61;
constexpr ParameterId kFilterDecay = 62;
constexpr ParameterId kKeyTrack = 63;
constexpr ParameterId kVelFilter = 64;
constexpr ParameterId kAttackB = 70;  // multipliers on the shared envelope times
constexpr ParameterId kDecayB = 71;
constexpr ParameterId kSustainB = 72; // offset
constexpr ParameterId kReleaseB = 73;
constexpr ParameterId kLfoRate = 80;
constexpr ParameterId kVibrato = 81;
constexpr ParameterId kTremolo = 82;
constexpr ParameterId kLfoBalance = 83;
constexpr ParameterId kLfoFilter = 84;
constexpr ParameterId kGlide = 85;
} // namespace pcm_param

class LayeredPcmEngine final : public VaEngineBase {
public:
    LayeredPcmEngine();

private:
    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kClassics = 8;
    static constexpr unsigned kLoops = 22;
    static constexpr unsigned kHits = 15;
    static constexpr unsigned kHitLevels = 3; // 44.1 / 22.05 / 11.025 kHz renders

    // One-shot transient recorded at middle C.
    struct Hit {
        std::vector<std::int16_t> data;
        unsigned offset[kHitLevels] = {}, length[kHitLevels] = {};
        float gain = 0.0f;
        float track = 1.0f; // keyboard tracking: 1 for tuned, less for noises
    };
    struct Tone {
        dsp::AnalogEnv env;
        dsp::SvfFilter filter[2];
        std::uint32_t phase = 0, inc = 0;
        dsp::LoopReader read;
        bool wide = false;          // second reader half a loop away for the right side
        const Hit* hit = nullptr;   // playing transient
        unsigned hitLevel = 0;
        std::uint32_t hitPos = 0, hitInc = 0; // 16.16 samples of that level
        float hitAmp = 0.0f;
        float range = 1.0f;         // key / velocity window, latched at note-on
        dsp::Ramp gain[2];
    };
    struct Voice {
        Tone tone[2];
        float note = 60.0f, pitch = 60.0f, vel = 1.0f;
        float fenv = 0.0f, vibFade = 0.0f;
        dsp::Ramp gate; // chokes the transients after note-off
        float gateValue = 1.0f;
        bool released = false, fresh = true;
        dsp::NoiseGen rng;
    };

    std::array<Voice, kVoices> v_;
    std::array<dsp::LoopTable, kClassics + kLoops> loops_;
    std::array<Hit, kHits> hits_;
    dsp::Lfo lfo_;
    float lfoValue_ = 0.0f;
    float balance_[2] = {0.7f, 0.7f};
    float panL_[2] = {}, panR_[2] = {};
    // GRIT: resolution and sample-and-hold state of the output bus.
    float gritSteps_ = 0.0f, gritInv_ = 0.0f, gritMix_ = 0.0f, gritRate_ = 1.0f, gritPos_ = 0.0f, gritHold_[2] = {};

    unsigned waveA_, waveB_, balanceP_, centsB_, keyLo_, keyHi_, velLo_, velHi_, bright_, attack_, decay_, sustain_,
        release_, volume_, macroBright_, loopA_, loopB_, pitchA_, pitchB_, fineA_, hitA_, hitB_, hitLevelA_, hitLevelB_,
        hitPitch_, hitVel_, ring_, width_, grit_, reso_, filterEnv_, filterDecay_, keyTrack_, velFilter_, attackB_,
        decayB_, sustainB_, releaseB_, lfoRate_, vibrato_, tremolo_, lfoBalance_, lfoFilter_, glide_;

    void buildLoops();
    void buildHits();
    const dsp::LoopTable& loopOf(unsigned tone) const;
    void renderTone(Voice& v, Tone& t, float (*x)[kTick], unsigned n);

    bool onInitialize() override;
    void onReset() override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override;
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;
};

} // namespace zero
