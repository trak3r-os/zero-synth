#include "engines/chorus_poly_engine.h"

namespace zero {

using namespace dsp;

namespace {
enum PwmMode { kPwmManual, kPwmLfo, kPwmEnv };
enum EnvType { kEnvNormal, kEnvWide, kEnvInvert };
// Voice boards sit symmetrically around the centre, so any chord stays balanced.
constexpr float kPan[6] = {-0.35f, 0.35f, -0.7f, 0.7f, -1.0f, 1.0f};
// Fixed component spread of the six filters, in octaves (about +-3 %).
constexpr float kTolerance[6] = {0.021f, -0.034f, 0.043f, -0.012f, -0.040f, 0.029f};
// The first version had a 12 dB filter; its presets keep their brightness on
// the 24 dB one with a slightly higher corner.
constexpr float kSlopeTrim = 1.3f;
constexpr float kOutput = 1.35f; // one forte note lands near -15 dBFS RMS
} // namespace

ChorusPolyEngine::ChorusPolyEngine() : VaEngineBase("chorus_poly", "CHORUS POLY", EngineCategory::VirtualAnalog, kVoices) {
    using namespace chorus_param;
    info_.version = "2.0.0";
    info_.tagline = "DCO POLY + BBD CHORUS";

    section("LFO");
    iLfoRate_ = addExp(kLfoRate, "LFO RATE", 0.05f, 25.0f, 2.2f, "Hz");
    iLfoDelay_ = add(kLfoDelay, "LFO DELAY", 0.0f, 3.0f, 0.0f, "s");
    iLfoWave_ = addEnum(kLfoWave, "LFO WAVE", {"TRI", "SINE", "SQUARE", "RANDOM"}, 0);
    iVibrato_ = add(kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);

    section("DCO");
    iRange_ = addEnum(kRange, "RANGE", {"16'", "8'", "4'"}, 1);
    iWave_ = addEnum(kWave, "WAVE", {"SAW", "PULSE", "SAW+PLS"}, 2);
    iPw_ = add(kPwmBase, "PW", 0.05f, 0.95f, 0.5f);
    iPwm_ = add(kPwm, "PWM", 0.0f, 1.0f, 0.5f);
    iPwmMode_ = addEnum(kPwmMode, "PWM MODE", {"MANUAL", "LFO", "ENV"}, kPwmManual);
    iSub_ = add(kSub, "SUB", 0.0f, 1.0f, 0.25f);
    iNoise_ = add(kNoise, "NOISE", 0.0f, 1.0f, 0.0f);
    iLayer_ = add(kLayer, "LAYER", 0.0f, 1.0f, 0.0f);

    section("FILTER");
    iHpf_ = addEnum(kHpf, "HPF", {"BOOST", "FLAT", "MID", "HIGH"}, 1);
    iCutoff_ = add(kCutoff, "CUTOFF", 40.0f, 12000.0f, 2400.0f, "Hz");
    iReson_ = add(kResonance, "RESON", 0.0f, 0.9f, 0.2f);
    iFiltEnv_ = add(kFiltEnv, "FILT ENV", 0.0f, 1.0f, 0.4f);
    iEnvType_ = addEnum(kEnvType, "ENV TYPE", {"NORMAL", "WIDE", "INVERT"}, kEnvNormal);
    iLfoVcf_ = add(kLfoVcf, "LFO>VCF", 0.0f, 1.0f, 0.0f);
    iKeyTrack_ = add(kKeyTrack, "KEY TRACK", 0.0f, 1.0f, 0.0f);
    iVelVcf_ = add(kVelVcf, "VEL>VCF", 0.0f, 1.0f, 0.1f);

    section("ENV");
    iAttack_ = add(kAttack, "ATTACK", 0.001f, 2.0f, 0.01f, "s");
    iDecay_ = add(kDecay, "DECAY", 0.01f, 3.0f, 0.3f, "s");
    iSustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.8f);
    iRelease_ = add(kRelease, "RELEASE", 0.005f, 3.0f, 0.25f, "s");
    iVcaMode_ = addEnum(kVcaMode, "VCA MODE", {"ENV", "GATE"}, 0);
    iVelocity_ = add(kVelocity, "VELOCITY", 0.0f, 1.0f, 0.75f);

