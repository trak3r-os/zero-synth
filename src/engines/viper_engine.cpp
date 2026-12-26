#include "engines/viper_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

namespace {

constexpr unsigned kUnisonTable[] = {1, 2, 3, 4, 6, 8};
constexpr float kMixGain = 0.5f;   // two full oscillators reach the ladder just below its knee
constexpr float kVoiceGain = 0.78f;
constexpr float kFilterOctaves = 7.0f;

// Fine near the centre, wide at the ends: the law of every bipolar pitch knob.
inline float signedSquare(float x) { return x < 0.0f ? -x * x : x * x; }
// Equal-power position, x 0..1 (0.707 in the middle).
inline float equalPower(float x) { return x * (1.0f + 0.8284f * (1.0f - x)); }

// Edge corrections for a step of height h: the sample after the edge (t = its
// distance in samples) and the one before it.
inline float afterStep(float h, float t) { const float u = 1.0f - t; return -0.5f * h * u * u; }
inline float beforeStep(float h, float t) { const float u = 1.0f - t; return 0.5f * h * u * u; }

template <SvfMode kMode>
void runSvf(SvfFilter& f, float* x, unsigned n) {
    // The band-pass is quieter than its neighbours at low resonance.
    constexpr float gain = kMode == SvfMode::Bp ? 2.0f : 1.0f;
    for (unsigned i = 0; i < n; ++i) x[i] = gain * f.process(x[i], kMode);
}
void runSvf(SvfFilter& f, int mode, float* x, unsigned n) {
    switch (mode) {
    case 0: runSvf<SvfMode::Lp>(f, x, n); break;
    case 1: runSvf<SvfMode::Bp>(f, x, n); break;
    case 2: runSvf<SvfMode::Hp>(f, x, n); break;
    default: runSvf<SvfMode::Notch>(f, x, n); break;
    }
}

// Ramp to a control-rate goal, landing exactly on it. Smoothed parameters only
// approach zero; below -100 dB a gain counts as zero, so that rampZero() can
// skip the oscillator or filter behind it.
inline void glideTo(Ramp& r, float goal) {
    if (goal < 1.0e-5f && goal > -1.0e-5f) goal = 0.0f;
    if (std::fabs(goal - r.value) < 1.0e-6f) r.snap(goal);
    else r.to(goal, VaEngineBase::kInvTick);
}
inline bool rampZero(const Ramp& r) { return r.value == 0.0f && r.inc == 0.0f; }

enum Routing { kSerial, kParallel, kSplit };

} // namespace

// --- parameters --------------------------------------------------------------

