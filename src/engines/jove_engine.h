// ZERO-OS — JOVE 8 engine: the big two-oscillator polysynth, in the spirit of
// the Japanese flagships of the early 80s.
// Eight voices, each with two VCOs (saw, pulse, triangle, square / sine),
// exponential cross-modulation VCO 2 -> VCO 1 at audio rate, hard sync
// VCO 1 -> VCO 2, noise, high-pass, a 24 or 12 dB resonant low-pass and two
// real ADSRs. Component tolerance and slow drift make no two voices equal.
// Voices run at twice the sample rate, so cross-modulation, sync, drive and
// resonance stay clean; the stereo sum is decimated once.
// Assign modes: POLY (8 notes), DUAL (4 notes, two detuned voices each),
// UNISON (all eight on one note) and SOLO (one voice, legato).
// Macros (21..24): CUTOFF / RESON / ENV AMT / RELEASE.
#pragma once

#include "dsp/edge_osc.h"
#include "dsp/oversample.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

class JoveEngine final : public VaEngineBase {
public:
    JoveEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return owned_[v] != 0; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kVoices = 8;
    static constexpr unsigned kOver = 2;
    static constexpr unsigned kSteps = kTick * kOver; // inner samples per control interval
    static constexpr float kInvSteps = 1.0f / static_cast<float>(kSteps);

    struct Vco {
        std::uint32_t phase = 0, inc = 16;
        std::int32_t dInc = 0; // per-sample increment ramp: pitch sweeps without steps
        float rinc = 1.0f;     // 1 / increment at the middle of the ramp
        dsp::EdgeLine line;
        void to(float hz, float invSr, bool snap);
    };
    struct Width { // pulse width as a phase, moving linearly
        std::uint32_t value = 0x80000000u;
        std::int32_t inc = 0;
        void to(float w, std::uint32_t oscInc);
    };
    // One voice board. A key owns one or more of them, depending on the mode.
    struct Board {
        Vco osc1, osc2;
        Width width1, width2;
        dsp::OnePole hpf;
        dsp::LadderFilter filter;
        dsp::AnalogEnv env1, env2;
        dsp::Lfo lfo, drift;
        dsp::NoiseGen noise;
        dsp::Ramp amp;
        float xmod[kSteps] = {}; // VCO 2 of the previous interval, by position in the interval
        float xmodComp = 1.0f;  // keeps the average pitch while the FM depth moves
        float gainL = 0.7f, gainR = 0.7f;
        float note = 60.0f, target = 60.0f, velocity = 1.0f;
        float share = 1.0f, level = 1.0f; // gain of one board in a stack, and its smoothed value
        float place = 0.0f;     // -1..1: position in the unison stack (detune) ...
        float pan = 0.0f;       // ... and in the stereo field
        bool sounding = false, fresh = true;
    };
    struct SyncList { // resets of VCO 1 inside the current block
        unsigned count = 0;
        std::uint8_t at[kSteps];
        float t[kSteps];
    };

    template <int kWave, bool kFm> void renderMaster(Board& b, float* out, unsigned n, SyncList& sync) const;
    template <int kWave> void renderSlave(Board& b, float* out, unsigned n, const SyncList& sync) const;
    void renderBoard(Board& b, unsigned n);
    void controlBoard(unsigned index);
    unsigned stack() const;
    // Mixer gains move linearly over the interval, shared by all boards.
    struct Shared {
        float value = 0.0f, inc = 0.0f;
        void to(float t) { value += inc * static_cast<float>(kSteps); inc = (t - value) * kInvSteps; }
        float at(unsigned offset) const { return value + inc * static_cast<float>(offset); }
    };
    void onBus(float* l, float* r, unsigned n) override;

    std::array<Board, kVoices> boards_{};
    std::array<std::uint8_t, kVoices> owned_{}; // bit set of the boards each key slot plays
    Shared g1_, g2_, gNoise_, push_, volume_;
    dsp::Lfo lfo_;
    float lfoValue_ = 0.0f;
    unsigned offset_ = 0; // inner samples rendered since the control tick
    float busL_[kSteps] = {}, busR_[kSteps] = {};
    dsp::Decimator2<kTick> decimL_, decimR_;
    float invInner_ = 1.0f / 88200.0f;
    unsigned held_ = 0;

    unsigned iWave1_, iRange1_, iLevel1_, iXmod_, iPw_, iPwm_, iPwmSrc_;
    unsigned iWave2_, iRange2_, iSemi2_, iFine2_, iLevel2_, iSync_, iEnvPitch_, iNoise_;
    unsigned iHpf_, iCutoff_, iReson_, iSlope_, iEnvAmt_, iKeyTrack_, iLfoVcf_, iDrive_;
    unsigned iA1_, iD1_, iS1_, iR1_, iVelVcf_, iA2_, iD2_, iS2_, iR2_, iVelocity_, iVolume_;
    unsigned iLfoRate_, iLfoWave_, iLfoDelay_, iVibrato_, iLfoDest_, iLfoSync_;
    unsigned iMode_, iGlide_, iDetune_, iSpread_, iDrift_;
};

} // namespace zero
