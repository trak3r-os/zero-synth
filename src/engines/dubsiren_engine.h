// ZERO-OS — DUB SIREN: the effects box of a sound system. Two sources play into
// one dub mix:
//   HORN   compressed-air trumpets (dsp/diaphragm_horn.h), one to five bells per
//          key: hand-held can, twin and quad car horns, truck, locomotive
//          chords, ship, fanfare horn;
//   SIREN  a timer-chip oscillator bent by a second one through a capacitor:
//          two-tone, wail, laser, stairs, alarm...
// Trigger patterns (short-short-short-long, stutter, skank, a tune) gate both.
// Then the rack: tape echo with throw and safe self-oscillation, spring tank
// with a lid to hit, resonant high-pass sweep, sub weight and amplifier drive.
//
// The key is the lowest bell of the horn and the lowest note of the siren
// sweep, in tune. Velocity: air pressure and level. Mod wheel: WHEEL parameter
// (default: ride the echo into self-oscillation). Pressure: more air, deeper
// sweep. An echo tail counts as one sounding voice.
#pragma once

#include "dsp/diaphragm_horn.h"
#include "dsp/dub_echo.h"
#include "dsp/ringer.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace dub_param {
constexpr ParameterId kSource = 1, kBalance = 2, kPlay = 3, kGlide = 4, kPattern = 5, kTempo = 6, kVelocity = 7, kSub = 8;
constexpr ParameterId kHorn = 10, kBells = 11, kDetune = 12, kPressure = 13, kScoop = 14, kBuzz = 15, kAir = 16, kBottle = 17;
constexpr ParameterId kWave = 30, kChip = 31, kInterval = 32, kShape = 33, kRate = 34, kDepth = 35, kCap = 36, kRush = 37;
constexpr ParameterId kTone = 40, kDecay = 41, kDrop = 42, kDrift = 43;
constexpr ParameterId kSend = 50, kThrow = 51, kTime = 52, kFeedback = 53, kEchoTone = 54, kLowCut = 55, kWow = 56, kHeads = 57;
constexpr ParameterId kSpring = 60, kSpringSize = 61, kDrip = 62, kSpringDecay = 63, kKick = 64;
constexpr ParameterId kHighPass = 70, kHpReso = 71, kWeight = 72, kDrive = 73, kWidth = 74, kWheel = 75, kVolume = 76;
} // namespace dub_param

class DubsirenEngine final : public VaEngineBase {
public:
    static constexpr unsigned kVoices = 4, kMaxBells = 5;
    static constexpr unsigned kBellBudget = 12; // bells sounding at once: what the board can blow
    enum class Horn : std::uint8_t { Can, Twin, Dancehall, Truck, Loco3, Loco5, Ship, Fanfare };
    enum class Shape : std::uint8_t { Square, Triangle, RampUp, RampDown, Wail, Zap, Rise, Stairs, Random, Alarm, Chase };

    DubsirenEngine();

    // Interval of bell `b` above the key in semitones, for a horn model.
    static float bellInterval(Horn horn, unsigned b);
    // Modulation oscillator, 0..1 for a phase of 0..1 (Random needs `held`).
    static float shapeValue(Shape shape, float phase, float held);

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    // The first free voice slot stands for the echo and spring tail.
    bool voiceActive(unsigned v) const override { return voices_[v].active || (v == kVoices - 1u && tail_); }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    enum Param : unsigned {
        pSource, pBalance, pPlay, pGlide, pPattern, pTempo, pVelocity, pSub,
        pHorn, pBells, pDetune, pPressure, pScoop, pBuzz, pAir, pBottle,
        pWave, pChip, pInterval, pShape, pRate, pDepth, pCap, pRush,
        pTone, pDecay, pDrop, pDrift,
        pSend, pThrow, pTime, pFeedback, pEchoTone, pLowCut, pWow, pHeads,
        pSpring, pSpringSize, pDrip, pSpringDecay, pKick,
        pHighPass, pHpReso, pWeight, pDrive, pWidth, pWheel, pVolume
    };
    enum class Wheel : std::uint8_t { Echo, Rate, HighPass, Pitch, Mayhem };

    struct Bell {
        dsp::DiaphragmHorn horn;
        float delay = 0.0f;  // seconds until this bell speaks
        float luck = 0.0f;   // tuning error of this note, -1..1
        float ratio = 1.0f, gain = 1.0f; // against the key
        bool running = false;
    };
    struct Voice {
        bool active = false, held = false, gate = false;
        bool horn = false, siren = false;
        bool started = false;      // ramps are valid
        float velocity = 1.0f;
        float note = 60.0f, glided = 60.0f;
        // trigger pattern
        unsigned step = 0;
        float stepTime = 0.0f;
        float stepSemis = 0.0f;
        bool done = false;         // the last step ended
        bool braked = false;       // released in the middle of the pattern
        float throwTime = 0.0f;    // seconds of the thrown part still to come
        bool thrown = false;
        // horn
        std::array<Bell, kMaxBells> bells;
        unsigned bellCount = 1;
        float supply = 0.0f, bottle = 1.0f, wobble = 0.0f;
        float nominal = 1.0f, hornGain = 0.0f; // of this note
        // siren
        float phase = 0.0f, random = 0.0f, cap = 0.0f, time = 0.0f, env = 0.0f, chance = 0.0f;
        std::uint32_t oscPhase = 0, osc2Phase = 0, subPhase = 0;
        std::uint32_t inc = 0, inc2 = 0, subInc = 0;
        std::int32_t dInc = 0, dInc2 = 0, dSubInc = 0;
        float rinc = 1.0f, rinc2 = 1.0f, subScale = 0.25f;
        std::uint32_t width = 0x80000000u;
        std::int32_t dWidth = 0;
        dsp::Ramp amp, sub, tone;
        float lp1 = 0.0f, lp2 = 0.0f, subEnv = 0.0f;
        dsp::Ramp dry, send;       // mixer channel
    };

    void openGate(Voice& voice);
    void runPattern(Voice& voice, float dt);
    unsigned limitVoices() const;
    void tuneBell(Voice& voice, unsigned b);
    float blowing(const Voice& voice) const;
    void controlHorn(Voice& voice, float semis);
    float controlSiren(Voice& voice, float dt); // returns the pitch offset in semitones
    void springBlock();

    std::array<Voice, kVoices> voices_;
    dsp::NoiseGen rng_;
    float chipDrift_ = 0.0f;
    float toneCoef_ = 0.5f, tonedHz_ = 0.0f, decayCoef_ = 0.9f;
    unsigned turn_ = 0; // slow housekeeping, one bell per tick
    bool panic_ = true, tail_ = false;
    bool springOn_ = false, springFed_ = false;
    float wheelEcho_ = 0.0f, wheelRate_ = 1.0f, wheelPitch_ = 0.0f, wheelHp_ = 0.0f;

    // Mixer buses of the current tick.
    float hornL_[kTick] = {}, hornR_[kTick] = {}, dry_[kTick] = {}, sendBus_[kTick] = {};
    dsp::Ringer flare_[2];
    int flareModel_ = -1;
    dsp::DubEcho echo_;
    dsp::DubEcho::Settings echoSet_;
    dsp::SpringTank spring_;
    float springIn_[kTick] = {}, springL_[kTick] = {}, springR_[kTick] = {};
    unsigned busPos_ = 0;
    dsp::Ramp springMix_, highPassMix_, weight_, drive_, driveComp_, width_;
    dsp::SvfFilter hp_[2];
    dsp::OnePole low_[2];
};

} // namespace zero