ViperEngine::ViperEngine() : VaEngineBase("viper", "VIPER", EngineCategory::VirtualAnalog, kVoices) {
    info_.tagline = "Dual filter VA beast";

    section("OSC 1");
    iMode1_ = addEnum(kMode1, "OSC1 MODE", {"CLASSIC", "HYPER"}, 0);
    iWave1_ = add(kWave1, "WAVE 1", 0.0f, 1.0f, 0.5f);
    iPw1_ = add(kPw1, "PW/SPREAD", 0.0f, 1.0f, 0.0f);
    iMorph_ = add(kMorph, "MORPH", -1.0f, 1.0f, 0.0f);

    section("OSC 2");
    iWave2_ = add(kWave2, "WAVE 2", 0.0f, 1.0f, 0.5f);
    iPw2_ = add(kPw2, "PW 2", 0.0f, 1.0f, 0.0f);
    iSemi2_ = add(kSemi2, "SEMI 2", -24.0f, 24.0f, 0.0f, "st");
    iFine2_ = add(kFine2, "FINE 2", -50.0f, 50.0f, 7.0f, "ct");
    iSync_ = addEnum(kSync, "SYNC", {"OFF", "ON"}, 0);
    iFm_ = add(kFm, "FM 1>2", 0.0f, 1.0f, 0.0f);
    iEnvOsc2_ = add(kEnvOsc2, "ENV>OSC2", -1.0f, 1.0f, 0.0f);

    section("MIXER");
    iBalance_ = add(kBalance, "OSC BAL", 0.0f, 1.0f, 0.5f);
    iSub_ = add(kSub, "SUB", 0.0f, 1.0f, 0.2f);
    iSubWave_ = addEnum(kSubWave, "SUB WAVE", {"SQUARE", "SINE", "SQR -2"}, 0);
    iNoise_ = add(kNoise, "NOISE", 0.0f, 1.0f, 0.0f);
    iRing_ = add(kRing, "RING MOD", 0.0f, 1.0f, 0.0f);

    section("FILTERS");
    iCutoff_ = addExp(kCutoff, "CUTOFF", 20.0f, 18000.0f, 900.0f, "Hz");
    iReso_ = add(kReso, "RESO", 0.0f, 1.0f, 0.25f);
    iType1_ = addEnum(kType1, "TYPE 1", {"LADDER", "ACID", "LP12", "BP12", "HP12", "NOTCH"}, 0);
    iCut2_ = add(kCut2, "CUT 2 OFS", -48.0f, 48.0f, 36.0f, "st");
    iReso2_ = add(kReso2, "RESO 2", 0.0f, 1.0f, 0.1f);
    iType2_ = addEnum(kType2, "TYPE 2", {"LP12", "BP12", "HP12", "NOTCH"}, 0);
    iRouting_ = addEnum(kRouting, "ROUTING", {"SERIAL", "PARALLEL", "SPLIT"}, 0);
    iFilterBal_ = add(kFilterBal, "FILT BAL", 0.0f, 1.0f, 1.0f);

    section("DRIVE");
    iHeat_ = add(kHeat, "HEAT", 0.0f, 1.0f, 0.35f);
    iCurve_ = addEnum(kCurve, "CURVE", {"SOFT", "HARD", "DIODE", "FOLD", "RECTIFY", "CRUSH"}, 0);
    iEnvAmt_ = add(kEnvAmt, "ENV>FILT", -1.0f, 1.0f, 0.45f);
    iTrack_ = add(kTrack, "KEY TRACK", 0.0f, 1.0f, 0.4f);
    iVelCut_ = add(kVelCut, "VEL>FILT", 0.0f, 1.0f, 0.3f);

    section("FILT ENV");
    iFAttack_ = addExp(kFAttack, "F.ATTACK", 0.0005f, 8.0f, 0.001f, "s");
    iFDecay_ = addExp(kFDecay, "F.DECAY", 0.004f, 12.0f, 0.9f, "s");
    iFSustain_ = add(kFSustain, "F.SUSTAIN", 0.0f, 1.0f, 0.35f);
    iFSlope_ = add(kFSlope, "F.SLOPE", -1.0f, 1.0f, 0.0f);
    iFRelease_ = addExp(kFRelease, "F.RELEASE", 0.004f, 12.0f, 0.35f, "s");

    section("AMP ENV");
    iAttack_ = addExp(kAttack, "ATTACK", 0.0005f, 8.0f, 0.0015f, "s");
    iDecay_ = addExp(kDecay, "DECAY", 0.004f, 12.0f, 1.2f, "s");
    iSustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.8f);
    iRelease_ = addExp(kRelease, "RELEASE", 0.004f, 12.0f, 0.3f, "s");
    iPunch_ = add(kPunch, "PUNCH", 0.0f, 1.0f, 0.3f);
    iVelAmp_ = add(kVelAmp, "VEL>AMP", 0.0f, 1.0f, 0.5f);

    const std::vector<std::string> shapes = {"SINE", "TRIANGLE", "SAW UP", "SAW DOWN", "SQUARE", "S&H", "DRIFT"};
    section("LFO 1");
    iL1Rate_ = addExp(kL1Rate, "L1 RATE", 0.02f, 50.0f, 5.0f, "Hz");
    iL1Shape_ = addEnum(kL1Shape, "L1 SHAPE", shapes, 0);
    iL1Fade_ = add(kL1Fade, "L1 FADE", 0.0f, 4.0f, 0.0f, "s");
    iL1Pitch_ = add(kL1Pitch, "L1>PITCH", 0.0f, 1.0f, 0.0f);
    iL1Cut_ = add(kL1Cut, "L1>FILT", -1.0f, 1.0f, 0.0f);

    section("LFO 2");
    iL2Rate_ = addExp(kL2Rate, "L2 RATE", 0.02f, 50.0f, 0.6f, "Hz");
    iL2Shape_ = addEnum(kL2Shape, "L2 SHAPE", shapes, 1);
    iL2Pw_ = add(kL2Pw, "L2>PW", 0.0f, 1.0f, 0.0f);

    const std::vector<std::string> sources = {"OFF", "LFO 1", "LFO 2", "FILT ENV", "AMP ENV", "VELOCITY", "KEY",
                                              "WHEEL", "PRESSURE", "RANDOM"};
    const std::vector<std::string> dests = {"PITCH", "PITCH 2", "WAVE", "PW", "FM", "OSC BAL", "NOISE", "RING MOD",
                                            "CUTOFF", "CUTOFF 2", "RESO", "HEAT", "AMP", "PAN", "L1 RATE"};
    section("MOD");
    iSrcA_ = addEnum(kSrcA, "A SOURCE", sources, kSrcOff);
    iDstA_ = addEnum(kDstA, "A DEST", dests, kDstCutoff);
    iAmtA_ = add(kAmtA, "A AMOUNT", -1.0f, 1.0f, 0.0f);
    iSrcB_ = addEnum(kSrcB, "B SOURCE", sources, kSrcOff);
    iDstB_ = addEnum(kDstB, "B DEST", dests, kDstWave);
    iAmtB_ = add(kAmtB, "B AMOUNT", -1.0f, 1.0f, 0.0f);

    section("VOICE");
    iPlayMode_ = addEnum(kPlayMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);
    iGlide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f);
    iUnison_ = addEnum(kUnison, "UNISON", {"OFF", "2", "3", "4", "6", "8"}, 0);
    iUniDetune_ = add(kUniDetune, "UNI DETUN", 0.0f, 1.0f, 0.3f);
    iWidth_ = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.4f);
    iVolume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    aliasMacro(21, "CUTOFF", kCutoff);
    aliasMacro(22, "RESO", kReso);
    aliasMacro(23, "HEAT", kHeat);
    aliasMacro(24, "MORPH", kMorph);
}

