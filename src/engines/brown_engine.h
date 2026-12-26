// ZERO-OS — BROWN TROMBONE: a wind instrument the body plays by itself.
//
// Signal path, one block per physical part:
//   reservoir   a limited volume of air whose pressure falls as it escapes
//   canal       small volume in front of the valve; with a slow supply it
//               empties and refills, which is the sputter
//   valve       two elastic flaps, self-oscillating (dsp/flap_valve.h). The key
//               sets their tension; a tuning loop listens to every opening and
//               corrects it, as a brass player's ear does, so it plays in tune
//   leak        turbulent hiss from the gap and from air that never closes
//   juice       a film that makes the flaps stick, and bubbles that ring at
//               their own size
//   tube        optional slide-brass bore with wave steepening
//   cheeks      a soft, damped cavity in front of it all
//   seat        what it is played on (dsp/seat_room.h)
//
// Velocity: pressure. Mod wheel: squeeze. Channel pressure: push harder, with
// slide vibrato. Note off: the valve clenches.
#pragma once

#include "dsp/flap_valve.h"
#include "dsp/seat_room.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace brown_param {
constexpr ParameterId kPressure = 1, kLength = 2, kTrigger = 3, kPush = 4, kSputter = 5, kSag = 6, kFinale = 7, kVelocity = 8;
constexpr ParameterId kTightness = 10, kFlap = 11, kSqueeze = 12, kSqueezePitch = 13, kDamping = 14;
constexpr ParameterId kPlay = 15, kGlide = 16, kOctave = 17, kWobble = 18;
constexpr ParameterId kWetness = 30, kBubbles = 31, kLeak = 32, kLeakTone = 33;
constexpr ParameterId kCheeks = 40, kFlesh = 41, kTube = 42, kBrass = 43;
constexpr ParameterId kSeat = 50, kSeatMix = 51, kWidth = 52, kTone = 53, kVolume = 54;
} // namespace brown_param

class BrownEngine final : public VaEngineBase {
public:
    static constexpr unsigned kVoices = 6;
    enum class Trigger { Gate, OneShot, Endless };
    enum class Finale { Random, Squeak, Flutter, Clean };

    BrownEngine();
    // Air left in the reservoir of the fullest voice, 0..1 (tests, displays).
    float reservoir() const;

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
    struct Voice {
        dsp::FlapValve valve;
        dsp::NoiseGen rng;
        bool active = false;
        bool releasing = false;   // key up: clench as soon as the shortest burst is over
        bool ended = false;       // out of air, fading what still rings
        float age = 0.0f;         // seconds since the last trigger
        float force = 1.0f;       // pressure from velocity
        float air = 0.0f;         // reservoir, 0..1
        float push = 0.0f;        // onset, 0..1
        float clench = 0.0f;      // 0..1 after the key is released
        float finaleSign = 0.0f;  // +1 squeak, -1 flutter, 0 none
        float note = 60.0f, targetNote = 60.0f, slide = 0.0f;
        float wander = 0.0f, wanderTarget = 0.0f;       // slow pitch and pressure drift
        float trembling = 0.0f, tremblingTarget = 0.0f; // the same, nervous
        float bubble = 0.0f;      // strength of a bubble that wants out
        float burst = 0.0f;       // overpressure of the first instant
        float flow = 0.0f, flowSum = 0.0f; // mean flow over the nominal one; sum of this tick
        float stick = 0.0f, roughness = 0.0f;
        dsp::FlapValve::Shape shape;
        // tuning loop
        std::uint32_t phase = 0, phaseRef = 0, phaseInc = 0;
        float trim = 1.0f, trimKick = 0.0f;
        unsigned sinceOpen = 0;
        bool locked = false;
        // per-sample state and ramps
        dsp::Ramp step, supply, amp, panL, panR, leak;
        float pan[2] = {1.0f, 1.0f};
        float canal = 0.0f, area = 0.0f, last = 0.0f, slope = 0.0f;
        float fill = 1.0f, drain = 0.0f;
        // sputter: the valve snaps shut below closeAt and waits for openAt (shares of the supply)
        bool shut = false;
        float closeAt = 0.4f, openAt = 0.8f;
        // tube
        dsp::Ramp boreLength;
        dsp::OnePole bell;
        float boreOut = 0.0f;
        bool boreOn = false;
    };
    struct Bubble { float re = 0.0f, im = 0.0f, c = 1.0f, s = 0.0f, hz = 0.0f, rise = 0.0f, decay = 0.0f, gl = 0.0f, gr = 0.0f; };
    static constexpr unsigned kBubbles = 10;

    void cycle(Voice& o, float turns, float wet, float flap, float canal);
    void emitBubble(float strength, bool big);
    void startCreak(float amount);

    std::array<Voice, kVoices> voices_{};
    std::array<dsp::DelayLine, kVoices> bores_; // the tubes; the only part of a voice on the heap
    std::array<Bubble, kBubbles> bubbles_{};
    unsigned nextBubble_ = 0;
    float lastNote_ = 60.0f;
    bool cold_ = true; // full reset pending: noise seeds start over
    dsp::NoiseGen noise_, chance_;
    float hiss_[kTick] = {}; // turbulence envelope summed over the voices
    dsp::SvfFilter hissBand_, spit_;
    dsp::SvfFilter cheek_[2][2];
    dsp::OnePole flesh_[2], tone_[2];
    dsp::Ramp cheekGain_[2], spitAmp_, snap_;
    float spitEnv_ = 0.0f;
    float creakEnv_ = 0.0f, creakHz_ = 300.0f, creakDrift_ = 0.0f, creakPhase_ = 0.0f, creakInc_ = 0.0f;
    dsp::Ramp creakAmp_;
    dsp::SvfFilter creakBody_;
    dsp::SeatRoom room_;
    std::uint32_t vibrato_ = 0;
    float vibratoValue_ = 0.0f;
};

} // namespace zero
