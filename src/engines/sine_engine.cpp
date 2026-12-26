#include "engines/sine_engine.h"

namespace zero {

using namespace dsp;

namespace {
constexpr float kGain = 0.46f;    // one full-velocity voice at VOLUME 0.8, centre pan: 0.26 peak
constexpr float kMaxWidth = 9.0f; // cents between the two sides at WIDTH 1
} // namespace

SineEngine::SineEngine() : VaEngineBase("sine", "SINE", EngineCategory::Oscillator, 8) {
    using namespace sine_param;
    info_.version = "1.0.0";
    info_.tagline = "Subs, organs, sines";

    section("PARTIALS");
    sub_ = add(kSub, "SUB 16'", 0.0f, 1.0f, 0.0f);
    fifth_ = add(kFifth, "5TH 5 1/3", 0.0f, 1.0f, 0.0f);
    fund_ = add(kFund, "FUND 8'", 0.0f, 1.0f, 1.0f);
    h2_ = add(kH2, "HARM 2 4'", 0.0f, 1.0f, 0.0f);
    h3_ = add(kH3, "HARM 3", 0.0f, 1.0f, 0.0f);
    h4_ = add(kH4, "HARM 4 2'", 0.0f, 1.0f, 0.0f);
    h6_ = add(kH6, "HARM 6", 0.0f, 1.0f, 0.0f);
    h8_ = add(kH8, "HARM 8 1'", 0.0f, 1.0f, 0.0f);
    section("SHAPE");
    shape_ = add(kShape, "SHAPE", -1.0f, 1.0f, 0.0f);          // - tube warmth, + sine folding
    color_ = add(kColor, "COLOR", -1.0f, 1.0f, 0.0f);          // - towards the sub, + upper harmonics
    shapeEnv_ = add(kMacro6, "ENV>SHAPE", -1.0f, 1.0f, 0.0f);
    velShape_ = add(kMacro8, "VEL>SHAPE", -1.0f, 1.0f, 0.0f);
    modDecay_ = addExp(kModDecay, "MOD DECAY", 0.01f, 4.0f, 0.25f, "s");
    perc_ = add(kPerc, "PERC", 0.0f, 1.0f, 0.0f);
    percHarm_ = addEnum(kPercHarm, "PERC HARM", {"2ND", "3RD"}, 1);
    air_ = add(kAir, "AIR", 0.0f, 1.0f, 0.0f);
    section("ENV");
    attack_ = add(kAttack, "ATTACK", 0.001f, 2.0f, 0.01f, "s");
    decay_ = add(kDecay, "DECAY", 0.001f, 2.0f, 0.2f, "s");
    sustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.8f);
    release_ = add(kRelease, "RELEASE", 0.001f, 4.0f, 0.25f, "s");
    velAmount_ = add(kVelAmount, "VELOCITY", 0.0f, 1.0f, 1.0f);
    click_ = add(kClick, "CLICK", 0.0f, 1.0f, 0.0f);
    section("PITCH");
    drop_ = add(kDrop, "DROP", -48.0f, 48.0f, 0.0f, "st");     // the note starts this far away and falls in
    dropTime_ = addExp(kDropTime, "DROP TIME", 0.005f, 2.0f, 0.08f, "s");
    detune_ = add(kDetune, "DETUNE", -12.0f, 12.0f, 0.0f, "st");
    glide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");
    mode_ = addEnum(kMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);
    vibrato0_ = add(kMacro1, "VIBRATO", 0.0f, 1.0f, 0.0f, "st");
    vibRate_ = addExp(kVibRate, "LFO RATE", 0.1f, 12.0f, 5.0f, "Hz");
    tremoloP_ = add(kTremolo, "TREMOLO", 0.0f, 1.0f, 0.0f);
    section("OUT");
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    pan_ = add(kPan, "PAN", -1.0f, 1.0f, 0.0f);
    width_ = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.0f);
    keyLevel_ = add(kMacro7, "KEY LEVEL", -1.0f, 1.0f, 0.0f);  // +-6 dB per octave around C3

    aliasMacro(kMacro2, "SHAPE", kShape);
    aliasMacro(kMacro3, "COLOR", kColor);
    aliasMacro(kMacro4, "DROP", kDrop);
    aliasMacro(kMacro5, "DECAY", kDecay);
}