bool ViperEngine::onInitialize() {
    punchDecay_ = exp2Fast(-1.4427f * tickSeconds() / 0.010f);
    return true;
}

void ViperEngine::onReset() {
    // The bus calls this too when it goes quiet; everything audible is
    // per voice, so only the generators restart (renders are repeatable).
    rng_.seed(0x51ED27u);
    vibPhase_ = 0;
}

void ViperEngine::onParameter(unsigned index) {
    if (index == iMode1_) hyper_ = pi(iMode1_) == 1;
    else if (index == iSync_) sync_ = pi(iSync_) == 1;
    else if (index == iSubWave_) subWave_ = pi(iSubWave_);
    else if (index == iType1_) {
        // Coming back to a filter must not replay what it held long ago.
        type1_ = pi(iType1_);
        for (Lane& ln : lane_) { ln.ladder.reset(); ln.acid.reset(); ln.svf1.reset(); }
    } else if (index == iType2_) type2_ = pi(iType2_);
    else if (index == iRouting_) routing_ = pi(iRouting_);
    else if (index == iCurve_) curve_ = static_cast<ShaperCurve>(pi(iCurve_));
    else if (index == iPlayMode_) {
        const int m = pi(iPlayMode_);
        mono_ = m != 0;
        legato_ = m == 2;
        setVoiceMode(static_cast<VoiceMode>(m));
    } else if (index == iUnison_) {
        const unsigned u = kUnisonTable[std::clamp(pi(iUnison_), 0, 5)];
        if (u != unison_) {
            // Voices own a different set of lanes from now on.
            for (unsigned v = 0; v < kVoices; ++v) voiceKill(v);
            unison_ = u;
        }
        setVoiceLimit(std::min(kVoices, kLanes / unison_));
    } else if ((index >= iFAttack_ && index <= iFRelease_) || (index >= iAttack_ && index <= iRelease_)) {
        updateEnvelopes();
    }
}

// --- envelopes ---------------------------------------------------------------

void ViperEngine::EnvTimes::set(float a, float d, float s, float slope, float r, float tick) {
    const auto coef = [&](float seconds, float scale) {
        const float n = seconds * scale / tick;
        return n < 1.0f ? 1.0f : 1.0f - exp2Fast(-1.4427f / n);
    };
    attack = coef(a, 0.6f);
    decay = coef(d, 0.25f);
    release = coef(r, 0.22f);
    sustain = s;
    const float m = slope < 0.0f ? -slope : slope;
    // From a drift of many seconds near the centre to a second decay stage.
    const float slow = (1.0f - m) * (1.0f - m) * (1.0f - m);
    drift = m < 0.01f ? 0.0f : 1.0f - exp2Fast(-1.4427f * tick / (0.08f + 9.0f * slow));
    driftTarget = slope > 0.0f ? 1.0f : 0.0f;
}

float ViperEngine::Env::next(const EnvTimes& t) {
    switch (stage) {
    case Stage::Attack:
        v += (1.25f - v) * t.attack; // aims above 1: convex, analog-like
        if (v >= 1.0f) { v = 1.0f; stage = Stage::Decay; }
        break;
    case Stage::Decay: {
        drifted += (1.0f - drifted) * t.drift;
        const float goal = t.sustain + (t.driftTarget - t.sustain) * drifted;
        v += (goal - v) * t.decay;
        if (goal < 1.0e-4f && v < 1.0e-4f) { v = 0.0f; stage = Stage::Idle; } // plucked and gone: free the voice
        break;
    }
    case Stage::Release:
        v += (-0.0005f - v) * t.release;
        if (v <= 0.0f) { v = 0.0f; stage = Stage::Idle; }
        break;
    case Stage::Idle: break;
    }
    return v;
}

