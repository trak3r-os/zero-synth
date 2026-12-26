// ZERO-OS — VIPER: a modern virtual-analog powerhouse.
// Inspired by the German VA synths of the late 90s and 2000s: two morphing
// oscillators (one of them can become a 7-saw stack) with hard sync, FM, ring
// and sub, two filters in series / parallel / split with an oversampled
// saturation stage BETWEEN them, two envelopes, two LFOs, two free modulation
// slots and stacked stereo unison.
//
// Structure: a voice owns the envelopes, LFOs and modulation; it plays one or
// more lanes. A lane is a complete mono signal path (oscillators, filter 1,
// shaper, filter 2, pan). Unison gives each voice more lanes and the engine
// fewer voices, so the worst-case cost does not depend on the patch.
#pragma once

#include "dsp/shaper.h"
#include "engines/va_engine_base.h"

namespace zero {

class ViperEngine final : public VaEngineBase {
public:
    ViperEngine();

    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kLanes = 8;

    // Parameter ids, stable: presets and MIDI maps refer to them.
    enum Id : ParameterId {
        kMode1 = 1, kWave1 = 2, kPw1 = 3,
        kWave2 = 4, kPw2 = 5, kSemi2 = 6, kFine2 = 7, kSync = 8, kFm = 9, kEnvOsc2 = 10,
        kBalance = 11, kSub = 12, kSubWave = 13, kNoise = 14, kRing = 15,
        kCutoff = 16, kReso = 17, kType1 = 18, kCut2 = 19, kReso2 = 20,
        kType2 = 25, kRouting = 26, kFilterBal = 27,
        kHeat = 28, kCurve = 29, kEnvAmt = 30, kTrack = 31, kVelCut = 32,
        kFAttack = 33, kFDecay = 34, kFSustain = 35, kFSlope = 36, kFRelease = 37,
        kAttack = 38, kDecay = 39, kSustain = 40, kRelease = 41, kPunch = 42, kVelAmp = 43,
        kL1Rate = 44, kL1Shape = 45, kL1Fade = 46, kL1Pitch = 47, kL1Cut = 48,
        kL2Rate = 49, kL2Shape = 50, kL2Pw = 51,
        kSrcA = 52, kDstA = 53, kAmtA = 54, kSrcB = 55, kDstB = 56, kAmtB = 57,
        kPlayMode = 58, kGlide = 59, kUnison = 60, kUniDetune = 61, kWidth = 62, kVolume = 63,
        kMorph = 64,
    };
    enum ModSource : int { kSrcOff, kSrcLfo1, kSrcLfo2, kSrcFEnv, kSrcAEnv, kSrcVelocity, kSrcKey, kSrcWheel,
                           kSrcPressure, kSrcRandom, kSrcCount };
    enum ModDest : int { kDstPitch, kDstPitch2, kDstWave, kDstPw, kDstFm, kDstBalance, kDstNoise, kDstRing, kDstCutoff,
                         kDstCut2, kDstReso, kDstHeat, kDstAmp, kDstPan, kDstL1Rate, kDstCount };

protected:
    void onReset() override;
    bool onInitialize() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voice_[v].active; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    // Envelope on the control clock. Times are shared by all voices, so their
    // coefficients live here and are computed only when a knob moves.
    struct EnvTimes {
        float attack = 1.0f, decay = 1.0f, sustain = 1.0f, release = 1.0f;
        float drift = 0.0f, driftTarget = 0.0f; // sustain slope: rate and where it goes
        void set(float a, float d, float s, float slope, float r, float tick);
    };
    struct Env {
        enum class Stage : std::uint8_t { Idle, Attack, Decay, Release };
        float v = 0.0f, drifted = 0.0f;
        Stage stage = Stage::Idle;
        void start() { stage = Stage::Attack; drifted = 0.0f; }
        void release() { if (stage != Stage::Idle) stage = Stage::Release; }
        float next(const EnvTimes& t);
    };
    // Wave position as gains: sine + saw - pulseGain * saw(shifted by width).
    struct Wave {
        dsp::Ramp sine, saw, pulse;
        std::uint32_t width = 0x80000000u;
        std::int32_t widthInc = 0;
        void set(float position, float pw, bool snap);
        void advance(unsigned n);
        float at(std::uint32_t phase) const; // naive value, for the sync step height
    };
    struct Lane {
        std::uint32_t p1 = 0, p2 = 0, pSub = 0, prevQ = 0;
        float pending = 0.0f; // osc 2 runs one sample late so a sync edge can be corrected on both sides
        dsp::PhaseInc f1, f2;
        dsp::SuperSaw<7> stack;
        dsp::LadderFilter ladder;
        dsp::DiodeLadder acid;
        dsp::SvfFilter svf1, svf2;
        dsp::ShaperStage shaper;
        dsp::NoiseGen noise;
        dsp::Ramp aL, aR, bL, bR; // filter 1 and 2 to the two outputs, amplitude included
    };
    struct Voice {
        bool active = false, dying = false, snap = true;
        float note = 60.0f, pitch = 60.0f, glide = 0.0f;
        float velocity = 1.0f, random = 0.0f, drift = 0.0f, punch = 0.0f;
        Env fenv, aenv;
        dsp::Lfo lfo1, lfo2;
        float l1 = 0.0f, l2 = 0.0f, l1Rate = 1.0f;
        Wave wave1, wave2;
        dsp::Ramp g1, g2, sub, noise, ring, fm;
        bool useFilter1 = true, useFilter2 = true;
    };

