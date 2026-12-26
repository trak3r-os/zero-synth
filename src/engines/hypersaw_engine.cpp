#include "engines/hypersaw_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

namespace {

constexpr float kVoiceGain = 0.46f;
constexpr float kFilterOctaves = 7.0f;

// Trance-gate patterns: one character per sixteenth over four beats.
constexpr std::uint16_t steps(const char* text) {
    std::uint16_t bits = 0;
    for (unsigned i = 0; i < 16 && text[i] != '\0'; ++i)
        if (text[i] == 'x') bits = static_cast<std::uint16_t>(bits | (1u << i));
    return bits;
}
constexpr std::uint16_t kPatterns[] = {
    steps("xxxxxxxxxxxxxxxx"), // GATE: PUMP LEN sets how long each step stays open
    steps("xx.xx.xx.xx.xx.x"), // ROLL
    steps("x..x..x.x..x..x."), // 3-3-2
    steps("xxx.x.x.xxx.x.xx"), // RUN
};

inline float equalPower(float x) { return x * (1.0f + 0.8284f * (1.0f - x)); }
inline void glideTo(Ramp& r, float goal) {
    if (goal < 1.0e-5f && goal > -1.0e-5f) goal = 0.0f; // smoothed parameters only approach zero
    if (std::fabs(goal - r.value) < 1.0e-6f) r.snap(goal);
    else r.to(goal, VaEngineBase::kInvTick);
}
inline bool rampZero(const Ramp& r) { return r.value == 0.0f && r.inc == 0.0f; }

} // namespace