    section("VOICE");
    iMode_ = addEnum(kMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);
    iLayerDetune_ = add(kLayerDetune, "LAYER DT", 0.0f, 50.0f, 12.0f, "ct");
    iPorta_ = add(kPorta, "PORTA", 0.0f, 1.0f, 0.0f, "s");
    iSpread_ = add(kSpread, "SPREAD", 0.0f, 1.0f, 0.2f);
    iChorusMode_ = addEnum(kChorusMode, "CHOR MODE", {"OFF", "I", "II", "I+II"}, 1);
    iChorus_ = add(kChorus, "CHORUS", 0.0f, 1.0f, 0.7f);
    iVolume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.65f);

    // CUTOFF scales the patch's own cutoff, so it has no twin on the FILTER page.
    section("MACRO");
    iScale_ = add(kMacroCutoff, "CUTOFF", 0.0f, 1.0f, 0.8f);
    aliasMacro(kMacroPwm, "PWM", kPwm);
    aliasMacro(kMacroChorus, "CHORUS", kChorus);
    aliasMacro(kMacroRelease, "RELEASE", kRelease);
}

bool ChorusPolyEngine::onInitialize() {
    for (unsigned v = 0; v < kVoices; ++v) {
        voices_[v].env.setSampleRate(sampleRate() * kInvTick);
        voices_[v].gate.setSampleRate(sampleRate() * kInvTick);
        voices_[v].gate.setAdsr(0.0025f, 0.05f, 1.0f, 0.02f);
        voices_[v].tolerance = kTolerance[v];
    }
    lfo_.seed(11);
    noiseGen_.seed(23);
    for (Voice& x : voices_) { // the DCOs run freely: chords never start phase-aligned
        x.dco.phase = noiseGen_.nextU32();
        x.layer.phase = noiseGen_.nextU32();
    }
    chorus_.prepare(sampleRate());
    invInner_ = invSampleRate() / static_cast<float>(kOver);
    return true;
}

void ChorusPolyEngine::onReset() {
    chorus_.reset();
    decimL_.reset();
    decimR_.reset();
    hpfZ_[0] = hpfZ_[1] = 0.0f;
    hpfCoef_ = hpfCoefTarget_;
    hpfMix_.snap(hpfMixTarget_);
    float saw, pulse, sub, noise;
    mixerTargets(saw, pulse, sub, noise);
    gSaw_.snap(saw);
    gPulse_.snap(pulse);
    gSub_.snap(sub);
    gNoise_.snap(noise);
    gLayer_.snap(p(iLayer_));
    volume_.snap(kOutput * p(iVolume_));
}

void ChorusPolyEngine::onParameter(unsigned index) {
    if (index == iAttack_ || index == iDecay_ || index == iSustain_ || index == iRelease_) updateEnvelopes();
    else if (index == iMode_)
        setVoiceMode(pi(iMode_) == 0 ? VoiceMode::Poly : (pi(iMode_) == 1 ? VoiceMode::Mono : VoiceMode::Legato));
    else if (index == iHpf_) {
        // One-pole high-pass, written as x + mix * lowpass(x): mix -1 removes
        // the lows, +1.1 is the +6 dB shelf of the bass-boost position.
        static constexpr float kHz[4] = {85.0f, 85.0f, 240.0f, 720.0f};
        static constexpr float kMix[4] = {1.1f, 0.0f, -1.0f, -1.0f};
        const float g = tanPi(kHz[pi(iHpf_)] * invSampleRate());
        hpfCoefTarget_ = 2.0f * g / (1.0f + g);
        hpfMixTarget_ = kMix[pi(iHpf_)];
    }
}

void ChorusPolyEngine::updateEnvelopes() {
    // 0.8: the exponential tail is inaudible at about the time the panel shows.
    for (Voice& x : voices_) x.env.setAdsr(target(iAttack_), target(iDecay_), target(iSustain_), 0.8f * target(iRelease_));
}

