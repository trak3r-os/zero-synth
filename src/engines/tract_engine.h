// ZERO-OS — TRACT: a singing, speaking, growling human vocal tract.
//
// Every key owns a pair of vocal folds (or four, slightly apart, in the choir)
// and a throat, mouth and nose simulated as a waveguide (dsp/vocal_tract.h).
//   folds     derivative of the glottal flow with a band-limited closure; open
//             quotient and spectral tilt follow TENSION and effort; breath,
//             jitter, vocal fry, growl and the octave-down false folds of
//             throat singing act cycle by cycle
//   tract     vowels are shapes; TONGUE, HEIGHT and LIPS bend them, MORPH moves
//             between two of them by hand, envelope, LFO or wheel
//   speech    a consonant can open the note and another close it: the tongue or
//             lips really shut the tube, turbulence comes from the gap
//   phrases   programs that hand each new note its own syllable, among them the
//             name of the note itself
//   beatbox   the twelve keys of an octave become mouth drums
//
// Velocity: effort (level, brightness). Mod wheel: selectable. Channel
// pressure: effort and vibrato. Note off: closing consonant or a short sigh.
#pragma once

#include "dsp/vocal_tract.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace tract_param {
constexpr ParameterId kMode = 1, kSize = 2, kKeySize = 3, kPhrase = 4, kPlay = 5, kGlide = 6, kOctave = 7, kScoop = 8;
constexpr ParameterId kTension = 10, kBreath = 11, kFry = 12, kGrowl = 13, kRough = 14, kSubtone = 15, kOvertone = 16,
                      kHarmonic = 17;
constexpr ParameterId kVowel1 = 30, kVowel2 = 31, kMorph = 32, kTongue = 33, kHeight = 34, kLips = 35, kNasal = 36, kRing = 37;
constexpr ParameterId kEnvAmount = 40, kEnvTime = 41, kLfoAmount = 42, kLfoRate = 43, kLfoShape = 44, kWheel = 45;
constexpr ParameterId kOnset = 50, kEnding = 51, kConsTime = 52, kConsLevel = 53;
constexpr ParameterId kVibrato = 60, kVibRate = 61, kVibDelay = 62, kEnsemble = 63;
constexpr ParameterId kAttack = 70, kDecay = 71, kSustain = 72, kRelease = 73, kVelocity = 74, kWidth = 75, kVolume = 76;
} // namespace tract_param

class TractEngine final : public VaEngineBase {
public:
    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kFolds = 4;
    enum class Mode { Solo, Duet, Choir, Robot, Beatbox };
    enum class Wheel { Morph, Vibrato, Growl, Tongue, Overtone };
    // Shared by ONSET and ENDING.
    enum class Sound : std::uint8_t { None, H, M, N, L, R, RR, W, Y, B, D, G, P, T, K, CH, S, SH, F, V, Z, Count };

    TractEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].active; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    struct Folds { // one pair of vocal folds
        std::uint32_t phase = 0, inc = 0;
        float stretch = 1.0f;   // length of this cycle, from jitter and fry
        float level = 1.0f;     // strength of this cycle: shimmer, fry, growl
        float tilt = 0.0f;      // spectral tilt filter
        float drift = 0.0f, driftTarget = 0.0f;
        unsigned count = 0;
        dsp::NoiseGen rng;      // its own, so that the folds never swap their luck
    };
    struct Orders { // what the tongue was told last
        float morph = -1.0f, front = 0.0f, high = 0.0f, blend = 0.0f;
        dsp::Vowel from = {}, to = {};
        int borrowed = -1;
        bool operator==(const Orders& b) const {
            return morph == b.morph && front == b.front && high == b.high && blend == b.blend && from == b.from && to == b.to &&
                   borrowed == b.borrowed;
        }
    };
    struct Syllable { Sound onset; dsp::Vowel from, to; Sound ending; };
    struct Voice {
        dsp::VocalTract tract[2];
        Folds folds[kFolds];
        dsp::AnalogEnv env;
        dsp::Lfo vibrato, lfo;
        dsp::NoiseGen rng;
        dsp::SvfFilter whistle, tip; // overtone singing: two cavities on one harmonic
        bool active = false, held = false, closing = false, fresh = false, spoken = false;
        bool jetOn = false, chestOn = false, whistleOn = false;
        float note = 60.0f, targetNote = 60.0f;
        float effort = 0.7f, age = 0.0f, closingAge = 0.0f, morphEnv = 0.0f;
        float rumble = 0.0f, rough = 0.0f, harmonic = 8.0f, sizeSpread = 0.0f, scoop = 0.0f;
        Sound onset = Sound::None, ending = Sound::None;
        dsp::Vowel vowel[2] = {};
        float shape[dsp::kTractGrid] = {};       // where the tongue is (log2 areas)
        Orders orders;
        bool settled = false;
        dsp::VocalTract::Pose posed;              // what the tract was last told
        unsigned still = 0, drum = 0;
        float sample = 0.0f;                      // robot: time to the next articulation step
        // ramps
        dsp::Ramp voicing, breath, hiss, level, whistleMix, chest, panL, panR;
        std::uint32_t chestPhase = 0;
        float needle = 1.0f;                      // gain of the overtone
        float openQuotient = 0.6f, tiltCoef = 0.3f, glottis = 0.88f;
        float loudness = 0.0f, heard = 0.0f, meant = 0.0f, fader = 1.0f; // of the finished voice
        float popLevel = 0.0f, pan[2] = {1.0f, 1.0f};
    };
    struct Speech { float gap, velum, voice, hiss, aspiration, blend, lips, place; int shape; bool active; };

    unsigned affordableVoices() const;
    void nextSyllable(Voice& o, int note);
    Speech articulate(Voice& o) const;
    void newCycle(Folds& f);
    bool moveTongue(Voice& o, float morph, float front, float high, int borrowed, float blend, bool jump);
    void drumControl(Voice& o, Speech& s, float& hz, float& level);

    std::array<Voice, kVoices> voices_{};
    float tongue_[dsp::kTractGrid] = {}, jaw_[dsp::kTractGrid] = {}; // what TONGUE and HEIGHT do to a shape
    unsigned foldsPerTract_ = 1, tracts_ = 1;
    bool robot_ = false;
    float growlWheel_ = 0.0f;
    unsigned step_ = 0;        // position in the phrase
    float lastNote_ = 60.0f;
    bool cold_ = true;
    dsp::NoiseGen dice_, air_;
    float soft_[kTick] = {}, sharp_[kTick] = {}; // noise of this tick: breath, jet
    float breathZ_ = 0.0f, jetZ_ = 0.0f, lastJet_ = 0.0f;
    unsigned ticks_ = 0, at_ = 0;
};

} // namespace zero