bool SineEngine::onInitialize() {
    for (std::size_t v = 0; v < voices_.size(); ++v) {
        voices_[v].env.setSampleRate(sampleRate() / static_cast<float>(kTick)); // the envelope runs per tick
        voices_[v].noise.seed(static_cast<std::uint32_t>(v) + 11u);
    }
    lfo_.seed(3);
    clickCoef_ = decayCoef(0.007f, tickSeconds());
    return true;
}

void SineEngine::onReset() {
    lfo_.reset();
    lastNote_ = -1.0f;
}

void SineEngine::onParameter(unsigned index) {
    if (index == attack_ || index == decay_ || index == sustain_ || index == release_) envDirty_ = true;
    if (index == mode_) setVoiceMode(static_cast<VoiceMode>(pi(mode_)));
}

void SineEngine::onControl() {
    const float dt = tickSeconds();
    if (envDirty_) {
        envDirty_ = false;
        for (Voice& v : voices_)
            // RC segments: a longer decay so that DECAY feels like the straight
            // line it used to be, a shorter release because it ends ~1.6x late.
            v.env.setAdsr(target(attack_), target(decay_) * 1.4f, target(sustain_), target(release_) * 0.62f);
    }
    glideCoef_ = glideCoef(p(glide_), dt);
    modCoef_ = decayCoef(p(modDecay_), dt);
    dropCoef_ = decayCoef(p(dropTime_), dt);

    // COLOR leans on the drawbars: down adds sub, up fills in a saw-like series.
    const float c = p(color_), up = c > 0.0f ? c : 0.0f, down = c < 0.0f ? -c : 0.0f;
    level_ = {p(sub_) + 1.1f * down, p(fifth_),
              p(fund_) * (1.0f - 0.35f * down), p(h2_) * (1.0f - down) + 0.62f * up,
              p(h3_) * (1.0f - down) + 0.45f * up, p(h4_) * (1.0f - down) + 0.34f * up,
              p(h6_) * (1.0f - down) + 0.25f * up, p(h8_) * (1.0f - down) + 0.18f * up};
    percLevel_ = p(perc_);
    percIndex_ = pi(percHarm_) == 0 ? 3u : 4u;
    float sum = percLevel_ * 0.5f;
    for (float g : level_) sum += g;
    // Adding drawbars gets louder, but far slower than their sum.
    const float norm = sum > 1.0f ? 1.0f / (1.0f + 0.6f * (sum - 1.0f)) : 1.0f;
    for (float& g : level_) g *= norm;
    percLevel_ *= norm;

    const float lfo = lfo_.tick(p(vibRate_), dt, LfoShape::Sine);
    vibrato_ = lfo * clampf(p(vibrato0_) + 0.45f * modWheel(), 0.0f, 1.45f);
    tremolo_ = 1.0f - p(tremoloP_) * 0.45f * (1.0f + lfo);

    const std::uint32_t angle = static_cast<std::uint32_t>((p(pan_) + 1.0f) * 536870912.0f); // 0..1/4 turn
    panL_ = sinTurn32(0x40000000u - angle);
    panR_ = sinTurn32(angle);
    stereo_ = p(width_) > 0.001f;
}

void SineEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& s = voices_[v];
    const float n = static_cast<float>(note);
    if (!s.active) {
        s.pitch.jump(lastNote_ >= 0.0f && target(glide_) > 0.002f ? lastNote_ : n);
        s.phase[0] = s.phase[1] = 0;
        s.env.reset();
        s.amp.snap(0.0f);
        s.clickAmp.snap(0.0f);
        s.air.snap(0.0f);
        s.clickLp = 0.0f;
        s.airFilter.reset();
        s.fresh = true; // the first control tick sets every ramp at its target
    } else if (target(glide_) <= 0.002f) {
        s.pitch.jump(n);
    }
    s.pitch.goal = n;
    s.note = lastNote_ = n;
    s.velocity = velocity;
    s.active = true;
    s.ending = false;
    if (legato) return;
    s.env.noteOn();
    s.mod.trigger();
    s.drop.trigger();
    s.click.trigger();
}