void ChorusPolyEngine::mixerTargets(float& saw, float& pulse, float& sub, float& noise) const {
    const int wave = pi(iWave_);
    saw = wave == 1 ? 0.0f : (wave == 0 ? 0.62f : 0.42f);
    pulse = wave == 0 ? 0.0f : (wave == 1 ? 0.48f : 0.33f);
    sub = 0.42f * p(iSub_);
    const float layer = p(iLayer_); // more sources, same drive into the filter
    saw *= 1.0f - 0.3f * layer;
    pulse *= 1.0f - 0.3f * layer;
    noise = 0.7f * p(iNoise_) * p(iNoise_);
}

void ChorusPolyEngine::onControl() {
    offset_ = 0;
    static constexpr LfoShape kShapes[4] = {LfoShape::Triangle, LfoShape::Sine, LfoShape::Square, LfoShape::SampleHold};
    lfoValue_ = lfo_.tick(p(iLfoRate_), tickSeconds(), kShapes[pi(iLfoWave_)], p(iLfoDelay_));
    float saw, pulse, sub, noise;
    mixerTargets(saw, pulse, sub, noise);
    gSaw_.to(saw);
    gPulse_.to(pulse);
    gSub_.to(sub);
    gNoise_.to(noise);
    gLayer_.to(p(iLayer_));
    volume_.to(kOutput * p(iVolume_));
    if (gNoise_.value > 0.0f || gNoise_.inc > 0.0f)
        for (float& s : noise_) s = noiseGen_.next(); // one noise source for all voices, as in the original
    hpfCoef_ += (hpfCoefTarget_ - hpfCoef_) * 0.04f;
    hpfMix_.to(hpfMix_.value + (hpfMixTarget_ - hpfMix_.value) * 0.04f, kInvTick);
    chorus_.set(static_cast<BbdMode>(pi(iChorusMode_)), p(iChorus_), kInvTick);
}

void ChorusPolyEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    bool anyHeld = false;
    for (const Voice& x : voices_) anyHeld = anyHeld || x.held;
    if (!anyHeld && target(iLfoDelay_) > 0.0f) lfo_.startFade(); // the delay restarts after a pause, like the panel LFO

    Voice& x = voices_[v];
    x.target = static_cast<float>(note);
    if (!x.sounding || target(iPorta_) <= 0.001f) x.note = x.target;
    x.held = true;
    if (legato) return;
    x.velocity = velocity;
    if (!x.sounding) { // stolen voices keep their state: no click
        x.filter.reset();
        x.line.reset();
        x.amp.snap(0.0f);
    }
    x.sounding = true;
    x.env.noteOn();
    x.gate.noteOn();
}

void ChorusPolyEngine::voiceRelease(unsigned v) {
    voices_[v].held = false;
    voices_[v].env.noteOff();
    voices_[v].gate.noteOff();
}

void ChorusPolyEngine::voiceKill(unsigned v) {
    Voice& x = voices_[v];
    x.sounding = x.held = false;
    x.env.reset();
    x.gate.reset();
    x.filter.reset();
    x.line.reset();
    x.amp.snap(0.0f);
}

