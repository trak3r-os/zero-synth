#include "engines/acid_engine.h"

namespace zero {

using namespace dsp;

namespace {
enum DriveType { kWarm, kBite, kFuzz, kFold };
constexpr float kOutput = 2.6f;
constexpr float kTubeBias = 0.35f; // asymmetry of the WARM stage: adds even harmonics
} // namespace

AcidEngine::AcidEngine() : VaEngineBase("acid", "ACID", EngineCategory::VirtualAnalog, 1) {
    info_.tagline = "SQUELCH BASS MACHINE";

    section("OSC");
    iWave_ = add(1, "WAVE", 0.0f, 1.0f, 0.0f); // 0 saw .. 1 square
    iPw_ = add(2, "PW", 0.1f, 0.9f, 0.5f);
    iOctave_ = addEnum(3, "OCTAVE", {"-2", "-1", "0", "+1"}, 2);
    iSub_ = add(4, "SUB", 0.0f, 1.0f, 0.0f);
    iSubOct_ = addEnum(5, "SUB OCT", {"-1", "-2"}, 0);
    iOsc2_ = add(6, "OSC 2", 0.0f, 1.0f, 0.0f);
    iInterval_ = addEnum(7, "O2 PITCH", {"-12", "0", "+5", "+7", "+12", "+19"}, 1);
    iDetune_ = add(8, "DETUNE", 0.0f, 60.0f, 9.0f, "ct");

    section("FILTER");
    iCutoff_ = addExp(9, "CUTOFF", 40.0f, 10000.0f, 330.0f, "Hz");
    iReson_ = add(10, "RESON", 0.0f, 1.0f, 0.78f);
    iEnvMod_ = add(11, "ENV MOD", 0.0f, 1.0f, 0.55f);
    iType_ = addEnum(12, "TYPE", {"DIODE 18", "LADDER 24"}, 0);
    iKeyTrack_ = add(13, "KEY TRACK", 0.0f, 1.0f, 0.2f);
    iPush_ = add(14, "PUSH", 0.0f, 1.0f, 0.15f);

    section("ENV");
    iAttack_ = addExp(15, "ATTACK", 0.001f, 0.5f, 0.002f, "s");
    iDecay_ = addExp(16, "DECAY", 0.05f, 5.0f, 0.6f, "s");
    iAmpDecay_ = addExp(17, "AMP DECAY", 0.05f, 10.0f, 4.0f, "s");
    iSustain_ = add(18, "SUSTAIN", 0.0f, 1.0f, 0.3f);
    iRelease_ = addExp(19, "RELEASE", 0.005f, 3.0f, 0.03f, "s");

    section("ACCENT");
    iAccent_ = add(25, "ACCENT", 0.0f, 1.0f, 0.6f);
    iAccDecay_ = addExp(26, "ACC DECAY", 0.05f, 2.0f, 0.3f, "s");
    iAccVel_ = add(27, "ACC FROM", 0.3f, 0.95f, 0.7f); // velocity where the accent starts
    iSlide_ = addExp(28, "SLIDE", 0.01f, 0.6f, 0.06f, "s");

    section("DRIVE");
    iDriveType_ = addEnum(29, "DRV TYPE", {"WARM", "BITE", "FUZZ", "FOLD"}, 0);
    iDrive_ = add(30, "DRIVE", 0.0f, 1.0f, 0.25f);
    iTone_ = addExp(31, "TONE", 800.0f, 16000.0f, 9000.0f, "Hz");
    iVolume_ = add(37, "VOLUME", 0.0f, 1.0f, 0.7f);

    section("LFO");
    iLfoRate_ = addExp(33, "LFO RATE", 0.05f, 25.0f, 3.0f, "Hz");
    iLfoWave_ = addEnum(34, "LFO WAVE", {"TRI", "SAW", "SQUARE", "RANDOM"}, 0);
    iLfoVcf_ = add(35, "LFO>VCF", 0.0f, 1.0f, 0.0f);
    iLfoPitch_ = add(36, "LFO>PITCH", 0.0f, 1.0f, 0.0f);

    aliasMacro(21, "CUTOFF", 9);
    aliasMacro(22, "RESON", 10);
    aliasMacro(23, "ENV MOD", 11);
    aliasMacro(24, "DECAY", 16);
    setVoiceMode(VoiceMode::Legato);
}

bool AcidEngine::onInitialize() {
    const float invOver = invSampleRate() / static_cast<float>(kOver);
    filterEnv_.setSampleRate(sampleRate() * kInvTick);
    ampEnv_.setSampleRate(sampleRate() * kInvTick);
    preCut_.setHz(260.0f, invOver);
    lowKeep_.setHz(110.0f, invOver);
    // Charge ~25 ms, drain ~230 ms: at sixteenth notes about half is left for the next accent.
    sweepUp_ = 1.0f - exp2Fast(-1.4427f * tickSeconds() / 0.025f);
    sweepDown_ = 1.0f - exp2Fast(-1.4427f * tickSeconds() / 0.23f);
    lfo_.seed(5);
    return true;
}

void AcidEngine::onReset() {
    diode_.reset();
    ladder_.reset();
    line_.reset();
    decimator_.reset();
    preCut_.reset();
    lowKeep_.reset();
    tone_[0].reset();
    tone_[1].reset();
    sweep_ = 0.0f;
    primed_ = false;
}

void AcidEngine::onParameter(unsigned index) {
    if (index == iAttack_ || index == iAmpDecay_ || index == iSustain_ || index == iRelease_)
        ampEnv_.setAdsr(target(iAttack_), target(iAmpDecay_), target(iSustain_), target(iRelease_));
}

void AcidEngine::onControl() {
    static constexpr LfoShape kShapes[4] = {LfoShape::Triangle, LfoShape::SawDown, LfoShape::Square, LfoShape::SampleHold};
    lfoValue_ = lfo_.tick(p(iLfoRate_), tickSeconds(), kShapes[pi(iLfoWave_)]);

    const float wave = p(iWave_), sub = p(iSub_), second = p(iOsc2_);
    // Keep the mix near unity: adding layers must not change how hard the filter is hit.
    const float norm = 0.8f / (1.0f + 0.45f * sub + 0.55f * second);
    const float saw = norm * (1.0f - wave), pulse = norm * 0.72f * wave;
    const float sub1 = pi(iSubOct_) == 0 ? 0.8f * norm * sub : 0.0f, sub2 = pi(iSubOct_) == 1 ? 0.8f * norm * sub : 0.0f;
    const float push = p(iPush_), drive = p(iDrive_);
    const float gain = 1.0f + 4.0f * drive + 26.0f * drive * drive * drive;
    const float mix = clampf(drive * 8.0f, 0.0f, 1.0f);
    const float in = 1.0f + 5.0f * push * push;
    // Distortion raises everything quiet; give back half of it so DRIVE stays playable.
    const float volume = kOutput * p(iVolume_) * (1.0f - 0.5f * drive);
    if (primed_) {
        gSaw_.to(saw, kInvOver);
        gPulse_.to(pulse, kInvOver);
        gSub1_.to(sub1, kInvOver);
        gSub2_.to(sub2, kInvOver);
        gOsc2_.to(norm * second, kInvOver);
        push_.to(in, kInvOver);
        driveGain_.to(gain, kInvOver);
        driveMix_.to(mix, kInvOver);
        volume_.to(volume, kInvTick);
    } else {
        gSaw_.snap(saw);
        gPulse_.snap(pulse);
        gSub1_.snap(sub1);
        gSub2_.snap(sub2);
        gOsc2_.snap(norm * second);
        push_.snap(in);
        driveGain_.snap(gain);
        driveMix_.snap(mix);
        volume_.snap(volume);
        primed_ = true;
    }
    const float tone = p(iTone_);
    tone_[0].setHz(tone, invSampleRate() / static_cast<float>(kOver));
    tone_[1].a = tone_[0].a;
}

void AcidEngine::voiceStart(unsigned, int note, float velocity, bool legato) {
    targetNote_ = static_cast<float>(note);
    velocity_ = velocity;
    const float from = target(iAccVel_);
    accent_ = target(iAccent_) * clampf((velocity - from) / (1.0f - from), 0.0f, 1.0f);
    sliding_ = legato && sounding_;
    if (sliding_) return; // slide: the pitch glides, the envelopes keep running
    note_ = targetNote_;
    if (!sounding_) {
        sounding_ = true;
        amp_.snap(0.0f);
        line_.reset();
        diode_.reset();
        ladder_.reset();
    }
    filterEnv_.noteOn();
    ampEnv_.noteOn();
}

void AcidEngine::voiceRelease(unsigned) { ampEnv_.noteOff(); } // the filter envelope runs on, as in the original

void AcidEngine::voiceKill(unsigned) {
    sounding_ = sliding_ = false;
    filterEnv_.reset();
    ampEnv_.reset();
    amp_.snap(0.0f);
}

void AcidEngine::voiceControl(unsigned) {
    // Envelopes. An accented note gets the short decay.
    const float decay = lerp(target(iDecay_), target(iAccDecay_) < target(iDecay_) ? target(iAccDecay_) : target(iDecay_), accent_);
    filterEnv_.setAdsr(target(iAttack_), decay, 0.0f, decay);
    const float env = filterEnv_.next();
    const float level = ampEnv_.next();
    const float charge = accent_ * env;
    sweep_ += (charge - sweep_) * (charge > sweep_ ? sweepUp_ : sweepDown_);
    if (ampEnv_.active()) {
        amp_.to(level * (0.45f + 0.35f * velocity_) * (1.0f + 0.9f * accent_ * env) * (1.0f + 0.3f * pressure()), kInvOver);
    } else {
        if (amp_.value <= 0.0f) { sounding_ = false; return; }
        amp_.to(-1.0e-9f, kInvOver);
    }

    // Pitch. The slide is an RC curve that arrives after about SLIDE seconds.
    if (sliding_) {
        note_ += (targetNote_ - note_) * (1.0f - exp2Fast(-1.4427f * 3.0f * tickSeconds() / target(iSlide_)));
        if (targetNote_ - note_ < 0.005f && note_ - targetNote_ < 0.005f) { note_ = targetNote_; sliding_ = false; }
    }
    const float depth = p(iLfoPitch_);
    const float key = note_ + 12.0f * static_cast<float>(pi(iOctave_) - 2) + bend() + 12.0f * depth * depth * lfoValue_;
    const float invOver = invSampleRate() / static_cast<float>(kOver);
    PhaseInc f;
    f.setHz(0.25f * noteToHz(key), invOver);
    inc_ = f.inc;
    rinc_ = 0.25f * f.rinc;
    static constexpr float kInterval[6] = {-12.0f, 0.0f, 5.0f, 7.0f, 12.0f, 19.0f};
    f.setHz(noteToHz(key + kInterval[pi(iInterval_)] + 0.01f * p(iDetune_)), invOver);
    inc2_ = f.inc;
    rinc2_ = f.rinc;
    width_ = pulseWidth(p(iPw_));

    // Filter. More ENV MOD also lowers the resting point, as in the original.
    const float mod = p(iEnvMod_), wheel = modWheel();
    float reson = p(iReson_);
    const float oct = mod * (6.0f * env - 0.9f) + sweep_ * (1.1f + 1.7f * reson) + p(iKeyTrack_) * (key - 48.0f) * (1.0f / 12.0f) +
                      3.0f * p(iLfoVcf_) * lfoValue_ + 3.0f * wheel + 1.5f * pressure();
    const float cutoff = clampf(p(iCutoff_) * exp2Fast(oct), 30.0f, 15000.0f);
    reson = clampf(reson + 0.08f * sweep_, 0.0f, 1.0f);
    if (pi(iType_) == 0) diode_.set(cutoff, reson, invOver, kInvOver);
    else ladder_.set(cutoff, reson, invOver, kInvOver);
}

void AcidEngine::renderOscillators(float* b, unsigned m) {
    line_.begin(b);
    Ramp gs = gSaw_, gp = gPulse_, s1 = gSub1_, s2 = gSub2_, g2 = gOsc2_;
    std::uint32_t phase = phase_, phase2 = phase2_;
    const std::uint32_t incQ = inc_, inc = incQ << 2u, width = width_, inc2 = inc2_;
    const float rinc = rinc_, rinc2 = rinc2_;
    const float w = static_cast<float>(width) * (1.0f / 2147483648.0f);
    for (unsigned i = 0; i < m; ++i) {
        b[i + 3] = 0.0f;
        const float saw = gs.next(), pul = gp.next(), a = s1.next(), c = s2.next(), o2 = g2.next();
        phase += incQ;
        phase2 += inc2;
        const std::uint32_t ramp = phase << 2u, late = ramp - width;
        const bool high1 = (phase & 0x40000000u) == 0u, high2 = phase < 0x80000000u;
        b[i + 2] += saw * rawSaw(ramp) + pul * (late <= ramp ? w : w - 2.0f) + (high1 ? a : -a) + (high2 ? c : -c) +
                    o2 * rawSaw(phase2);
        if (ramp < inc) {
            float h = (high1 ? 2.0f * a : -2.0f * a) - 2.0f * (saw + pul);
            if (high1) h += high2 ? 2.0f * c : -2.0f * c; // the -2 sub only moves on every second reset
            addStep(b + i, static_cast<float>(ramp) * rinc, h);
        }
        if (late < inc) addStep(b + i, static_cast<float>(late) * rinc, 2.0f * pul);
        if (phase2 < inc2) addStep(b + i, static_cast<float>(phase2) * rinc2, -2.0f * o2);
    }
    phase_ = phase;
    phase2_ = phase2;
    gSaw_ = gs; gPulse_ = gp; gSub1_ = s1; gSub2_ = s2; gOsc2_ = g2;
    line_.end(b, m);
}

void AcidEngine::renderFilter(float* b, unsigned m) {
    Ramp amp = amp_, push = push_;
    if (pi(iType_) == 0) {
        DiodeLadder f = diode_;
        for (unsigned i = 0; i < m; ++i) b[i] = 0.75f * f.process(1.5f * satCubic(b[i] * push.next())) * amp.next();
        diode_ = f;
    } else {
        LadderFilter f = ladder_;
        for (unsigned i = 0; i < m; ++i) b[i] = 0.68f * f.process(b[i] * push.next()) * amp.next();
        ladder_ = f;
    }
    amp_ = amp;
    push_ = push;
}

void AcidEngine::renderDrive(float* b, unsigned m) {
    Ramp gain = driveGain_, mix = driveMix_;
    if (mix.value > 0.0f || mix.inc > 0.0f) {
        OnePole pre = preCut_, low = lowKeep_;
        switch (pi(iDriveType_)) {
        case kWarm: { // asymmetric tube stage
            const float rest = tanhFast(kTubeBias);
            for (unsigned i = 0; i < m; ++i) {
                const float x = b[i], y = 0.45f * (tanhFast(0.8f * gain.next() * x + kTubeBias) - rest);
                b[i] = x + (y - x) * mix.next();
            }
            break;
        }
        case kBite: // treble boost into a hard clipper: cuts through
            for (unsigned i = 0; i < m; ++i) {
                const float x = b[i], h = pre.hp(x);
                const float y = 0.34f * satCubic(gain.next() * (0.5f * x + 1.3f * h)) + 0.35f * low.lp(x);
                b[i] = x + (y - x) * mix.next();
            }
            break;
        case kFuzz: { // two cascaded stages, both off centre
            const float rest = satCubic(2.4f * satCubic(-0.45f) + 0.7f); // silence stays at zero
            for (unsigned i = 0; i < m; ++i) {
                const float x = b[i], h = pre.hp(x) + 0.4f * x;
                const float s = satCubic(2.0f * gain.next() * h - 0.45f);
                const float y = 0.28f * (satCubic(2.4f * s + 0.7f) - rest) + 0.35f * low.lp(x);
                b[i] = x + (y - x) * mix.next();
            }
            break;
        }
        default: // sine folder: metallic, vocal
            for (unsigned i = 0; i < m; ++i) {
                const float x = b[i];
                const float turns = 0.2f * (0.4f + 0.45f * gain.next()) * clampf(x, -1.5f, 1.5f);
                const float y = 0.38f * sinPhase(static_cast<std::uint32_t>(static_cast<std::int32_t>(turns * 268435456.0f)) << 4u) +
                                0.3f * low.lp(x);
                b[i] = x + (y - x) * mix.next();
            }
            break;
        }
        preCut_ = pre;
        lowKeep_ = low;
    }
    driveGain_ = gain;
    driveMix_ = mix;
    OnePole t0 = tone_[0], t1 = tone_[1];
    for (unsigned i = 0; i < m; ++i) b[i] = t1.lp(t0.lp(b[i]));
    tone_[0] = t0;
    tone_[1] = t1;
}

void AcidEngine::voiceRender(unsigned, float* l, float* r, unsigned n) {
    float b[kMaxOver + 4], out[kTick];
    const unsigned m = n * kOver;
    renderOscillators(b, m);
    renderFilter(b, m);
    renderDrive(b, m);
    decimator_.process(b, out, n);
    for (unsigned i = 0; i < n; ++i) {
        const float y = out[i] * volume_.next();
        l[i] += y;
        r[i] += y;
    }
}

} // namespace zero