void SineEngine::voiceKill(unsigned v) {
    voices_[v].active = false;
    voices_[v].env.reset();
    voices_[v].amp.snap(0.0f);
}

void SineEngine::voiceControl(unsigned v) {
    Voice& s = voices_[v];
    if (s.ending) { s.active = false; return; }
    const float env = s.env.next();
    s.ending = !s.env.active();
    const float mod = s.mod.tick(modCoef_);
    const float drop = s.drop.tick(dropCoef_);
    const float click = s.click.tick(clickCoef_);

    const float key = s.pitch.tick(glideCoef_);
    const float hz = noteToHz(key + bend() + p(detune_) + vibrato_ + p(drop_) * drop);
    const float half = 0.5f * hz;
    if (stereo_) {
        const float spread = p(width_) * kMaxWidth * (0.5f / 1731.23f); // cents -> small ratio
        s.inc[0] = static_cast<std::uint32_t>(clampf(half * (1.0f - spread) * invSampleRate(), 0.0f, 0.24f) * 4294967296.0f);
        s.inc[1] = static_cast<std::uint32_t>(clampf(half * (1.0f + spread) * invSampleRate(), 0.0f, 0.24f) * 4294967296.0f);
    } else {
        s.inc[0] = s.inc[1] = static_cast<std::uint32_t>(clampf(half * invSampleRate(), 0.0f, 0.24f) * 4294967296.0f);
        s.phase[1] = s.phase[0];
    }

    const auto set = [&s](Ramp& ramp, float value) {
        if (s.fresh) ramp.snap(value);
        else ramp.to(value, kInvTick);
    };
    // Partials fade out below Nyquist; the shaper below gets the rest.
    const float top = 0.44f * sampleRate();
    for (unsigned k = 0; k < kPartials; ++k) {
        float g = level_[k];
        if (k == percIndex_) g += percLevel_ * mod;
        const float f = half * static_cast<float>(kMult[k]);
        if (f > 0.7f * top) g *= clampf((top - f) / (0.3f * top), 0.0f, 1.0f);
        set(s.gain[k], g);
    }

    // Folding adds about 2*pi*turns harmonics: keep them inside the band.
    const float shape = clampf(p(shape_) + p(shapeEnv_) * mod + p(velShape_) * (s.velocity - 0.5f) + 0.35f * pressure(), -1.0f, 1.0f);
    s.asym = shape < 0.0f;
    const float amount = shape < 0.0f ? -shape : shape;
    if (s.asym) {
        const float d = 1.0f + 2.6f * amount, b = 0.62f * amount;
        set(s.drive, d);
        set(s.bias, b);
        set(s.offset, satCubic(b));
    } else {
        const float room = clampf((top / (hz > 1.0f ? hz : 1.0f) - 1.5f) * 0.16f, 0.12f, 4.0f);
        const float turns = 0.25f + (0.12f + 2.0f * amount) * amount;
        set(s.drive, turns < room ? turns : room);
        set(s.bias, 0.0f);
        set(s.offset, 0.0f);
    }
    set(s.mix, clampf(4.0f * amount, 0.0f, 1.0f));
    s.fresh = false;

    const float vel = 1.0f - p(velAmount_) * (1.0f - s.velocity);
    const float keyDb = 6.0f * p(keyLevel_) * clampf((key - 48.0f) * (1.0f / 12.0f), -3.0f, 3.0f);
    const float gain = kGain * vel * p(volume_) * tremolo_ * (keyDb == 0.0f ? 1.0f : clampf(dbToGain(keyDb), 0.0f, 1.6f));
    s.amp.to(env * gain, kInvTick);
    s.clickAmp.to(click * p(click_) * vel * p(volume_) * 0.5f, kInvTick);
    const float air = p(air_);
    s.air.to(air * 1.6f, kInvTick);
    if (air > 0.0f) s.airFilter.set(2.0f * hz, 0.93f, invSampleRate(), kInvTick);
}