void ViperEngine::updateEnvelopes() {
    fTimes_.set(target(iFAttack_), target(iFDecay_), target(iFSustain_), target(iFSlope_), target(iFRelease_), tickSeconds());
    aTimes_.set(target(iAttack_), target(iDecay_), target(iSustain_), 0.0f, target(iRelease_), tickSeconds());
}

// --- waves -------------------------------------------------------------------

void ViperEngine::Wave::set(float position, float pw, bool snap) {
    const float m = clampf(position, 0.0f, 1.0f);
    const float c = m > 0.5f ? 2.0f * m - 1.0f : 0.0f;
    const float s = m < 0.5f ? 1.0f - 2.0f * m : 0.0f;
    const float a = (1.0f - s) * (1.0f - 0.35f * c); // a square is louder than a saw
    const std::uint32_t goal = pulseWidth(0.5f - 0.47f * clampf(pw, -1.0f, 1.0f));
    if (snap) {
        sine.snap(0.85f * s);
        saw.snap(a);
        pulse.snap(a * c);
        width = goal;
        widthInc = 0;
    } else {
        glideTo(sine, 0.85f * s);
        glideTo(saw, a);
        glideTo(pulse, a * c);
        widthInc = static_cast<std::int32_t>((static_cast<std::int64_t>(goal) - static_cast<std::int64_t>(width)) /
                                             static_cast<std::int64_t>(kTick));
    }
}

void ViperEngine::Wave::advance(unsigned n) {
    const float k = static_cast<float>(n);
    sine.value += sine.inc * k;
    saw.value += saw.inc * k;
    pulse.value += pulse.inc * k;
    width += static_cast<std::uint32_t>(widthInc) * n;
}

float ViperEngine::Wave::at(std::uint32_t phase) const {
    return sine.value * sinPhase(phase + 0x80000000u) + saw.value * rawSaw(phase) - pulse.value * rawSaw(phase - width);
}

// --- oscillators -------------------------------------------------------------

void ViperEngine::renderOsc1(Lane& ln, const Wave& wave, float* out, unsigned n) const {
    const PhaseInc f = ln.f1;
    std::uint32_t p = ln.p1;
    if (hyper_) {
        for (unsigned i = 0; i < n; ++i) out[i] = 0.0f;
        ln.stack.phase[0] = p; // the centre saw is the master for sync, FM and sub
        ln.stack.addMono(out, n, 1.0f);
        return;
    }
    Ramp sine = wave.sine, saw = wave.saw, pulse = wave.pulse;
    std::uint32_t w = wave.width;
    const std::uint32_t dw = static_cast<std::uint32_t>(wave.widthInc);
    if (rampZero(sine)) {
        if (rampZero(pulse)) {
            for (unsigned i = 0; i < n; ++i) { out[i] = saw.next() * blepSaw(p, f); p += f.inc; }
        } else {
            for (unsigned i = 0; i < n; ++i) {
                w += dw;
                out[i] = saw.next() * blepSaw(p, f) - pulse.next() * blepSaw(p - w, f);
                p += f.inc;
            }
        }
    } else if (rampZero(saw)) {
        for (unsigned i = 0; i < n; ++i) { out[i] = sine.next() * sinPhase(p + 0x80000000u); p += f.inc; }
    } else {
        for (unsigned i = 0; i < n; ++i) {
            w += dw;
            out[i] = sine.next() * sinPhase(p + 0x80000000u) + saw.next() * blepSaw(p, f) - pulse.next() * blepSaw(p - w, f);
            p += f.inc;
        }
    }
}

