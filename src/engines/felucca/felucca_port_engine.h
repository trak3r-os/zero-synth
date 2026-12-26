// ZERO-OS — SynthEngine adapter over the vendored Felucca-Engines cores
// (ANALOG / PHASE / LOFI / TRIO / NOISE / WHEEL, MIT). One C++ engine class,
// registered once per core under its stable id ("analog", "phase", "lofi",
// "trio", "noise", "wheel"). The fixed-point cores run at 44.1 kHz in quanta
// of 32 samples; they are cheap, so the adapter spends the rest of the CPU on
// what they lack:
//   STACK    up to four core voices on every key: detuned or in intervals,
//            spread over the stereo image
//   FILTER   a transistor-ladder filter per voice (stereo for a stack) with
//            its own envelope, behind the core's own filter
//   LFO/ENV  onto the pitch, the core's cutoff and shape, the filter, the level
//   SUB, DRIVE, GLIDE, mono and legato modes, DRIFT
// All of it is neutral by default.
// Parameter IDs: 1..8 = the core's EDIT params E0..E7, 9 ATK, 10 DEC, 11 SUS,
// 12 REL, 13 FTYPE (analog filter type), 14 VOLUME, 30.. = the adapter's.
// Macros 21..24 are aliases of four EDIT params per core.
#pragma once

#include "dsp/stereo_ladder.h"
#include "engines/felucca/felucca_bridge.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

class FeluccaPortEngine final : public VaEngineBase {
public:
    // engineIndex: FE_ENGINE_* (0..5); id/name set accordingly.
    FeluccaPortEngine(int engineIndex, const char* id, const char* displayName);
    ~FeluccaPortEngine() override;

private:
    static constexpr unsigned kVoices = 8;
    static constexpr unsigned kStack = 4;
    static constexpr unsigned kQuantum = FE_QUANTUM;
    static_assert(FE_NVOICE == kVoices * kStack, "every key owns a full stack of slots");
    static_assert(FE_QUANTUM == 2 * kTick, "a quantum is two control ticks");

    struct Voice {
        float note = 60.0f, pitch = 60.0f, vel = 1.0f; // `pitch` glides towards `note`
        unsigned count = 1;                 // slots of the stack
        bool used = false;
        bool fresh = true;
        bool waiting = false;               // started, first quantum not rendered yet
        unsigned startTick = 0;
        unsigned tail = 0;                  // quanta the filter may still ring
        float mix[2][kQuantum] = {};
        unsigned pos = 0;
        bool stereo = false;
        std::uint32_t subPh = 0, subInc = 0;
        dsp::Ramp sub, gain[2];
        dsp::AnalogEnv env;                 // of the filter
        dsp::StereoLadder flt;
        float drift[kStack] = {}, driftGoal[kStack] = {};
        dsp::NoiseGen rng;
    };

    std::array<Voice, kVoices> v_;
    fe_inst_t* inst_ = nullptr;
    int core_;
    unsigned tick_ = 0;
    bool grid_ = false;                     // this tick starts a quantum
    float lastNote_ = 60.0f;
    dsp::Lfo lfo_, vib_;
    float lfoValue_ = 0.0f, vibValue_ = 0.0f;
    dsp::Ramp drive_, driveBack_, driveMix_;
    float envTimes_[4] = {};

    unsigned edit_[8], amp_[4], ftype_, volume_;
    unsigned mode_, glide_, stack_, detune_, spread_, drift_, sub_;
    unsigned filter_, cutoff_, reso_, keyTrack_, velFilter_, fltEnv_, fltAttack_, fltDecay_, fltSustain_, envTone_ = 0;
    unsigned lfoRate_, lfoShape_, lfoPitch_, lfoTone_ = 0, lfoShapeMod_ = 0, lfoFilter_, lfoAmp_;
    unsigned drive2_;
    bool hasTone_ = false, hasShape_ = false;

    unsigned slot(unsigned v, unsigned u) const { return v * kStack + u; }
    void renderQuantum(unsigned v);

    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return v_[v].used; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;
};

} // namespace zero
