// ZERO-OS — ROTOR: everything that spins, chops or runs on rails or current.
//
// Ten machines around one idea: something turns at a rate, and what it passes
// (air, ports, rail joints, valves, a workpiece) makes the sound. A blade is a
// pressure pulse with its own height and place, so a worn rotor is uneven every
// turn in the same way; the turbulence it sheds is noise modulated by the same
// phase; the metal around it is a bank of modes hit by the events of the cycle.
//
//   HELI   blade slap, tail rotor, gearbox     TRAM   inverter with stepped carrier
//   PROP   two propellers beating, exhaust     STEAM  four beats a turn, chime whistle
//   JET    fan, buzz-saw, core roar            TRAIN  bogies over rail joints, squeal
//   DRONE  four rotors hunting for balance     PRESS  factory cycle on a 16-step cam
//   DRILL  flutes, bearing, load sag           SIREN  chopped air, two rings of ports
//
// KEYS = TUNE puts the pitched part of the machine in tune with the key and
// leaves its rhythm to SPEED or to the tempo; KEYS = SPEED turns the whole
// machine up and down, one semitone per key.
//
// Mod wheel: speed and load (WHEEL semitones). Pressure: load. Velocity: load.
#pragma once

#include "dsp/machine_dsp.h"
#include "dsp/shaper.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace rotor_param {
constexpr ParameterId kModel = 1, kSize = 2, kBlades = 3, kWear = 4, kEdge = 5, kLoad = 6;
constexpr ParameterId kKeys = 10, kOctave = 11, kVoices = 12, kGlide = 13, kNoteOff = 14, kRelease = 15, kVelocity = 16, kWheel = 17, kDecay = 18;
constexpr ParameterId kSpeed = 30, kSync = 31, kTempo = 32, kSpinUp = 33, kSpinDown = 34, kSurge = 35, kSrgRate = 36, kSrgShape = 37;
constexpr ParameterId kSlap = 40, kThump = 41, kChop = 42, kSecond = 43, kSecTune = 44;
constexpr ParameterId kNoise = 50, kColor = 51, kFocus = 52, kHiss = 53;
constexpr ParameterId kWhine = 60, kWhRatio = 61, kWhTone = 62, kSteps = 63;
constexpr ParameterId kMetal = 70, kMtlTune = 71, kMtlDecay = 72, kBody = 73;
constexpr ParameterId kMove = 80, kMvSpeed = 81, kMvDist = 82, kMvHeight = 83, kMvLead = 84;
constexpr ParameterId kRumble = 90, kTone = 91, kGrit = 92, kGlue = 93, kWidth = 94, kVolume = 95;
} // namespace rotor_param

enum class RotorModel : std::uint8_t { Heli, Prop, Jet, Drone, Tram, Steam, Train, Press, Drill, Siren, Count };

class RotorEngine final : public VaEngineBase {
public:
    static constexpr unsigned kMachines = 4;
    static constexpr unsigned kMaxBlades = 18;

    RotorEngine();

    // Instruments for the tests: rates include spin, surge and Doppler.
    float spin(unsigned v = 0) const { return voices_[v].alive ? voices_[v].spin : 0.0f; }
    float beatHz(unsigned v = 0) const { return voices_[v].beatHz; }
    float toneHz(unsigned v = 0) const { return voices_[v].toneHz; }
    float doppler() const { return fly_.ratio(); }
    std::uint32_t beats(unsigned v = 0) const { return voices_[v].beats; }

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].alive; }
    void voiceControl(unsigned) override {} // machines run on their own 16-sample chunks
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;

private:
    enum Param : unsigned {
        pModel, pSize, pBlades, pWear, pEdge, pLoad, pVelocity, pWheel,
        pKeys, pOctave, pVoices, pGlide, pDecay, pNoteOff, pRelease,
        pSpeed, pSync, pTempo, pSpinUp, pSpinDown, pSurge, pSrgRate, pSrgShape,
        pSlap, pThump, pChop, pSecond, pSecTune,
        pNoise, pColor, pFocus, pHiss,
        pWhine, pWhRatio, pWhTone, pSteps,
        pMetal, pMtlTune, pMtlDecay, pBody,
        pMove, pMvSpeed, pMvDist, pMvHeight, pMvLead,
        pRumble, pTone, pGrit, pGlue, pWidth, pVolume
    };
    static constexpr unsigned kChunk = 16;
    static constexpr unsigned kModes = 5;

    // A rotor with blades of its own height; phase 0 is the moment a blade passes.
    struct Blades {
        std::uint32_t phase = 0x80000000u;
        unsigned index = 0;
    };
    struct Voice {
        bool alive = false, held = false;
        int note = 60;
        float velocity = 1.0f;
        dsp::AnalogEnv env;
        dsp::Ramp amp;
        float spin = 0.0f, glide = 0.0f;
        float beatHz = 0.0f, toneHz = 0.0f, load = 0.5f;
        float surge = 1.0f, surgeHold = 0.0f, surgeHold2 = 0.0f;
        std::uint32_t surgePhase = 0;
        std::uint32_t cycle = 0;           // beat phase (blade pass, wheel, rail, cam)
        std::uint32_t beats = 0;
        Blades rotor[4];
        float hunt[4] = {}, huntTo[4] = {}; // slow independent speed errors
        float height[kMaxBlades] = {};     // blade height, 1 = nominal
        std::uint32_t osc[5] = {};         // whines, whistles, hum
        float burst = 0.0f, puff = 0.0f, boom = 0.0f, click = 0.0f, squeal = 0.0f, breath = 0.0f;
        float size = 1.0f;                 // strength of the last event
        std::uint32_t boomPhase = 0;
        unsigned step = 0;
        float side = 0.0f;                 // where the last event happened, -1..1
        dsp::ChunkSvf air, air2, jet, coil;
        dsp::OnePole soft[4];
        dsp::Modes<kModes> metalL, metalR;
        dsp::Modes<2> body;
        dsp::NoiseGen rng;
        float nz[kChunk] = {}, nz2[kChunk] = {};
        float outL[kChunk] = {}, outR[kChunk] = {};
        unsigned fifo = kChunk;
    };
    struct Chunk { // what every machine gets to work with
        float dt, inv, doppler, load, edge, wear;
        unsigned blades;
        float l[kChunk], r[kChunk], hitL[kChunk], hitR[kChunk], low[kChunk];
    };

    void renderChunk(Voice& s);
    void spinUp(Voice& s, float dt);
    std::uint32_t inc(float hz) const;
    void bladeTone(const Voice& s, Blades& b, std::uint32_t step, unsigned blades, float width, float level, float* l, float gl, float* r, float gr) const;
    void whine(Voice& s, unsigned osc, float hz, float level, float tone, float* l, float gl, float* r, float gr) const;
    void heli(Voice& s, Chunk& c);
    void prop(Voice& s, Chunk& c);
    void jet(Voice& s, Chunk& c);
    void drone(Voice& s, Chunk& c);
    void tram(Voice& s, Chunk& c);
    void steam(Voice& s, Chunk& c);
    void train(Voice& s, Chunk& c);
    void press(Voice& s, Chunk& c);
    void drill(Voice& s, Chunk& c);
    void siren(Voice& s, Chunk& c);

    std::array<Voice, kMachines> voices_;
    std::uint32_t started_ = 0;
    dsp::FlyBy fly_;
    dsp::BusGlue glue_;
    dsp::ShaperStage grit_[2];
    dsp::OnePole toneL_, toneR_;
    dsp::ChunkSvf low_;
    dsp::Ramp width_, rumble_;
};

} // namespace zero