void SineEngine::renderSide(Voice& s, unsigned side, Ramp (&gain)[kPartials], float* out, unsigned n) const {
    const std::uint32_t phase = s.phase[side], inc = s.inc[side];
    Partial held;
    bool pending = false;
    for (unsigned k = 0; k < kPartials; ++k) {
        const float g = gain[k].value, dg = gain[k].inc;
        gain[k].value = g + dg * static_cast<float>(n);
        if (g < 1.0e-5f && dg <= 0.0f) continue;
        Partial part;
        part.start(phase * kMult[k], inc * kMult[k], g, dg);
        if (pending) addPartials(out, held, part, n);
        else held = part;
        pending = !pending;
    }
    if (pending) addPartial(out, held, n);
    s.phase[side] = phase + inc * n;
}

void SineEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& s = voices_[v];
    float buf[2][kTick] = {};
    const unsigned sides = stereo_ ? 2u : 1u;
    if (stereo_) {
        Ramp copy[kPartials];
        for (unsigned k = 0; k < kPartials; ++k) copy[k] = s.gain[k];
        renderSide(s, 1, copy, buf[1], n);
    }
    renderSide(s, 0, s.gain, buf[0], n);

    // Local copies below: through the members every sample would go to memory and back.
    if (s.air.value > 1.0e-4f || s.air.inc > 0.0f) {
        SvfFilter filter = s.airFilter;
        Ramp level = s.air;
        for (unsigned i = 0; i < n; ++i) {
            filter.tick(s.noise.next());
            const float a = filter.bp * level.next();
            buf[0][i] += a;
            buf[1][i] += a;
        }
        s.airFilter = filter;
        s.air = level;
    }

    if (s.mix.value > 1.0e-4f || s.mix.inc > 0.0f) {
        Ramp drive, mix, bias, offset;
        for (unsigned side = 0; side < sides; ++side) {
            float* x = buf[side];
            drive = s.drive; mix = s.mix; bias = s.bias; offset = s.offset;
            if (s.asym) {
                for (unsigned i = 0; i < n; ++i) {
                    const float y = satCubic(x[i] * drive.next() + bias.next()) - offset.next();
                    x[i] += (y - x[i]) * mix.next();
                }
            } else {
                for (unsigned i = 0; i < n; ++i) {
                    const float y = sinTurn32(turnsToPhase(x[i] * drive.next()));
                    x[i] += (y - x[i]) * mix.next();
                }
                bias.value += bias.inc * static_cast<float>(n);
                offset.value += offset.inc * static_cast<float>(n);
            }
        }
        s.drive = drive; s.mix = mix; s.bias = bias; s.offset = offset;
    } else {
        for (Ramp* ramp : {&s.drive, &s.bias, &s.offset}) ramp->value += ramp->inc * static_cast<float>(n);
        s.mix.value = 0.0f;
    }

    const float* right = buf[sides - 1u];
    const float pl = panL_, pr = panR_;
    Ramp amp = s.amp;
    for (unsigned i = 0; i < n; ++i) {
        const float a = amp.next();
        l[i] += buf[0][i] * a * pl;
        r[i] += right[i] * a * pr;
    }
    s.amp = amp;
    if (s.clickAmp.value > 1.0e-5f || s.clickAmp.inc > 0.0f) {
        Ramp level = s.clickAmp;
        float lp = s.clickLp;
        for (unsigned i = 0; i < n; ++i) { // a few ms of dull noise: beater / key contact
            lp += (s.noise.next() - lp) * 0.35f;
            const float c = lp * level.next();
            l[i] += c * pl;
            r[i] += c * pr;
        }
        s.clickAmp = level;
        s.clickLp = lp;
    }
}

} // namespace zero