void ChorusPolyEngine::voiceControl(unsigned v) {
    Voice& x = voices_[v];
    const float env = x.env.next();
    const float gate = x.gate.next();
    const bool gated = pi(iVcaMode_) == 1;
    if (!(gated ? x.gate.active() : x.env.active())) {
        if (x.amp.value <= 0.0f) { x.sounding = false; return; }
        x.amp.to(-1.0e-9f, kInvSteps); // one more interval down to silence, then stop
        return;
    }
    const float sens = p(iVelocity_);
    x.amp.to((gated ? 0.8f * gate : env) * (1.0f - sens + sens * x.velocity), kInvSteps);

    // Pitch: exact DCO tuning, optional portamento, bend and vibrato.
    const float porta = p(iPorta_);
    x.note += (x.target - x.note) * (porta > 0.001f ? clampf(4.0f * tickSeconds() / porta, 0.0f, 1.0f) : 1.0f);
    const float vib = p(iVibrato_), wheel = modWheel();
    const float semis = bend() + lfoValue_ * (2.5f * vib * vib + 0.6f * wheel * wheel + 0.25f * pressure());
    static constexpr float kOctave[3] = {-12.0f, 0.0f, 12.0f};
    const float key = x.note + kOctave[pi(iRange_)] + semis;
    PhaseInc f;
    f.setHz(noteToHz(key) * 0.5f, invInner_);
    x.dco.inc = f.inc;
    x.dco.rinc = 0.5f * f.rinc;
    if (p(iLayer_) > 0.0f || gLayer_.value > 0.0f) {
        f.setHz(noteToHz(key + 0.01f * p(iLayerDetune_)) * 0.5f, invInner_);
        x.layer.inc = f.inc;
        x.layer.rinc = 0.5f * f.rinc;
    }

    // Pulse width. MANUAL: the PWM control offsets PW. LFO / ENV: it is the
    // modulation depth around PW.
    const float pwm = p(iPwm_);
    float width = p(iPw_);
    switch (pi(iPwmMode_)) {
    case kPwmLfo: width += 0.45f * pwm * lfoValue_; break;
    case kPwmEnv: width += 0.45f * pwm * env; break;
    default: width += 0.9f * (pwm - 0.5f); break;
    }
    const std::uint32_t w = pulseWidth(clampf(width, 0.05f, 0.95f));
    // The edge must never move faster than the ramp it is compared with.
    const std::int32_t step = static_cast<std::int32_t>(w - x.width) / static_cast<std::int32_t>(kSteps);
    const std::int32_t limit = static_cast<std::int32_t>(x.dco.inc);
    x.widthInc = step > limit ? limit : (step < -limit ? -limit : step);

    // Filter. NORMAL keeps the first version's law: up to 5x the cutoff.
    const float amount = p(iFiltEnv_);
    float cut = kSlopeTrim * p(iCutoff_) * (0.15f + 1.85f * p(iScale_));
    float oct = x.tolerance + 2.5f * p(iLfoVcf_) * lfoValue_ + p(iKeyTrack_) * (key - semis - 60.0f) * (1.0f / 12.0f) +
                2.0f * p(iVelVcf_) * (x.velocity - 0.75f) + 1.5f * pressure() + 0.8f * wheel * wheel;
    switch (pi(iEnvType_)) {
    case kEnvWide: oct += 7.0f * amount * env; break;
    case kEnvInvert: oct -= 6.0f * amount * env; break;
    default: cut *= 1.0f + 4.0f * amount * env; break;
    }
    cut *= exp2Fast(oct);
    x.filter.set(cut, p(iReson_) * (1.0f / 0.9f), invInner_, kInvSteps);

    const float turn = 0.125f * kPan[v] * p(iSpread_);
    x.gainL = sinTurnsBipolar(0.125f - turn);
    x.gainR = sinTurnsBipolar(0.125f + turn);
}

// One DCO: saw, pulse and sub are functions of a single phase, so their common
// edges cost one band-limited step. Adds to b[2..n+2) and the samples around.
void ChorusPolyEngine::renderDco(Voice::Dco& d, std::uint32_t width, std::int32_t widthInc, Mix m, float* b, unsigned n) {
    const std::uint32_t incSub = d.inc, inc = incSub << 1u, incWidth = inc - static_cast<std::uint32_t>(widthInc);
    const float rinc = d.rinc;
    std::uint32_t phase = d.phase;
    for (unsigned i = 0; i < n; ++i) {
        m.saw += m.dSaw;
        m.pulse += m.dPulse;
        m.sub += m.dSub;
        phase += incSub;
        width += static_cast<std::uint32_t>(widthInc);
        const std::uint32_t saw = phase << 1u;    // the DCO's ramp
        const std::uint32_t pulse = saw - width;  // the same ramp seen by the PWM comparator
        // Pulse = difference of two ramps, so it has no DC at any width.
        const float w = static_cast<float>(width) * (1.0f / 2147483648.0f);
        const bool subHigh = phase < 0x80000000u;
        b[i + 2] += m.saw * rawSaw(saw) + m.pulse * (pulse <= saw ? w : w - 2.0f) + (subHigh ? m.sub : -m.sub);
        if (saw < inc) // ramp reset: every wave steps at this instant
            addStep(b + i, static_cast<float>(saw) * rinc, (subHigh ? 2.0f * m.sub : -2.0f * m.sub) - 2.0f * (m.saw + m.pulse));
        if (pulse < incWidth) {
            const float t = static_cast<float>(pulse) * rinc;
            addStep(b + i, t < 1.0f ? t : 1.0f, 2.0f * m.pulse);
        }
    }
    d.phase = phase;
}

