// ZERO-OS — MOTOR: combustion engine simulator.
//
// Every cylinder is simulated through its cycle: at exhaust valve opening the
// gas left by the combustion (its pressure depends on the load and is never
// twice the same) blows through the opening valve into the runner, turbulence
// included. The runners of each bank feed a pipe (two travelling waves, a lossy
// inverting open end, optional shock steepening) and a muffler. Intake suction
// pulses drive the airbox resonance; combustion knock and valve ticks ring the
// block. Firing order and crank angles are the real ones, so a cross-plane V8
// burbles, a V-twin lopes and a V12 screams for the same reasons as in metal.
//
// On top of it runs the machine itself: flywheel inertia, governor, starter,
// limiter, turbo, gearbox, overrun with pops, and the choice of what a key
// means: a firing frequency in tune (TUNED), an engine speed one semitone per
// key (REVS) or a road speed reached through the gears (DRIVE).
//
// Mod wheel: throttle (see WHEEL). Pressure: load, pops. Velocity: how far the
// throttle opens. Bend: engine speed.
#pragma once

#include "dsp/machine_dsp.h"
#include "dsp/shaper.h"
#include "engines/va_engine_base.h"

#include <array>
#include <vector>

namespace zero {

namespace motor_param {
constexpr ParameterId kType = 1, kSize = 2, kUneven = 3, kChaos = 4, kLump = 5, kSnap = 6, kTurbulence = 7;
constexpr ParameterId kPlay = 10, kOctave = 11, kVoices = 12, kGlide = 13, kSwoop = 14, kNoteOff = 15, kRelease = 16, kVelocity = 17, kDecay = 18;
constexpr ParameterId kLoad = 30, kSurge = 31, kInertia = 32, kIdle = 33, kRedline = 34, kLimRate = 35, kIdleTime = 36, kStarter = 37;
constexpr ParameterId kGears = 40, kShift = 41, kBlipRate = 42, kBlipDepth = 43, kWheel = 44;
constexpr ParameterId kPipe = 50, kReflect = 51, kRasp = 52, kMuffler = 53, kPops = 54, kPipeTrack = 55, kSplit = 56;
constexpr ParameterId kIntake = 60, kIntTone = 61, kTurbo = 62, kSpool = 63, kBlowOff = 64, kWhine = 65, kWhRatio = 66;
constexpr ParameterId kMech = 70, kKnock = 71, kBlock = 72, kBlockTune = 73;
constexpr ParameterId kMove = 80, kMvSpeed = 81, kMvDist = 82, kMvLead = 83, kPack = 84, kSpread = 85;
constexpr ParameterId kRumble = 90, kTone = 91, kGrit = 92, kGlue = 93, kWidth = 94, kVolume = 95;
} // namespace motor_param

enum class MotorType : std::uint8_t { Single, VTwin, Triple, Inline4, Flat4, V8, V10, V12, Diesel6, Moped, Chainsaw, Rotary, HitMiss, Count };

class MotorEngine final : public VaEngineBase {
public:
    static constexpr unsigned kMaxCylinders = 12;
    static constexpr unsigned kEngines = 3;

    MotorEngine();

    // Instruments for the tests and for a future dashboard page.
    float rpm(unsigned v = 0) const { return voices_[v].alive ? voices_[v].rpm : 0.0f; }
    unsigned gear(unsigned v = 0) const { return voices_[v].gear + 1u; }
    float boost(unsigned v = 0) const { return voices_[v].spool; }
    std::uint32_t firings(unsigned v = 0) const { return voices_[v].fired; }
    std::uint32_t pops(unsigned v = 0) const { return voices_[v].popped; }
    static unsigned cylinders(MotorType t);
    static bool twoStroke(MotorType t);
    static float idleRpm(MotorType t);
    static float redlineRpm(MotorType t);

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override;
    void voiceControl(unsigned) override {} // engines run on their own 16-sample chunks
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    enum Param : unsigned {
        pType, pSize, pUneven, pChaos, pLump, pSnap, pTurbulence,
        pPlay, pOctave, pVoices, pGlide, pSwoop, pDecay, pNoteOff, pRelease,
        pLoad, pSurge, pVelocity, pInertia, pIdle, pRedline, pIdleTime, pStarter,
        pGears, pShift, pLimRate, pBlipRate, pBlipDepth, pWheel,
        pPipe, pReflect, pRasp, pMuffler, pPops, pPipeTrack, pSplit,
        pIntake, pIntTone, pTurbo, pSpool, pBlowOff, pWhine, pWhRatio,
        pMech, pKnock, pBlock, pBlockTune,
        pMove, pMvSpeed, pMvDist, pMvLead, pPack, pSpread,
        pRumble, pTone, pGrit, pGlue, pWidth, pVolume
    };
    enum class Play : std::uint8_t { Tuned, Revs, Drive };
    enum class NoteOff : std::uint8_t { Gate, Stop, Idle };
    enum class Phase : std::uint8_t { Off, Cranking, Running, Dying };
    static constexpr unsigned kChunk = 16;