template <bool kSyncOn, bool kFmOn>
void ViperEngine::renderOsc2(Lane& ln, const Wave& wave, Ramp fm, float* out, unsigned n) {
    Wave w = wave;
    const PhaseInc f1 = ln.f1, f2 = ln.f2;
    const float inc2 = static_cast<float>(f2.inc);
    std::uint32_t p1 = ln.p1, p2 = ln.p2, prevQ = ln.prevQ;
    float pending = ln.pending;
    const bool sine = !rampZero(w.sine), pulse = !rampZero(w.pulse);
    for (unsigned i = 0; i < n; ++i) {
        w.saw.next();
        if (sine) w.sine.next();
        if (pulse) { w.pulse.next(); w.width += static_cast<std::uint32_t>(w.widthInc); }
        // Phase modulation by osc 1 (sine): deep, stable pitch at any index.
        std::uint32_t pm = 0;
        if (kFmOn)
            pm = static_cast<std::uint32_t>(static_cast<std::int32_t>(fm.next() * sinPhase(p1) * 536870912.0f)) << 3u;
        float y, before = 0.0f;
        if (kSyncOn && p1 < f1.inc) {
            // Osc 1 wrapped `frac` samples ago: osc 2 restarts there. The step
            // it makes is corrected on this sample and on the previous one,
            // which is still waiting in `pending`.
            const float frac = static_cast<float>(p1) * f1.rinc;
            const std::uint32_t fresh = static_cast<std::uint32_t>(frac * inc2);
            const std::uint32_t atReset = p2 - fresh + pm, atPrev = p2 - f2.inc + pm;
            const float h = w.at(pm) - w.at(atReset);
            y = w.at(fresh + pm) + afterStep(h, frac);
            before = beforeStep(h, 1.0f - frac);
            const float natural = -2.0f * w.saw.value; // its own edge at phase 0
            if (atReset < atPrev) { // osc 2 wrapped by itself just before the reset
                const float t = static_cast<float>(atReset) * f2.rinc + frac;
                if (t < 1.0f) y += afterStep(natural, t);
            } else if (0u - atPrev < f2.inc) { // that edge was announced but never came
                before -= beforeStep(natural, static_cast<float>(0u - atPrev) * f2.rinc);
            }
            p2 = fresh;
            prevQ = fresh + pm;
        } else {
            const std::uint32_t q = p2 + pm;
            PhaseInc d = f2;
            if (kFmOn) {
                // The slope of the modulated phase sets the width of the edge
                // correction; the reciprocal is only needed near an edge.
                const std::uint32_t step = q - prevQ;
                d.inc = std::max<std::uint32_t>(16u, step > 0x80000000u ? 0u - step : step);
                prevQ = q;
                const std::uint32_t qw = q - w.width;
                if (q < d.inc || 0u - q < d.inc || (pulse && (qw < d.inc || 0u - qw < d.inc)))
                    d.rinc = 1.0f / static_cast<float>(d.inc);
            }
            y = w.saw.value * blepSaw(q, d);
            if (sine) y += w.sine.value * sinPhase(q + 0x80000000u);
            if (pulse) y -= w.pulse.value * blepSaw(q - w.width, d);
        }
        p1 += f1.inc;
        p2 += f2.inc;
        if (kSyncOn) { out[i] = pending + before; pending = y; }
        else out[i] = y;
    }
    ln.p2 = p2;
    ln.prevQ = prevQ;
    ln.pending = pending;
}

// --- filters -----------------------------------------------------------------

void ViperEngine::renderFilter1(Lane& ln, float* x, unsigned n) const {
    switch (type1_) {
    case 0: for (unsigned i = 0; i < n; ++i) x[i] = ln.ladder.process(x[i]); break;
    case 1: for (unsigned i = 0; i < n; ++i) x[i] = 1.6f * ln.acid.process(x[i]); break; // level with the ladder
    default: runSvf(ln.svf1, type1_ - 2, x, n); break;
    }
}

void ViperEngine::renderFilter2(Lane& ln, float* x, unsigned n) const { runSvf(ln.svf2, type2_, x, n); }

// --- voices ------------------------------------------------------------------

void ViperEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    // Unsmoothed values: a setting sent together with the note belongs to this note.
    Voice& vc = voice_[v];
    const bool wasActive = vc.active;
    const bool slide = target(iGlide_) > 0.001f && (!legato_ || legato);
    vc.note = static_cast<float>(note);
    if (!slide) vc.pitch = vc.note;
    else if (!wasActive || !mono_) vc.pitch = lastPitch_;
    lastPitch_ = vc.note;
    vc.active = true;
    vc.dying = false;
    if (legato && wasActive && vc.aenv.stage != Env::Stage::Release && vc.aenv.stage != Env::Stage::Idle) return;

    vc.velocity = velocity;
    vc.fenv.start();
    vc.aenv.start();
    vc.punch = 1.0f;
    vc.random = rng_.next();
    vc.drift = 0.014f * rng_.next();
    vc.lfo1.startFade();
    if (mono_) { // basses and leads: the movement starts with the key
        vc.lfo1.retrigger();
        vc.lfo2.retrigger();
    }
    if (wasActive) return; // stolen or retriggered: phases, filters and levels continue, no click

    vc.snap = true;
    vc.fenv.v = vc.aenv.v = 0.0f;
    if (!mono_) { // pads and chords: every voice moves on its own
        vc.lfo1.seed(rng_.nextU32());
        vc.lfo2.seed(rng_.nextU32());
        vc.lfo1.retrigger(rng_.nextU32());
        vc.lfo2.retrigger(rng_.nextU32());
    }
    for (unsigned k = 0; k < unison_; ++k) {
        Lane& ln = lane_[v * unison_ + k];
        // A lone mono voice starts at the zero crossing: every bass note hits
        // the same. Chords and unison start wherever the oscillators were.
        const bool fixed = mono_ && unison_ == 1;
        ln.stack.randomize(rng_);
        ln.p1 = fixed ? 0x80000000u : rng_.nextU32();
        ln.p2 = fixed ? 0x80000000u : rng_.nextU32();
        ln.pSub = fixed ? 0u : rng_.nextU32();
        ln.prevQ = ln.p2;
        ln.pending = 0.0f;
        ln.noise.seed(rng_.nextU32());
        ln.ladder.reset();
        ln.acid.reset();
        ln.svf1.reset();
        ln.svf2.reset();
        ln.shaper.reset();
        for (Ramp* r : {&ln.aL, &ln.aR, &ln.bL, &ln.bR}) r->snap(0.0f);
    }
}

