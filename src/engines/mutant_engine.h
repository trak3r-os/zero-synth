// ZERO-OS — MUTANT: a digital macro-oscillator with an analog attitude.
// One oscillator with twenty very different models (mutant_models.h), all on
// the same three knobs WAVE / TIMBRE / SHAPE, into a resonant multimode filter
// and an ADSR, with a cycling envelope that doubles as a second LFO and a full
// modulation matrix (5 sources x wave, timbre, shape, cutoff, pitch). Inspired
// by the small digital/analog hybrids of the late 2010s; original code.
//
// Six to eight voices, or one voice made of six detuned oscillators (UNISON).
#pragma once

#include "engines/mutant_models.h"
#include "engines/va_engine_base.h"
#include "engines/voice_filter.h"

#include <array>

namespace zero {

// Rise / hold / fall envelope with bendable segments. Runs at control rate;
// time left over at the end of a stage is carried on, so loops keep time.
class CycleEnv {
public:
    struct Times { float rise = 10.0f, hold = 10.0f, fall = 10.0f, bend = 1.0f; bool loop = false; }; // 1/s, 1/s, 1/s

    void trigger() { stage_ = 0; t_ = 0.0f; from_ = v_; }
    void reset() { stage_ = 3; t_ = v_ = from_ = 0.0f; }
    float value() const { return v_; }
    float tick(const Times& c, float dt);

private:
    // x / (x + (1 - x) k): straight for k = 1, slow start for k > 1.
    static float bend(float x, float k) { return x <= 0.0f ? 0.0f : x / (x + (1.0f - x) * k); }
    unsigned stage_ = 3; // rise, hold, fall, finished
    float t_ = 0.0f, v_ = 0.0f, from_ = 0.0f;
};

class MutantEngine final : public VaEngineBase {
public:
    static constexpr unsigned kVoices = 8; // 6 with the heavier models
    MutantEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].on; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    enum VoiceKind { kPoly, kMono, kLegato, kUnison };
    enum Source { kCycle, kEnv, kLfo, kPress, kKey, kSources };
    enum Dest { kToWave, kToTimbre, kToShape, kToCutoff, kToPitch, kDests };
    static constexpr unsigned kStack = 6; // oscillators of a unison voice

    struct Voice {
        bool on = false, held = false, ending = false, glides = false;
        unsigned stack = 1;
        float note = 60.0f, pitch = 60.0f, velocity = 1.0f, pan = 0.0f;
        float gate = 0.0f; // amplitude in GATE mode
        float duck = 1.0f; // fades around a model or filter-type change
        dsp::AnalogEnv env;
        CycleEnv cycle;
        dsp::Lfo lfo;
        MutantOsc osc;
        VoiceFilter filter;
        dsp::Ramp ampL, ampR;
    };
    MutantOsc& osc(unsigned v, unsigned k) { return k == 0 ? voices_[v].osc : extra_[k - 1]; }
    void adopt(unsigned v); // take over the selected model and filter type

    std::array<Voice, kVoices> voices_;
    std::array<MutantOsc, kStack - 1> extra_; // the rest of the unison stack (voice 0 only)

    // parameter indices
    unsigned pModel_, pWave_, pTimbre_, pShape_, pOctave_, pTune_;
    unsigned pVoice_, pGlide_, pDetune_, pSpread_, pVolume_;
    unsigned pType_, pCutoff_, pReso_, pDrive_;
    unsigned pAttack_, pDecay_, pSustain_, pRelease_, pVca_, pVelo_;
    unsigned pCycMode_, pRise_, pHold_, pFall_, pBend_;
    unsigned pLfoRate_, pLfoShape_, pLfoTrig_, pWheel_;
    unsigned pMod_[kSources][kDests];

    // control-rate state shared by the voices
    CycleEnv::Times cycleTimes_;
    CycleEnv freeCycle_;
    dsp::Lfo freeLfo_, vibrato_;
    float lfoValue_ = 0.0f, vibratoValue_ = 0.0f, cycleValue_ = 0.0f;
    float glideCoef_ = 1.0f, gateCoef_ = 0.2f;
    float lastPitch_ = 60.0f;
    bool playedBefore_ = false;
    unsigned panStep_ = 0;
    MutantModel model_ = MutantModel::Super;
    VoiceFilter::Type type_ = VoiceFilter::Lp12;
};

} // namespace zero