    struct Cylinder {
        float p = 0.0f;       // gauge pressure of the exhaust gas still inside
        float trim = 1.0f;    // no two cylinders are equal
        bool misfired = false;
    };
    struct Pipe {
        float* fwd = nullptr; // travelling waves and runner junction, rings of kRing
        float* back = nullptr;
        float* join = nullptr;
        float openLp = 0.0f, end = 0.0f, lead = 0.0f, dc = 0.0f;
        bool primed = false;
        dsp::Ramp length;
        dsp::ChunkSvf muffler;
        dsp::DelayLine chamber;
        float chamberLp = 0.0f;
        float popEnv = 0.0f, popLp = 0.0f;
    };
    struct Voice {
        bool alive = false, held = false, limiter = false, cut = false, lifted = true;
        Phase phase = Phase::Off;
        int note = 60;
        float velocity = 1.0f;
        dsp::AnalogEnv env;
        dsp::Ramp amp;
        std::uint32_t crank = 0; // full turn = one working cycle
        float rpm = 0.0f, wobble = 0.0f, meanGas = 0.0f, wander = 0.0f, wanderTo = 0.0f;
        float glide = 0.0f;      // log2 of the tuned firing rate
        float throttle = 0.0f, load = 0.0f, surge = 0.0f, duck = 1.0f;
        float timer = 0.0f;      // cranking, dying
        float idling = 0.0f, cutClock = 0.0f, blipClock = 0.0f;
        float speed = 0.0f, shift = 0.0f;
        unsigned gear = 0;
        int shiftTo = 0;
        float spool = 0.0f, bov = 0.0f, bovClock = 0.0f, bovSize = 0.0f;
        float popCluster = 0.0f;
        float tick = 0.0f, knock = 0.0f, compression = 0.0f;
        unsigned coast = 0;      // hit-and-miss: cycles left without a charge
        std::uint32_t whistle = 0, whine = 0, starter = 0, fired = 0, popped = 0;
        Cylinder cyl[kMaxCylinders];
        Pipe pipe[2];
        unsigned ring = 0;
        dsp::ChunkSvf airbox, sub, hiss;
        dsp::Modes<4> block;
        dsp::NoiseGen rng;
        float nz[kChunk] = {}, white = 0.0f, turbLp = 0.0f;
        float detune = 0.0f;     // -1..+1, place in a pack
        float panL = 1.0f, panR = 1.0f;
        float outL[kChunk] = {}, outR[kChunk] = {};
        unsigned fifo = kChunk;
    };

    void startEngine(unsigned v, int note, float velocity, bool legato);
    void releaseEngine(unsigned v);
    void setEnvelope(Voice& s, float release);
    void renderEngine(Voice& s, float* l, float* r, unsigned n);
    bool poly() const { return pi(pVoices) == 2; }
    void renderChunk(Voice& s);
    void runMachine(Voice& s, float dt);
    float tunedHz(const Voice& s) const;
    void fire(Voice& s, unsigned c, unsigned bank);
    void pop(Voice& s, unsigned bank, float size);

    static constexpr unsigned kMaxRing = 4096;
    unsigned ringMask_ = 0;
    std::vector<float> pipes_; // all travelling-wave rings in one block
    std::array<Voice, kEngines> voices_;
    std::uint32_t started_ = 0;
    std::uint32_t fireAt_[kMaxCylinders] = {}, intakeAt_[kMaxCylinders] = {}, igniteAt_[kMaxCylinders] = {};
    unsigned cylinders_ = 1;
    dsp::FlyBy fly_;
    dsp::BusGlue glue_;
    dsp::ShaperStage grit_[2];
    dsp::OnePole toneL_, toneR_;
    dsp::Ramp width_;
};

} // namespace zero