void ViperEngine::voiceRelease(unsigned v) {
    voice_[v].fenv.release();
    voice_[v].aenv.release();
}

void ViperEngine::voiceKill(unsigned v) {
    Voice& vc = voice_[v];
    vc.active = vc.dying = false;
    vc.fenv = Env{};
    vc.aenv = Env{};
}

void ViperEngine::onControl() {
    cutOct_ = std::log2(p(iCutoff_));
    vibPhase_ += static_cast<std::uint32_t>(5.6f * tickSeconds() * 4294967296.0f);
    vibrato_ = 0.4f * modWheel() * modWheel() * sinPhase(vibPhase_);
    const float vol = p(iVolume_);
    setOutputGain(1.5625f * vol * vol); // unity at the default 0.8
}

void ViperEngine::voiceControl(unsigned v) {
    Voice& vc = voice_[v];
    const float env1 = vc.fenv.next(fTimes_), env2 = vc.aenv.next(aTimes_);
    if (vc.aenv.stage == Env::Stage::Idle) {
        if (vc.dying) { vc.active = false; return; } // the last ramp has reached zero
        vc.dying = true;
    }
    const bool snap = vc.snap;
    vc.snap = false;
    const auto set = [snap](Ramp& r, float goal) { if (snap) r.snap(goal); else glideTo(r, goal); };

    vc.l1 = vc.lfo1.tick(p(iL1Rate_) * vc.l1Rate, tickSeconds(), static_cast<LfoShape>(pi(iL1Shape_)), p(iL1Fade_));
    vc.l2 = vc.lfo2.tick(p(iL2Rate_), tickSeconds(), static_cast<LfoShape>(pi(iL2Shape_)));

    // Modulation slots.
    float mod[kDstCount] = {};
    const auto source = [&](int s) {
        switch (s) {
        case kSrcLfo1: return vc.l1;
        case kSrcLfo2: return vc.l2;
        case kSrcFEnv: return env1;
        case kSrcAEnv: return env2;
        case kSrcVelocity: return vc.velocity;
        case kSrcKey: return (vc.note - 60.0f) * (1.0f / 36.0f);
        case kSrcWheel: return modWheel();
        case kSrcPressure: return pressure();
        case kSrcRandom: return vc.random;
        default: return 0.0f;
        }
    };
    const auto slot = [&](int src, int dst, float amount) {
        if (dst <= kDstPitch2) amount = signedSquare(amount); // cents near the centre, octaves at the ends
        mod[dst] += amount * source(src);
    };
    slot(pi(iSrcA_), pi(iDstA_), p(iAmtA_));
    slot(pi(iSrcB_), pi(iDstB_), p(iAmtB_));
    vc.l1Rate = mod[kDstL1Rate] != 0.0f ? exp2Fast(3.0f * mod[kDstL1Rate]) : 1.0f;

    // Pitch.
    const float g = p(iGlide_);
    if (g > 0.001f && vc.pitch != vc.note) {
        const float tc = 0.0025f + 0.7f * g * g; // seconds to 63 %
        vc.pitch += (vc.note - vc.pitch) * std::min(1.0f, tickSeconds() / tc);
        if (std::fabs(vc.note - vc.pitch) < 0.002f) vc.pitch = vc.note;
    } else {
        vc.pitch = vc.note;
    }
    const float l1p = p(iL1Pitch_);
    const float pitch1 = vc.pitch + bend() + vibrato_ + vc.drift + 12.0f * l1p * l1p * vc.l1 + 24.0f * mod[kDstPitch];
    const float semi = std::floor(p(iSemi2_) + 0.5f);
    const float pitch2 = pitch1 + semi + 0.01f * p(iFine2_) + 48.0f * (signedSquare(p(iEnvOsc2_)) * env1 + mod[kDstPitch2]);

    // Waves.
    const float shift = p(iMorph_) + mod[kDstWave];
    const float pwm = 0.95f * p(iL2Pw_) * vc.l2 + mod[kDstPw];
    vc.wave1.set(p(iWave1_) + shift, p(iPw1_) + pwm, snap);
    vc.wave2.set(p(iWave2_) + shift, p(iPw2_) + pwm, snap);

    // Mixer.
    const float bal = clampf(p(iBalance_) + mod[kDstBalance], 0.0f, 1.0f);
    set(vc.g1, kMixGain * equalPower(1.0f - bal));
    set(vc.g2, kMixGain * equalPower(bal));
    const float sub = p(iSub_), noise = clampf(p(iNoise_) + mod[kDstNoise], 0.0f, 1.0f);
    set(vc.sub, kMixGain * sub * (subWave_ == 1 ? 1.15f : 0.8f));
    set(vc.noise, kMixGain * noise * noise);
    set(vc.ring, 1.4f * kMixGain * clampf(p(iRing_) + mod[kDstRing], 0.0f, 1.0f));
    const float fm = clampf(p(iFm_) + mod[kDstFm], 0.0f, 1.0f);
    set(vc.fm, fm * (0.25f + 1.15f * fm)); // turns; index 0..8.8 rad

    // Filters. Everything is in octaves until the last step.
    const float env = kFilterOctaves * p(iEnvAmt_) * env1;
    const float common = env + p(iTrack_) * (vc.pitch - 60.0f) * (1.0f / 12.0f) - 4.0f * p(iVelCut_) * (1.0f - vc.velocity) +
                         4.0f * p(iL1Cut_) * vc.l1 + 1.6f * pressure() + p(iPunch_) * vc.punch;
    const float oct1 = cutOct_ + common + kFilterOctaves * mod[kDstCutoff];
    const float oct2 = oct1 + p(iCut2_) * (1.0f / 12.0f) + kFilterOctaves * mod[kDstCut2];
    const float hz1 = exp2Fast(clampf(oct1, 4.3f, 14.3f)), hz2 = exp2Fast(clampf(oct2, 4.3f, 14.3f));
    const float reso1 = clampf(p(iReso_) + mod[kDstReso], 0.0f, 1.0f);
    const float reso2 = clampf(p(iReso2_) + mod[kDstReso], 0.0f, 1.0f);
    const float heat = clampf(p(iHeat_) + mod[kDstHeat] + 0.2f * pressure(), 0.0f, 1.0f);

    // Levels: filter balance, amplitude, unison compensation.
    const float fb = p(iFilterBal_);
    const float ga = std::min(1.0f, 2.0f - 2.0f * fb), gb = std::min(1.0f, 2.0f * fb);
    const float vel = 1.0f - p(iVelAmp_) * (1.0f - vc.velocity);
    float amp = kVoiceGain * env2 * vel * (0.4f + 0.6f * vel) * (1.0f + 1.2f * p(iPunch_) * vc.punch) *
                clampf(1.0f + mod[kDstAmp], 0.0f, 2.0f);
    vc.punch *= punchDecay_;
    static constexpr float kNorm[9] = {1.0f, 1.0f, 0.75f, 0.64f, 0.56f, 0.5f, 0.46f, 0.43f, 0.4f};
    amp *= kNorm[unison_];
    const float width = p(iWidth_);
    const bool dual = routing_ != kSerial;
    const float ud = p(iUniDetune_);
    const float spread = ud * (0.12f + 0.43f * ud); // semitones to each side, +-55 cents at full

    for (unsigned k = 0; k < unison_; ++k) {
        Lane& ln = lane_[v * unison_ + k];
        const float pos = unison_ > 1 ? 2.0f * static_cast<float>(k) / static_cast<float>(unison_ - 1) - 1.0f : 0.0f;
        const float detune = spread * pos * (1.0f + 0.09f * pos); // lopsided: beats never line up
        const float hz = noteToHz(pitch1 + detune);
        ln.f1.setHz(hz, invSampleRate());
        ln.f2.setHz(noteToHz(pitch2 + detune), invSampleRate());
        if (hyper_)
            ln.stack.set(hz, p(iPw1_), clampf(p(iWave1_) + shift, 0.0f, 1.0f), 0.0f, unison_ > 2 ? 5 : 7, invSampleRate());

        switch (type1_) {
        case 0: ln.ladder.set(hz1, reso1, invSampleRate(), kInvTick); break;
        case 1: ln.acid.set(hz1, reso1, invSampleRate(), kInvTick); break;
        default: ln.svf1.set(hz1, reso1, invSampleRate(), kInvTick); break;
        }
        if (gb > 0.0f || !rampZero(ln.bL) || !rampZero(ln.bR)) ln.svf2.set(hz2, reso2, invSampleRate(), kInvTick);
        ln.shaper.set(curve_, heat, invSampleRate(), kInvTick);

        // Pan: unison lanes fan out, chords alternate sides, and the two
        // filters move apart when they are not in series.
        const float base = unison_ > 1 ? pos : (mono_ ? 0.0f : ((v & 1u) != 0 ? 0.5f : -0.5f));
        const float centre = base * width * (dual ? 0.5f : 1.0f) + mod[kDstPan];
        const float apart = dual ? 0.6f * width : 0.0f;
        const auto pan = [](Ramp& l, Ramp& r, float position, float level) {
            const float x = 0.5f * (1.0f - clampf(position, -1.0f, 1.0f));
            glideTo(l, level * equalPower(x));
            glideTo(r, level * equalPower(1.0f - x));
        };
        pan(ln.aL, ln.aR, centre - apart, amp * ga);
        pan(ln.bL, ln.bR, centre + apart, amp * gb);
    }
}

void ViperEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& vc = voice_[v];
    const bool wantRing = !rampZero(vc.ring), wantSub = !rampZero(vc.sub), wantNoise = !rampZero(vc.noise);
    const bool want1 = wantRing || !rampZero(vc.g1), want2 = wantRing || !rampZero(vc.g2);
    const bool fmOn = !rampZero(vc.fm);
    for (unsigned k = 0; k < unison_; ++k) {
        Lane& ln = lane_[v * unison_ + k];
        float o1[kTick], o2[kTick], a[kTick], b[kTick];
        if (want1) renderOsc1(ln, vc.wave1, o1, n);
        if (want2) {
            if (sync_) {
                if (fmOn) renderOsc2<true, true>(ln, vc.wave2, vc.fm, o2, n);
                else renderOsc2<true, false>(ln, vc.wave2, vc.fm, o2, n);
            } else {
                if (fmOn) renderOsc2<false, true>(ln, vc.wave2, vc.fm, o2, n);
                else renderOsc2<false, false>(ln, vc.wave2, vc.fm, o2, n);
            }
        }
        ln.p1 += ln.f1.inc * n;

        // Mixer: `a` feeds filter 1, `b` filter 2 (only used apart in SPLIT).
        const bool split = routing_ == kSplit;
        for (unsigned i = 0; i < n; ++i) a[i] = b[i] = 0.0f;
        if (want1) { Ramp g = vc.g1; for (unsigned i = 0; i < n; ++i) a[i] = o1[i] * g.next(); }
        if (wantSub) {
            Ramp g = vc.sub;
            const unsigned shift = subWave_ == 2 ? 2u : 1u;
            PhaseInc f;
            f.inc = ln.f1.inc >> shift;
            f.rinc = ln.f1.rinc * static_cast<float>(1u << shift);
            std::uint32_t ph = ln.pSub;
            if (subWave_ == 1) for (unsigned i = 0; i < n; ++i) { a[i] += g.next() * sinPhase(ph); ph += f.inc; }
            else for (unsigned i = 0; i < n; ++i) { a[i] += g.next() * blepPulse(ph, 0x80000000u, f); ph += f.inc; }
            ln.pSub = ph;
        }
        float* second = split ? b : a;
        if (want2) { Ramp g = vc.g2; for (unsigned i = 0; i < n; ++i) second[i] += o2[i] * g.next(); }
        if (wantRing) { Ramp g = vc.ring; for (unsigned i = 0; i < n; ++i) second[i] += o1[i] * o2[i] * g.next(); }
        if (wantNoise) { Ramp g = vc.noise; for (unsigned i = 0; i < n; ++i) second[i] += ln.noise.next() * g.next(); }
        if (routing_ == kParallel) for (unsigned i = 0; i < n; ++i) b[i] = a[i];

        renderFilter1(ln, a, n);
        ln.shaper.process(a, n);
        if (routing_ == kSerial) for (unsigned i = 0; i < n; ++i) b[i] = a[i];
        const bool hearA = !rampZero(ln.aL) || !rampZero(ln.aR), hearB = !rampZero(ln.bL) || !rampZero(ln.bR);
        if (hearA) for (unsigned i = 0; i < n; ++i) { l[i] += a[i] * ln.aL.next(); r[i] += a[i] * ln.aR.next(); }
        if (hearB) {
            renderFilter2(ln, b, n);
            for (unsigned i = 0; i < n; ++i) { l[i] += b[i] * ln.bL.next(); r[i] += b[i] * ln.bR.next(); }
        }
    }
    // The lanes worked on copies of the shared ramps: advance the originals.
    const float kn = static_cast<float>(n);
    for (Ramp* g : {&vc.g1, &vc.g2, &vc.sub, &vc.noise, &vc.ring, &vc.fm}) g->value += g->inc * kn;
    vc.wave1.advance(n);
    vc.wave2.advance(n);
}

} // namespace zero