    void renderOsc1(Lane& ln, const Wave& wave, float* out, unsigned n) const;
    template <bool kSyncOn, bool kFmOn>
    static void renderOsc2(Lane& ln, const Wave& wave, dsp::Ramp fm, float* out, unsigned n);
    void renderFilter1(Lane& ln, float* x, unsigned n) const;
    void renderFilter2(Lane& ln, float* x, unsigned n) const;
    void updateEnvelopes();

    Voice voice_[kVoices];
    Lane lane_[kLanes];
    EnvTimes fTimes_, aTimes_;
    dsp::NoiseGen rng_;
    unsigned unison_ = 1;
    float lastPitch_ = 60.0f; // glide starts here
    float cutOct_ = 0.0f;     // log2 of the cutoff, once per tick
    float vibrato_ = 0.0f;    // wheel vibrato in semitones, shared by all voices
    std::uint32_t vibPhase_ = 0;
    float punchDecay_ = 0.96f;
    // Enumerated parameters, cached.
    bool hyper_ = false, sync_ = false, mono_ = false, legato_ = false;
    int type1_ = 0, type2_ = 0, routing_ = 0, subWave_ = 0;
    dsp::ShaperCurve curve_ = dsp::ShaperCurve::Soft;

    // Dense parameter indices, in definition order.
    unsigned iMode1_, iWave1_, iPw1_, iMorph_, iWave2_, iPw2_, iSemi2_, iFine2_, iSync_, iFm_, iEnvOsc2_, iBalance_, iSub_,
        iSubWave_, iNoise_, iRing_, iCutoff_, iReso_, iType1_, iCut2_, iReso2_, iType2_, iRouting_, iFilterBal_,
        iHeat_, iCurve_, iEnvAmt_, iTrack_, iVelCut_, iFAttack_, iFDecay_, iFSustain_, iFSlope_, iFRelease_, iAttack_,
        iDecay_, iSustain_, iRelease_, iPunch_, iVelAmp_, iL1Rate_, iL1Shape_, iL1Fade_, iL1Pitch_, iL1Cut_, iL2Rate_,
        iL2Shape_, iL2Pw_, iSrcA_, iDstA_, iAmtA_, iSrcB_, iDstB_, iAmtB_, iPlayMode_, iGlide_, iUnison_, iUniDetune_,
        iWidth_, iVolume_;
};

} // namespace zero
