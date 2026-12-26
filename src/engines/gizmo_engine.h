// ZERO-OS — GIZMO: a drawer full of electronic gadgets. Everything that beeps:
// robots, arcade machines, telephones, modems, emergency sirens, a Geiger
// counter, sonar, a shortwave receiver, Morse, theremins, stepper motors, a dot
// matrix printer and a toy with a crossed wire.
//
// Each gadget is a small program that runs at control rate and conducts very
// little hardware: two oscillators, a clocked noise source and four ringing
// resonators per voice. Programs are written from what the real things do
// (tone pairs, cadences, sweep rates, step rates...), see tests/test_dub.cpp.
// Improvised parts (robot phrases, printed text, radio stations...) come from
// a seeded generator: PHRASE = NEW never repeats itself, 1..32 always says the
// same thing on the same key.
//
// TUNING = KEY: the key is the lowest tone of the gadget (or the note its
// phrase comes to rest on), in tune. TUNING = REAL: real-world frequencies on
// every key. GADGET = KIT: one gadget per key from C2 up, like a drum kit.
//
// Mod wheel: WHEEL parameter (default EXCITE: faster and wilder). Velocity:
// level and mood. Pressure: vibrato. After note-off a gadget ends in character:
// the saucer takes off, the modem drops the carrier, the heart flatlines.
#pragma once

#include "dsp/ringer.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace gizmo_param {
constexpr ParameterId kGadget = 1, kPlay = 2, kPhrase = 3, kSpeed = 4, kComplex = 5, kChaos = 6, kLength = 7, kTuning = 8;
constexpr ParameterId kTune = 10, kGlide = 11, kVibrato = 12, kVibRate = 13, kScale = 14, kDouble = 15, kInterval = 16, kRange = 17;
constexpr ParameterId kWave = 30, kColor = 31, kAttack = 32, kRelease = 33, kVelocity = 34, kNoise = 35;
constexpr ParameterId kGlitch = 40, kBattery = 41, kRing = 42, kRingHz = 43, kBits = 44, kCrush = 45;
constexpr ParameterId kSpeaker = 50, kHonk = 51, kDrive = 52, kWidth = 53, kWheel = 54, kVolume = 55;
} // namespace gizmo_param

class GizmoEngine final : public VaEngineBase {
public:
    static constexpr unsigned kVoices = 6;
    enum class Gadget : std::uint8_t {
        Kit, Robot, Droid, Coin, Jump, Laser, Explode, PowerUp, GameOver, Keypad, DialTone, OldPhone, Ringer, Busy, NoService,
        Modem, Fax, Wail, Yelp, HiLo, Geiger, Sonar, Shortwave, Morse, Theremin, Saucer, Stepper, Printer, Bent, Alarm, Computer, Heart,
        Count
    };