void ChorusPolyEngine::voiceRender(unsigned v, float*, float*, unsigned frames) {
    Voice& x = voices_[v];
    const unsigned n = frames * kOver;
    float b[kSteps + 4];
    x.line.begin(b);
    for (unsigned i = 3; i < n + 3; ++i) b[i] = 0.0f;
    const float at = static_cast<float>(offset_);
    Mix m{gSaw_.value + gSaw_.inc * at, gSaw_.inc, gPulse_.value + gPulse_.inc * at, gPulse_.inc,
          gSub_.value + gSub_.inc * at, gSub_.inc};
    renderDco(x.dco, x.width, x.widthInc, m, b, n);
    if (gLayer_.value > 0.0f || gLayer_.inc > 0.0f) {
        auto product = [&](const Shared& g, float& value, float& step) { // stays linear over the interval
            step = g.value * gLayer_.inc + g.inc * gLayer_.value;
            value = g.value * gLayer_.value + step * at;
        };
        Mix layer{};
        product(gSaw_, layer.saw, layer.dSaw);
        product(gPulse_, layer.pulse, layer.dPulse);
        renderDco(x.layer, x.width, x.widthInc, layer, b, n);
    }
    x.width += static_cast<std::uint32_t>(x.widthInc) * n;
    x.line.end(b, n);

    if (gNoise_.value > 0.0f) {
        float gn = gNoise_.value + gNoise_.inc * at;
        for (unsigned i = 0; i < n; ++i) b[i] += (gn += gNoise_.inc) * noise_[(offset_ + i) & (kSteps - 1u)];
    }

    LadderFilter filter = x.filter; // local copies: the whole loop runs from registers
    Ramp amp = x.amp;
    const float gl = x.gainL, gr = x.gainR;
    float* l = busL_ + offset_;
    float* r = busR_ + offset_;
    for (unsigned i = 0; i < n; ++i) {
        const float y = filter.process(b[i]) * amp.next();
        l[i] += y * gl;
        r[i] += y * gr;
    }
    x.filter = filter;
    x.amp = amp;
}

void ChorusPolyEngine::onBus(float* l, float* r, unsigned n) {
    float* bl = busL_ + offset_;
    float* br = busR_ + offset_;
    decimL_.process(bl, l, n);
    decimR_.process(br, r, n);
    for (unsigned i = 0; i < n * kOver; ++i) bl[i] = br[i] = 0.0f;
    const float a = hpfCoef_;
    float zl = hpfZ_[0], zr = hpfZ_[1];
    for (unsigned i = 0; i < n; ++i) {
        zl += (l[i] - zl) * a;
        zr += (r[i] - zr) * a;
        const float m = hpfMix_.next();
        l[i] += m * zl;
        r[i] += m * zr;
    }
    hpfZ_[0] = zl;
    hpfZ_[1] = zr;
    chorus_.process(l, r, n);
    float g = volume_.value + volume_.inc * static_cast<float>(offset_);
    const float dg = volume_.inc * static_cast<float>(kOver);
    for (unsigned i = 0; i < n; ++i) {
        g += dg;
        l[i] *= g;
        r[i] *= g;
    }
    offset_ += n * kOver;
}

} // namespace zero