HypersawEngine::HypersawEngine() : VaEngineBase("hypersaw", "HYPERSAW", EngineCategory::VirtualAnalog, kVoices) {
    info_.tagline = "Wide trance saw stack";

    section("SAWS");
    iSaws_ = addEnum(kSaws, "SAWS", {"3", "5", "7", "9"}, 2);
    iDetune_ = add(kDetune, "DETUNE", 0.0f, 1.0f, 0.5f);
    iMix_ = add(kMix, "SAW MIX", 0.0f, 1.0f, 0.75f);
    iSpread_ = add(kSpread, "WIDTH", 0.0f, 1.0f, 0.85f);
    iNoise_ = add(kNoise, "AIR NOISE", 0.0f, 1.0f, 0.0f);
    iPhase_ = addEnum(kPhase, "PHASE", {"RANDOM", "RESET"}, 0);

    section("LAYER");
    iLayer_ = addEnum(kLayer, "LAYER", {"OFF", "SUB SINE", "SUB SQR", "OCT DOWN", "FIFTH", "OCT UP", "OCT+5TH"}, 3);
    iLayerLevel_ = add(kLayerLevel, "LYR LEVEL", 0.0f, 1.0f, 0.35f);
    iLayerDetune_ = add(kLayerDetune, "LYR DETUN", 0.0f, 1.0f, 0.4f);

    section("PITCH");
    iOctave_ = addEnum(kOctave, "OCTAVE", {"-1", "0", "+1"}, 1);
    iPitchAmt_ = add(kPitchAmt, "P.ENV AMT", -24.0f, 24.0f, 0.0f, "st");
    iPitchTime_ = addExp(kPitchTime, "P.ENV TIM", 0.004f, 2.0f, 0.06f, "s");
    iGlide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f);

    section("FILTER");
    iHpf_ = addExp(kHpf, "HP FREQ", 20.0f, 8000.0f, 160.0f, "Hz");
    iHpReso_ = add(kHpReso, "HP RESO", 0.0f, 1.0f, 0.15f);
    iCutoff_ = addExp(kCutoff, "CUTOFF", 20.0f, 18000.0f, 3200.0f, "Hz");
    iReso_ = add(kReso, "RESO", 0.0f, 1.0f, 0.15f);
    iType_ = addEnum(kType, "TYPE", {"LP24", "LP12", "BP12"}, 0);
    iDrive_ = add(kDrive, "DRIVE", 0.0f, 1.0f, 0.2f);
    iTrack_ = add(kTrack, "KEY TRACK", 0.0f, 1.0f, 0.5f);

    section("FILT ENV");
    iEnvAmt_ = add(kEnvAmt, "ENV>FILT", -1.0f, 1.0f, 0.25f);
    iFAttack_ = addExp(kFAttack, "F.ATTACK", 0.0005f, 8.0f, 0.001f, "s");
    iFDecay_ = addExp(kFDecay, "F.DECAY", 0.004f, 12.0f, 0.8f, "s");
    iFSustain_ = add(kFSustain, "F.SUSTAIN", 0.0f, 1.0f, 0.4f);
    iFRelease_ = addExp(kFRelease, "F.RELEASE", 0.004f, 12.0f, 0.5f, "s");
    iVelCut_ = add(kVelCut, "VEL>FILT", 0.0f, 1.0f, 0.3f);

    section("AMP ENV");
    iAttack_ = addExp(kAttack, "ATTACK", 0.0005f, 8.0f, 0.002f, "s");
    iDecay_ = addExp(kDecay, "DECAY", 0.004f, 12.0f, 1.0f, "s");
    iSustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.85f);
    iRelease_ = addExp(kRelease, "RELEASE", 0.004f, 12.0f, 0.45f, "s");
    iPunch_ = add(kPunch, "PUNCH", 0.0f, 1.0f, 0.3f);
    iVelAmp_ = add(kVelAmp, "VEL>AMP", 0.0f, 1.0f, 0.5f);

    section("LFO");
    iLfoRate_ = addExp(kLfoRate, "LFO RATE", 0.02f, 40.0f, 5.2f, "Hz");
    iLfoShape_ = addEnum(kLfoShape, "LFO SHAPE", {"SINE", "TRIANGLE", "SAW UP", "SAW DOWN", "SQUARE", "S&H", "DRIFT"}, 0);
    iLfoFade_ = add(kLfoFade, "LFO FADE", 0.0f, 4.0f, 0.0f, "s");
    iLfoPitch_ = add(kLfoPitch, "LFO>PITCH", 0.0f, 1.0f, 0.0f);
    iLfoCut_ = add(kLfoCut, "LFO>FILT", -1.0f, 1.0f, 0.0f);
    iLfoDetune_ = add(kLfoDetune, "LFO>DETUN", 0.0f, 1.0f, 0.0f);
    iLfoPan_ = add(kLfoPan, "LFO>PAN", 0.0f, 1.0f, 0.0f);

    section("PUMP");
    iPump_ = add(kPump, "PUMP", 0.0f, 1.0f, 0.0f);
    iPumpRate_ = addExp(kPumpRate, "PUMP RATE", 0.25f, 8.0f, 2.2f, "Hz");
    iPumpMode_ = addEnum(kPumpMode, "PUMP MODE", {"DUCK", "GATE", "ROLL", "3-3-2", "RUN"}, 0);
    iPumpShape_ = add(kPumpShape, "PUMP LEN", 0.0f, 1.0f, 0.5f);
    iPumpCut_ = add(kPumpCut, "PUMP>FILT", 0.0f, 1.0f, 0.0f);
    iPumpSync_ = addEnum(kPumpSync, "PUMP TRIG", {"FREE", "KEY"}, 0);

    section("VOICE");
    iPlayMode_ = addEnum(kPlayMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);
    iVolume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    aliasMacro(21, "CUTOFF", kCutoff);
    aliasMacro(22, "RESO", kReso);
    aliasMacro(23, "DETUNE", kDetune);
    aliasMacro(24, "PUMP", kPump);
}

void HypersawEngine::onReset() {
    rng_.seed(0x2C9A71u);
    vibPhase_ = pumpPhase_ = 0;
    pumpStep_ = 0;
    duck_ = 0.0f;
    pumpRamp_.snap(1.0f);
}

