// ZERO-OS — ELEMENTS: weather, water, fire and matter as an instrument. The
// 24 elements (elements_nature.h) share one machine: per voice four noise
// resonances and a stick-slip / spark pulse train moved by slow random
// walks, and one pool of 64 grains fed by Poisson clocks. Nothing is looped
// or sampled, so a held key never repeats.
//
// TUNE pulls whistles and grains onto the played note or the CHORD built on
// it: 0 = as in nature (keys only move the size of things), 100 % = in tune.
// TRIGGER HOLD keeps the weather going while the key is down; ONE SHOT plays a
// single event that dies away in LENGTH.
//
// Velocity: strength. Mod wheel: WHEEL, by default INTENSITY (the storm
// rises). Pressure: more events and brighter. Bend: BEND semitones.
#pragma once

#include "dsp/nature_grains.h"
#include "engines/elements_nature.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

class ElementsEngine final : public VaEngineBase {
public:
    enum Id : ParameterId {
        kElement = 1, kIntensity, kDensity, kSize, kPace, kRegular, kTrigger, kLength,
        kTune = 10, kChord, kOctave, kRise, kDecay, kReso, kColor,
        kBed = 30, kGrainsLevel, kImpact, kWetness,
        kMotion = 40, kGustRate,
        kDistance = 50, kWidth,
        kAttack = 60, kRelease, kVelocity, kWheel, kBend, kVolume
    };
    ElementsEngine();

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
    static constexpr unsigned kSwarms = 8;
    enum Param : unsigned {
        pElement, pIntensity, pDensity, pSize, pPace, pRegular, pTrigger, pLength,
        pTune, pChord, pOctave, pRise, pDecay, pReso, pColor,
        pBed, pGrains, pImpact, pWetness,
        pMotion, pGustRate,
        pDistance, pWidth,
        pAttack, pRelease, pVelocity, pWheel, pBend, pVolume
    };
    struct Filter { // stereo zero-delay state-variable filter with shared coefficients
        dsp::Ramp a, g, gain;
        float k = 1.0f;
        float s[2][2] = {};
        bool primed = false;
    };
    struct Swarm { // a burst in flight
        const elements::Burst* burst = nullptr;
        float delay = 0.0f, rate = 0.0f, decay = 1.0f, level = 0.0f;
        bool lead = false, farewell = false;
    };
    struct Voice {
        float note = 60.0f, velocity = 1.0f;
        float env = 0.0f;
        bool active = false, held = false, rising = false, fresh = false;
        dsp::NoiseGen rng, noise;
        dsp::Wander gust, gust2, flutter;
        dsp::PoissonClock clocks[3], swarmClocks[kSwarms];
        std::array<Swarm, kSwarms> swarms;
        float nextEvent = 0.0f;
        float strike = 0.0f, strikeGoal = 0.0f;       // envelope of the last macro event
        float wave = 0.0f, waveStep = 0.0f, waveHeight = 1.0f; // position in the ocean wave
        Filter bands[4];
        std::uint32_t pulsePhase = 0, pulseInc = 0;
        float pulseEnv = 0.0f, pulseK = 0.0f, pulseGain = 0.0f, pulseJitter = 0.0f, pulseCycle = 1.0f;
        float voicePitch = 0.0f; // natural transposition by key and size
    };

    template <elements::Mode kMode>
    static void run(Filter& f, const float* x, const float* y, float* l, float* r, unsigned n);
    void macroEvent(Voice& v, float level);
    void launch(Voice& v, const elements::Burst& b, float level, bool farewell);
    void grain(Voice& v, const elements::Stream& s, float level, float shift, bool full, bool lead);
    float tuned(const Voice& v, float note, float amount, bool follow, unsigned pick, dsp::NoiseGen* rng) const;
    float source(const Voice& v, elements::Mod m) const;

    std::array<Voice, kPolyphony> voices_;
    const elements::Element* el_ = &elements::kAtlas[0];
    float bandNote_[elements::kElementCount][4] = {}; // band centres as MIDI notes
    dsp::GrainPool pool_;
    dsp::NoiseGen seeds_;
    bool killed_ = true;

    // Control values shared by the voices.
    float intensity_ = 0.5f, density_ = 0.5f, tune_ = 0.0f, size_ = 0.0f, rate_ = 1.0f, distance_ = 0.0f;
    float bed_ = 1.0f, grains_ = 1.0f, time_ = 1.0f, bendSemis_ = 0.0f, root_ = 0.0f;
    float attackA_ = 1.0f, releaseK_ = 1.0f, lengthK_ = 1.0f;
    float air_[2][2] = {};
    dsp::Ramp airA_;
    bool airOn_ = false;
};

} // namespace zero