    GizmoEngine();
    static const char* const* gadgetNames(); // Gadget::Count labels

protected:
    bool onInitialize() override;
    void onReset() override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].active; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    enum Param : unsigned {
        pGadget, pPlay, pPhrase, pSpeed, pComplex, pChaos, pLength, pTuning,
        pTune, pGlide, pVibrato, pVibRate, pScale, pDouble, pInterval, pRange,
        pWave, pColor, pAttack, pRelease, pVelocity, pNoise,
        pGlitch, pBattery, pRing, pRingHz, pBits, pCrush,
        pSpeaker, pHonk, pDrive, pWidth, pWheel, pVolume
    };
    enum class Wave : std::uint8_t { Sine, Triangle, Square, Pulse, Saw, Click };
    enum class Play : std::uint8_t { Hold, Once, Shot };

    static constexpr unsigned kRes = 4;

    // What a program wants to hear until the next tick.
    struct Frame {
        float hzA = 440.0f, hzB = 440.0f, ampA = 0.0f, ampB = 0.0f;
        float noise = 0.0f, noiseHz = 20000.0f, noiseCut = 16000.0f;
        float ring = 0.0f;       // A times B
        float hit = 0.0f;        // one click into the resonators, now
        float hiss = 0.0f;       // the same noise into the resonators
        bool body = false;       // resonators on
        Wave waveA = Wave::Sine, waveB = Wave::Sine;
        bool hard = false;       // gate without the 1 ms softening
    };
    struct Tone {
        std::uint32_t phase = 0, inc = 0;
        std::int32_t dInc = 0;
        float rinc = 1.0f, carry = 0.0f;
        dsp::Ramp amp;
        Wave wave = Wave::Sine;
    };
    struct Voice {
        bool active = false, held = false, finished = false, keyed = true, fresh = false;
        Gadget gadget = Gadget::Robot;
        dsp::NoiseGen rng;
        float velocity = 1.0f, note = 60.0f, glided = 60.0f, pan = 0.0f;
        // program state
        float clock = 0.0f;      // gadget seconds since the start (SPEED scales them)
        float release = -1.0f;   // gadget seconds since the release, < 0 = held
        float left = 0.0f, len = 1.0f; // current step
        int step = 0, count = 0, kind = 0, aux = 0;
        std::uint32_t bits = 0;
        float a = 0.0f, b = 0.0f, c = 0.0f, d = 0.0f, e = 0.0f;
        std::array<std::int8_t, 8> memo{};
        // glitch
        float glitch = 0.0f, glitchSemis = 0.0f;
        int glitchKind = 0;
        // sound
        Frame f;
        Tone toneA, toneB, toneC;
        dsp::Ramp noise, ring, hiss, env;
        float envLevel = 0.0f, held01 = 0.0f, noiseLp = 0.0f, hit = 0.0f;
        std::uint32_t noisePhase = 0, noiseInc = 0;
        float noiseCoef = 1.0f, tone = 0.0f;
        dsp::Ramp color;         // low-pass coefficient
        dsp::NoiseGen air;       // audio noise, apart from the dice of the program
        std::array<dsp::Ringer, kRes> res;
    };
    // Conditions of the current tick, shared by all programs.
    struct Now {
        float dt;     // gadget seconds in this tick
        float cx, chaos;
        float hz;     // key, with every pitch control
        float ratio;  // same without the key, for TUNING = REAL
    };

    float rnd(Voice& v) { return 0.5f + 0.5f * v.rng.next(); }                   // 0..1
    int dice(Voice& v, int n) { return static_cast<int>(rnd(v) * 0.9999f * static_cast<float>(n)); }
    float inScale(int degree) const;                                              // semitones
    float real(const Voice& v, const Now& now, float hz, float lowest) const;     // see TUNING
    bool sounding(const Voice& v) const;                                          // key (or shot) still on
    bool repeat(Voice& v);                                                        // a gesture ended: another one?
    void begin(Voice& v, float seconds) { v.len = seconds; v.left += seconds; if (v.left < 0.0f) v.left = 0.0f; }
    void program(Voice& v, const Now& now);
    void robot(Voice& v, const Now& now);
    void droid(Voice& v, const Now& now);
    void arcade(Voice& v, const Now& now);
    void telephone(Voice& v, const Now& now);
    void modem(Voice& v, const Now& now);
    void siren(Voice& v, const Now& now);
    void instruments(Voice& v, const Now& now);
    void shortwave(Voice& v, const Now& now);
    void morse(Voice& v, const Now& now);
    void motors(Voice& v, const Now& now);
    void circuits(Voice& v, const Now& now);
    static void addTone(Tone& t, float* out, unsigned n);
    static int clampi(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }

    std::array<Voice, kVoices> voices_;
    dsp::NoiseGen rng_;
    bool panic_ = true;
    float lfoPhase_ = 0.0f, vibrato_ = 0.0f, lastPitch_ = 60.0f;
    float speed_ = 1.0f, chaos_ = 0.0f, bendSemis_ = 0.0f, sag_ = 0.0f, brownOut_ = 1.0f, brownTarget_ = 1.0f;

    // speaker
    std::uint32_t ringPhase_ = 0, crushPhase_ = 0;
    dsp::Ramp ringMix_, drive_, honk_;
    std::uint32_t ringInc_ = 0;
    float driveComp_ = 1.0f, glitch_ = 0.0f;
    bool crushOn_ = false;
    float heldL_ = 0.0f, heldR_ = 0.0f, steps_ = 1024.0f, invSteps_ = 1.0f / 1024.0f;
    std::uint32_t crushInc_ = 0;
    dsp::SvfFilter boxHp_[2], boxLp_[2], boxPeak_[2];
};

} // namespace zero