void HypersawEngine::onParameter(unsigned index) {
    if (index == iSaws_) saws_ = 3u + 2u * static_cast<unsigned>(std::clamp(pi(iSaws_), 0, 3));
    else if (index == iPhase_) resetPhase_ = pi(iPhase_) == 1;
    else if (index == iLayer_) layerKind_ = pi(iLayer_);
    else if (index == iType_) {
        type_ = pi(iType_);
        for (Voice& vc : voice_) { vc.ladder.reset(); vc.svf.reset(); } // no stale resonance when it comes back
    } else if (index == iPumpMode_) pumpMode_ = pi(iPumpMode_);
    else if (index == iPumpSync_) pumpKey_ = pi(iPumpSync_) == 1;
    else if (index == iPlayMode_) {
        const int m = pi(iPlayMode_);
        mono_ = m != 0;
        legato_ = m == 2;
        setVoiceMode(static_cast<VoiceMode>(m));
    } else if (index >= iFAttack_ && index <= iFRelease_) {
        for (Voice& vc : voice_) {
            vc.fenv.setSampleRate(1.0f / tickSeconds());
            vc.fenv.setAdsr(target(iFAttack_), target(iFDecay_), target(iFSustain_), target(iFRelease_));
        }
    } else if (index >= iAttack_ && index <= iRelease_) {
        for (Voice& vc : voice_) {
            vc.aenv.setSampleRate(1.0f / tickSeconds());
            vc.aenv.setAdsr(target(iAttack_), target(iDecay_), target(iSustain_), target(iRelease_));
        }
    }
}

// --- pump --------------------------------------------------------------------

float HypersawEngine::pumpGain() {
    const std::uint32_t before = pumpPhase_;
    pumpPhase_ += static_cast<std::uint32_t>(clampf(p(iPumpRate_) * tickSeconds(), 0.0f, 0.4f) * 4294967296.0f);
    if (pumpPhase_ < before) ++pumpStep_; // one beat
    const float len = p(iPumpShape_);
    float goal = 0.0f; // gain reduction
    if (pumpMode_ == 0) {
        // Ducking: down on the beat, back along an S-curve like a compressor
        // keyed by a kick drum.
        const float t = static_cast<float>(pumpPhase_ >> 1u) * (1.0f / 2147483648.0f) / (0.25f + 0.7f * len);
        if (t < 1.0f) goal = 1.0f - t * t * (3.0f - 2.0f * t);
    } else {
        const unsigned step = ((pumpStep_ & 3u) << 2u) | (pumpPhase_ >> 30u);
        const float t = static_cast<float>((pumpPhase_ << 2u) >> 1u) * (1.0f / 2147483648.0f);
        const bool open = ((kPatterns[pumpMode_ - 1] >> step) & 1u) != 0 && t < 0.2f + 0.8f * len;
        goal = open ? 0.0f : 1.0f;
    }
    duck_ += (goal - duck_) * 0.22f; // 1.5 ms: tight, without clicks
    return 1.0f - p(iPump_) * duck_;
}

void HypersawEngine::onControl() {
    cutOct_ = std::log2(p(iCutoff_));
    hpfOct_ = std::log2(p(iHpf_));
    vibPhase_ += static_cast<std::uint32_t>(5.6f * tickSeconds() * 4294967296.0f);
    vibrato_ = 0.4f * modWheel() * modWheel() * sinPhase(vibPhase_);
    pitchDecay_ = exp2Fast(-1.4427f * tickSeconds() / (0.3f * p(iPitchTime_)));
    punchDecay_ = exp2Fast(-1.4427f * tickSeconds() / 0.010f);
    glideTo(pumpRamp_, pumpGain());
    const float vol = p(iVolume_);
    setOutputGain(1.5625f * vol * vol); // unity at the default 0.8
}

void HypersawEngine::onBus(float* l, float* r, unsigned n) {
    if (pumpRamp_.value == 1.0f && pumpRamp_.inc == 0.0f) return;
    for (unsigned i = 0; i < n; ++i) {
        const float g = pumpRamp_.next();
        l[i] *= g;
        r[i] *= g;
    }
}

// --- voices ------------------------------------------------------------------

void HypersawEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    // Unsmoothed values: a setting sent together with the note belongs to this note.
    Voice& vc = voice_[v];
    const bool wasActive = vc.active;
    const bool slide = target(iGlide_) > 0.001f && (!legato_ || legato);
    if (pumpKey_ && std::none_of(std::begin(voice_), std::end(voice_), [](const Voice& o) { return o.active; })) {
        pumpPhase_ = 0;
        pumpStep_ = 0;
        duck_ = pumpMode_ == 0 ? 1.0f : 0.0f;
        pumpRamp_.snap(1.0f - p(iPump_) * duck_);
    }
    vc.note = static_cast<float>(note);
    if (!slide) vc.pitch = vc.note;
    else if (!wasActive || !mono_) vc.pitch = lastPitch_;
    lastPitch_ = vc.note;
    vc.active = true;
    vc.dying = false;
    if (legato && wasActive && vc.aenv.active() && !vc.aenv.releasing()) return;

    vc.velocity = velocity;
    vc.fenv.noteOn();
    vc.aenv.noteOn();
    vc.pitchEnv = 1.0f;
    vc.punch = 1.0f;
    vc.lfo.startFade();
    if (mono_) vc.lfo.retrigger();
    if (wasActive) return; // stolen or retriggered: phases and levels continue, no click

    vc.snap = true;
    vc.fenv.reset();
    vc.aenv.reset();
    vc.fenv.noteOn();
    vc.aenv.noteOn();
    if (!mono_) {
        vc.lfo.seed(rng_.nextU32());
        vc.lfo.retrigger(rng_.nextU32());
    }
    if (resetPhase_) { // all saws start together: a hard, identical "zap" on every note
        for (auto& ph : vc.stack.phase) ph = 0x80000000u;
        for (auto& ph : vc.layer.phase) ph = 0x80000000u;
        vc.sub.phase = 0;
    } else { // where free-running oscillators would be
        vc.stack.randomize(rng_);
        vc.layer.randomize(rng_);
        vc.sub.phase = rng_.nextU32();
    }
    vc.noise.seed(rng_.nextU32());
    vc.hpf.reset();
    vc.svf.reset();
    vc.ladder.reset();
    vc.gL.snap(0.0f);
    vc.gR.snap(0.0f);
}

void HypersawEngine::voiceRelease(unsigned v) {
    voice_[v].fenv.noteOff();
    voice_[v].aenv.noteOff();
}

void HypersawEngine::voiceKill(unsigned v) {
    voice_[v].active = voice_[v].dying = false;
    voice_[v].fenv.reset();
    voice_[v].aenv.reset();
}

