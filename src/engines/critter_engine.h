// ZERO-OS — CRITTER: animal and monster simulator. Every key is a flock of up
// to six individuals; each has its own sound-producing organ and vocal tract
// (dsp/creature_voice.h), its own place in the stereo field and its own sense
// of timing. What they say comes from call gestures (critter_species.h): the
// engine picks phrases by mood, varies them and repeats them while the key is
// held.
//
// MODE  NATURAL  the call as in nature; C4 = the species' own pitch, other keys
//                transpose it. Held keys stretch the call up to one breath.
//       MELODY   the key is the sung pitch, in tune, for as long as it is held.
//       OWN OCT  MELODY moved by whole octaves into the species' own range.
//
// Velocity: arousal (louder, higher, rougher). Mod wheel: WHEEL, by default
// MOOD. Pressure: vibrato and an open mouth. Bend: BEND semitones.
#pragma once

#include "dsp/creature_voice.h"
#include "engines/critter_species.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

class CritterEngine final : public VaEngineBase {
public:
    enum Id : ParameterId {
        kSpecies = 1, kSize, kAge, kMood, kOrgan, kEffort, kVary,
        kMode = 10, kChatter, kTempo, kContour, kKeyOff, kVoices,
        kGlide = 16, kOnset, kRelease, kVibrato, kVibRate, kPluck = 25, kOctave, // 21..24 are the macros
        kRough = 30, kBreath, kTwin, kTwinInt, kTrill, kTrillRate,
        kMouth = 40, kMove, kFormant, kFocus,
        kFlock = 50, kSpread, kDetune, kLoose,
        kDistance = 60, kVelocity, kWheel, kBend, kVolume
    };
    CritterEngine();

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
    static constexpr unsigned kPolyphony = 8;
    static constexpr unsigned kMaxFlock = 6;
    static constexpr unsigned kPool = 20; // individuals over all voices
    static constexpr unsigned kSingers = 16; // the same in a melody, where nobody ever pauses
    enum Param : unsigned {
        pSpecies, pSize, pAge, pMood, pEffort, pVary, pOrgan, // in the order of the add() calls
        pMode, pChatter, pTempo, pContour, pKeyOff, pVoices,
        pGlide, pOnset, pRelease, pVibrato, pVibRate, pPluck, pOctave,
        pRough, pBreath, pTwin, pTwinInt, pTrill, pTrillRate,
        pMouth, pMove, pFormant, pFocus,
        pFlock, pSpread, pDetune, pLoose,
        pDistance, pVelocity, pWheel, pBend, pVolume
    };
    enum Mode { Natural, Melody, OwnOctave };
    enum KeyOff { Finish, Whole, Cut };
    enum class Stage : std::uint8_t { Idle, Wait, Sing };

    // Smooth curve through three points: a gesture never has corners.
    struct Curve {
        float mid = 0.5f, invA = 2.0f, invB = 2.0f;
        float a[4] = {}, b[4] = {};
        void set(float y0, float y1, float y2, float middle);
        float at(float t) const {
            if (t < mid) { const float u = t * invA; return a[0] + u * (a[1] + u * (a[2] + u * a[3])); }
            const float u = (t - mid) * invB;
            return b[0] + u * (b[1] + u * (b[2] + u * b[3]));
        }
    };

    struct Animal {
        dsp::CreatureVoice voice;
        dsp::NoiseGen rng;
        critter::Syllable syl{};
        Curve pitch, mouth;
        const critter::Phrase* phrase = nullptr;
        Stage stage = Stage::Idle;
        unsigned index = 0, repeats = 1;  // syllable, phrases left
        float t = 0.0f, step = 0.0f, wait = 0.0f, held = 0.0f;
        float holdPitch = 0.0f;           // the gesture's pitch at its hold point
        float callPitch = 0.0f, callTime = 1.0f, callLevel = 1.0f; // variation of this call
        float detune = 0.0f, scale = 1.0f; // this individual's pitch and size
        float drift = 0.0f, driftTarget = 0.0f, wobble = 0.0f; // slow random walks
        float sway = 0.0f, moodTarget = 0.0f;
        float amp = 0.0f;
        float panL = 0.7f, panR = 0.7f;
        std::uint32_t vib = 0, trill = 0;
        bool passed = false;              // the hold point is behind us
        bool due = true;                  // controlled by the next tick
        bool fresh = true;                // has not made a sound for this key yet
        bool pause = false;               // waiting between phrases, not inside one
    };
    struct Voice {
        std::array<Animal, kMaxFlock> flock;
        float note = 60.0f, target = 60.0f; // glides from note to target
        float velocity = 1.0f;
        float fade = 1.0f;                  // KEY OFF = CUT
        unsigned count = 1;
        bool opening = false, active = false, held = false;
    };

    float random(Animal& a) const { return a.rng.next(); }
    void startPhrase(Voice& v, Animal& a);
    void startSyllable(Animal& a);
    void endSyllable(Voice& v, Animal& a);
    void controlAnimal(Voice& v, Animal& a);
    static_assert(dsp::CreatureVoice::kBlock >= kTick && dsp::CreatureVoice::kFrame == 2 * kTick, "every second tick");
    float frameSeconds() const { return static_cast<float>(dsp::CreatureVoice::kFrame) * invSampleRate(); }
    bool melodic() const { return pi(pMode) != Natural; }
    void updateFlock();

    std::array<Voice, kPolyphony> voices_;
    const critter::Species* sp_ = &critter::kBestiary[0];
    float power_[critter::kSpeciesCount] = {}; // expected tract level, measured at start-up
    dsp::NoiseGen seeds_;
    bool killed_ = true;
    unsigned flock_ = 1;
    float lastNote_ = 60.0f;
    bool hasLast_ = false;

    // Shared control values of this tick.
    float mood_ = 0.4f, mouthMod_ = 0.0f, roughMod_ = 0.0f, trillMod_ = 0.0f, sizeMod_ = 0.0f;
    float size_ = 0.0f, timeScale_ = 1.0f, tractScale_ = 1.0f, pitchShift_ = 0.0f, glide_ = 1.0f, octave_ = 0.0f;
    float flockGain_ = 1.0f, ageRough_ = 0.0f, ageWobble_ = 0.0f, bendSemis_ = 0.0f;
    float airA_ = 1.0f, airGain_ = 1.0f, air_[2][2] = {};
    dsp::Ramp airCoef_;
};

} // namespace zero