void HypersawEngine::voiceControl(unsigned v) {
    Voice& vc = voice_[v];
    const float env1 = vc.fenv.next(), env2 = vc.aenv.next();
    if (!vc.aenv.active()) {
        if (vc.dying) { vc.active = false; return; } // the last ramp has reached zero
        vc.dying = true;
    }
    const bool snap = vc.snap;
    vc.snap = false;
    const auto set = [snap](Ramp& r, float goal) { if (snap) r.snap(goal); else glideTo(r, goal); };
    const float lfo = vc.lfo.tick(p(iLfoRate_), tickSeconds(), static_cast<LfoShape>(pi(iLfoShape_)), p(iLfoFade_));

    // Pitch.
    const float g = p(iGlide_);
    if (g > 0.001f && vc.pitch != vc.note) {
        vc.pitch += (vc.note - vc.pitch) * std::min(1.0f, tickSeconds() / (0.0025f + 0.7f * g * g));
        if (std::fabs(vc.note - vc.pitch) < 0.002f) vc.pitch = vc.note;
    } else {
        vc.pitch = vc.note;
    }
    const float lp = p(iLfoPitch_);
    const float octave = 12.0f * static_cast<float>(pi(iOctave_) - 1);
    const float pitch = vc.pitch + octave + bend() + vibrato_ + 12.0f * lp * lp * lfo + p(iPitchAmt_) * vc.pitchEnv;
    vc.pitchEnv *= pitchDecay_;

    // Oscillators.
    const float hz = noteToHz(pitch);
    const float spread = p(iSpread_);
    vc.stack.set(hz, clampf(p(iDetune_) + 0.35f * p(iLfoDetune_) * lfo, 0.0f, 1.0f), p(iMix_), spread, saws_, invSampleRate());
    const float level = layerKind_ == kLayerOff ? 0.0f : p(iLayerLevel_);
    set(vc.layerGain, 1.1f * level);
    if (layerKind_ >= kLayerOctDown) {
        static constexpr float kRatio[] = {0.5f, 1.498307f, 2.0f, 2.996614f}; // -12, +7, +12, +19 semitones
        vc.layer.set(hz * kRatio[layerKind_ - kLayerOctDown], p(iLayerDetune_), 0.7f, spread, 5, invSampleRate());
    } else {
        vc.sub.f.setHz(hz * 0.5f, invSampleRate());
    }
    const float air = p(iNoise_);
    set(vc.noiseGain, 0.5f * air * air);

    // Filters, in octaves until the last step. The high-pass always follows
    // the key: it removes the rumble the detuned stack makes below the note.
    const float keyOct = (vc.pitch + octave - 60.0f) * (1.0f / 12.0f);
    const float oct = cutOct_ + kFilterOctaves * p(iEnvAmt_) * env1 + p(iTrack_) * keyOct -
                      4.0f * p(iVelCut_) * (1.0f - vc.velocity) + 4.0f * p(iLfoCut_) * lfo + 1.6f * pressure() +
                      p(iPunch_) * vc.punch - 5.0f * p(iPumpCut_) * duck_;
    const float cut = exp2Fast(clampf(oct, 4.3f, 14.3f));
    vc.hpf.set(exp2Fast(clampf(hpfOct_ + keyOct, 4.0f, 13.5f)), p(iHpReso_), invSampleRate(), kInvTick);
    const float d = p(iDrive_);
    const float drive = 0.6f + d * (1.4f + 4.0f * d);
    if (type_ == 0) vc.ladder.set(cut, p(iReso_), drive, invSampleRate(), kInvTick);
    else vc.svf.set(cut, p(iReso_), invSampleRate(), kInvTick);
    set(vc.drive, drive);

    // Amplitude and pan.
    const float vel = 1.0f - p(iVelAmp_) * (1.0f - vc.velocity);
    const float amp = kVoiceGain * env2 * vel * (0.4f + 0.6f * vel) * (1.0f + 1.0f * p(iPunch_) * vc.punch) *
                      (type_ == 2 ? 2.2f : 1.0f) / (0.45f + 0.55f * drive);
    vc.punch *= punchDecay_;
    const float x = 0.5f * (1.0f - clampf(p(iLfoPan_) * lfo, -1.0f, 1.0f));
    glideTo(vc.gL, amp * 1.4142f * equalPower(x));
    glideTo(vc.gR, amp * 1.4142f * equalPower(1.0f - x));
}

void HypersawEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& vc = voice_[v];
    float a[kTick] = {}, b[kTick] = {};
    vc.stack.addStereo(a, b, n, 1.0f);
    if (!rampZero(vc.layerGain)) {
        if (layerKind_ >= kLayerOctDown) {
            float c[kTick] = {}, d[kTick] = {};
            vc.layer.addStereo(c, d, n, 1.0f);
            for (unsigned i = 0; i < n; ++i) {
                const float g = vc.layerGain.next();
                a[i] += c[i] * g;
                b[i] += d[i] * g;
            }
        } else {
            for (unsigned i = 0; i < n; ++i) {
                const float s = layerKind_ == kLayerSubSine ? vc.sub.sine() : 0.6f * vc.sub.pulse(0x80000000u);
                const float g = 0.75f * vc.layerGain.next() * s; // centred: the low end stays mono
                a[i] += g;
                b[i] += g;
            }
        }
    }
    if (!rampZero(vc.noiseGain)) {
        for (unsigned i = 0; i < n; ++i) {
            const float g = vc.noiseGain.next();
            a[i] += g * vc.noise.next();
            b[i] += g * vc.noise.next();
        }
    }
    // Resonant high-pass, skipped when it sits at the bottom of its range.
    if (hpfOct_ > 4.36f) vc.hpf.process<SvfMode::Hp>(a, b, n);
    if (type_ == 0) {
        vc.ladder.process(a, b, n);
    } else {
        for (unsigned i = 0; i < n; ++i) {
            const float d = vc.drive.next();
            a[i] = satCubic(a[i] * d);
            b[i] = satCubic(b[i] * d);
        }
        if (type_ == 1) vc.svf.process<SvfMode::Lp>(a, b, n);
        else vc.svf.process<SvfMode::Bp>(a, b, n);
    }
    for (unsigned i = 0; i < n; ++i) {
        l[i] += a[i] * vc.gL.next();
        r[i] += b[i] * vc.gR.next();
    }
}

} // namespace zero
