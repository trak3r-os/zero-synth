#include "engines/gfunk_engine.h"

#include <cmath>

namespace zero {

using namespace dsp;

namespace {
constexpr float kInv12 = 1.0f / 12.0f;
constexpr float kFeedbackMax = 4.3f; // ladder loop gain at full RESON; it oscillates from 4

struct WaveSpec { float saw, pulse, tri, sine, width, octave; };
// All about as loud as a saw.
constexpr WaveSpec kWaves1[10] = {
    {0.0f, 0.0f, 0.0f, 0.90f, 0.5f, 0.0f},   // SINE
    {0.0f, 0.0f, 0.45f, 0.55f, 0.5f, 0.0f},  // WHISTLE: a sine with a little third harmonic
    {0.0f, 0.0f, 0.0f, 0.80f, 0.5f, 0.38f},  // SIN+OCT
    {0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.0f},    // TRI
    {0.45f, 0.0f, 0.65f, 0.0f, 0.5f, 0.0f},  // SHARK
    {0.0f, 0.35f, 0.0f, 0.45f, 0.49f, 0.0f}, // HOLLOW
    {1.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.0f},    // SAW
    {0.60f, 0.50f, 0.0f, 0.0f, 0.49f, 0.0f}, // SAW+PLS
    {0.0f, 0.90f, 0.0f, 0.0f, 0.18f, 0.0f},  // NARROW
    {0.0f, 0.75f, 0.0f, 0.0f, 0.49f, 0.0f},  // PULSE
};
constexpr unsigned kWaveMap2[4] = {0, 3, 6, 9};
constexpr int kIntervals[13] = {-24, -12, -7, -5, 0, 3, 4, 5, 7, 12, 19, 24, 36};

void applyWave(ClassicOsc& o, const WaveSpec& w) {
    o.setWaves(w.saw, w.pulse, w.tri, w.sine);
    o.width = pulseWidth(w.width);
}

// Formant centres (Hz) and levels of five sung vowels, dark to bright.
struct Vowel { float hz[3], gain[3]; };
constexpr Vowel kVowels[5] = {
    {{320.0f, 850.0f, 2250.0f}, {1.0f, 0.60f, 0.20f}},  // U
    {{540.0f, 880.0f, 2450.0f}, {1.0f, 0.80f, 0.30f}},  // O
    {{740.0f, 1180.0f, 2550.0f}, {1.0f, 1.00f, 0.55f}}, // A
    {{520.0f, 1850.0f, 2600.0f}, {1.0f, 0.90f, 0.80f}}, // E
    {{300.0f, 2300.0f, 3050.0f}, {1.0f, 0.80f, 0.90f}}, // I
};
} // namespace

GfunkEngine::GfunkEngine() : VaEngineBase("gfunk", "G-FUNK VOICE", EngineCategory::VirtualAnalog, 1) {
    using namespace gfunk_param;
    info_.version = "2.0.0";
    info_.tagline = "WEST COAST LEAD+BASS";

    section("OSC");
    ix_.wave = addEnum(kWave, "WAVE", {"SINE", "WHISTLE", "SIN+OCT", "TRI", "SHARK", "HOLLOW", "SAW", "SAW+PLS", "NARROW", "PULSE"}, 6);
    ix_.sub = add(kSub, "SUB", 0.0f, 1.0f, 0.0f);
    ix_.subWave = addEnum(kSubWave, "SUB WAVE", {"SAME", "SINE", "SQUARE"}, 0);
    ix_.wave2 = addEnum(kWave2, "2 WAVE", {"SINE", "TRI", "SAW", "PULSE"}, 2);
    ix_.pitch2 = addEnum(kPitch2, "2 PITCH", {"-24", "-12", "-7", "-5", "0", "+3", "+4", "+5", "+7", "+12", "+19", "+24", "+36"}, 4);
    ix_.detune2 = add(kDetune2, "2 DETUNE", -50.0f, 50.0f, 8.0f, "c");
    ix_.level2 = add(kLevel2, "2 LEVEL", 0.0f, 1.0f, 0.0f); // off: songs stored before OSC 2 existed keep their sound
    ix_.breath = add(kBreath, "BREATH", 0.0f, 1.0f, 0.0f);
    section("FILTER");
    ix_.cutoff = add(kCutoff, "CUTOFF", 80.0f, 8000.0f, 1200.0f, "Hz");
    ix_.reson = add(kResonance, "RESON", 0.0f, 0.9f, 0.25f);
    ix_.slope = addEnum(kSlope, "SLOPE", {"24 DB", "18 DB", "12 DB", "6 DB"}, 0);
    ix_.drive = add(kDrive, "DRIVE", 0.0f, 1.0f, 0.2f);
    ix_.filtEnv = add(kFiltEnv, "FILT ENV", 0.0f, 1.0f, 0.6f);
    ix_.ktrack = add(kKTrack, "KTRACK", 0.0f, 1.0f, 0.3f);
    ix_.velCut = add(kVelCut, "VEL>CUT", 0.0f, 1.0f, 0.2f);
    section("CONTOUR");
    ix_.contour = addEnum(kContour, "CONTOUR", {"AS AMP", "OWN"}, 0);
    ix_.fD = addExp(kFDecay, "F DECAY", 0.01f, 4.0f, 0.25f, "s");
    ix_.fS = add(kFSustain, "F SUSTAIN", 0.0f, 1.0f, 0.2f);
    section("GLIDE");
    ix_.glide = add(kGlide, "GLIDE", 0.0f, 2.0f, 0.12f, "s");
    ix_.glideMode = addEnum(kGlideMode, "GLD MODE", {"ALWAYS", "LEGATO"}, 0);
    ix_.glideCurve = addEnum(kGlideCurve, "GLD CURVE", {"EXPO", "LINEAR"}, 0);
    ix_.scoop = add(kScoop, "SCOOP", 0.0f, 12.0f, 0.0f, "st");
    ix_.trigger = addEnum(kTrigger, "TRIGGER", {"MULTI", "SINGLE"}, 0);
    ix_.drift = add(kDrift, "DRIFT", 0.0f, 1.0f, 0.2f);
    section("VIBRATO");
    ix_.vibrato = add(kVibrato, "VIB DEPTH", 0.0f, 1.0f, 0.0f);
    ix_.vibRate = add(kVibRate, "VIB RATE", 2.0f, 9.0f, 5.5f, "Hz");
    ix_.vibDelay = add(kVibDelay, "VIB DELAY", 0.02f, 2.0f, 0.4f, "s");
    ix_.vibCut = add(kVibCut, "VIB>CUT", 0.0f, 1.0f, 0.2f);
    section("TALK");
    ix_.talk = add(kTalk, "TALK", 0.0f, 1.0f, 0.0f);
    ix_.vowel = add(kVowel, "VOWEL", 0.0f, 1.0f, 0.5f);
    ix_.talkEnv = add(kTalkEnv, "TALK ENV", -1.0f, 1.0f, 0.0f);
    section("AMP");
    ix_.a = add(kAttack, "ATTACK", 0.001f, 1.0f, 0.005f, "s");
    ix_.d = add(kDecay, "DECAY", 0.01f, 2.0f, 0.25f, "s");
    ix_.s = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.7f);
    ix_.r = add(kRelease, "RELEASE", 0.005f, 2.0f, 0.2f, "s");
    ix_.velocity = add(kVelocity, "VELOCITY", 0.0f, 1.0f, 0.8f);
    ix_.volume = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(kMacroGlide, "GLIDE", kGlide);
    aliasMacro(kMacroVibrato, "VIBRATO", kVibrato);
    section("MACRO");
    ix_.bright = add(kMacroBrightness, "BRIGHT", 0.0f, 1.0f, 0.6f);
    aliasMacro(kMacroRelease, "RELEASE", kRelease);
}

bool GfunkEngine::onInitialize() {
    ampEnv_.setSampleRate(sampleRate() * kInvTick);
    filtEnv_.setSampleRate(sampleRate() * kInvTick);
    hp_.setHz(5.0f, invSampleRate());
    breathTone_.setHz(3500.0f, invSampleRate());
    oct_.setWaves(0.0f, 0.0f, 0.0f, 1.0f);
    onReset();
    return true;
}

void GfunkEngine::onReset() {
    osc1_.phase = 0x05000000u; oct_.phase = 0x0a000000u; osc2_.phase = 0x61000000u; sub_.phase = 0x02800000u;
    rng_.seed(17);
    for (unsigned i = 0; i < 2; ++i) { drift_[i].seed(31u + i); drift_[i].reset(0x50000000u * i); }
    vibLfo_.reset();
    ladder_.reset();
    decim_.reset();
    hp_.reset();
    breathTone_.reset();
    for (SvfFilter& s : formant_) s.reset();
    sounded_ = false;
}

void GfunkEngine::updateEnvelopes() {
    // RELEASE is the time to silence, not to -39 dB: basses must stop dead.
    const float a = target(ix_.a), r = 0.8f * target(ix_.r);
    ampEnv_.setAdsr(a, target(ix_.d), target(ix_.s), r);
    if (pi(ix_.contour) == 0) filtEnv_.setAdsr(a, target(ix_.d), target(ix_.s), r);
    else filtEnv_.setAdsr(a, target(ix_.fD), target(ix_.fS), r);
}

void GfunkEngine::applyWaves() {
    applyWave(osc1_, kWaves1[pi(ix_.wave)]);
    applyWave(osc2_, kWaves1[kWaveMap2[pi(ix_.wave2)]]);
    const int sw = pi(ix_.subWave);
    applyWave(sub_, kWaves1[sw == 0 ? pi(ix_.wave) : (sw == 1 ? 0 : 9)]);
}

void GfunkEngine::onParameter(unsigned i) {
    if (i == ix_.a || i == ix_.d || i == ix_.s || i == ix_.r || i == ix_.contour || i == ix_.fD || i == ix_.fS)
        updateEnvelopes();
    else if (i == ix_.trigger) setVoiceMode(pi(ix_.trigger) == 0 ? VoiceMode::Mono : VoiceMode::Legato);
    else if (i == ix_.wave || i == ix_.wave2 || i == ix_.subWave) applyWaves();
}

void GfunkEngine::aim(float note) {
    note_ = note;
    const float ticks = target(ix_.glide) / tickSeconds();
    glideRate_ = ticks > 1.0f ? std::fabs(note_ - pitch_) / ticks : 1.0e3f;
}

void GfunkEngine::voiceStart(unsigned, int note, float velocity, bool legato) {
    const bool overlapped = held_;
    const float n = static_cast<float>(note);
    // Slides from the last note, except the very first one after a reset. A
    // detached note may also scoop up from below, like a singer or a whistler.
    if (!sounded_ || (pi(ix_.glideMode) == 1 && !overlapped)) pitch_ = n;
    // Targets, not smoothed values: a sequencer sends locks in the same tick as the note.
    if (!overlapped) pitch_ -= target(ix_.scoop);
    aim(n);
    if (!active_) {
        ladder_.reset();
        decim_.reset();
        hp_.reset();
        for (SvfFilter& s : formant_) s.reset();
        amp_.snap(0.0f);
        velNow_ = velocity;
    }
    if (!legato || !active_) {
        velocity_ = velocity;
        ampEnv_.noteOn();
        filtEnv_.noteOn();
        vibLfo_.startFade();
    }
    held_ = sounded_ = active_ = true;
}

void GfunkEngine::voiceRelease(unsigned) {
    held_ = false;
    ampEnv_.noteOff();
    filtEnv_.noteOff();
}

void GfunkEngine::voiceKill(unsigned) {
    held_ = active_ = false;
    ampEnv_.reset();
    filtEnv_.reset();
    amp_.snap(0.0f);
}

void GfunkEngine::voiceControl(unsigned) {
    if (!ampEnv_.active() && amp_.value <= 1.0e-6f) { active_ = false; return; }
    const bool fresh = amp_.value == 0.0f;
    const float dt = tickSeconds();
    velNow_ += (velocity_ - velNow_) * 0.12f; // ~3 ms
    const float isr = invSampleRate(), isr2 = 0.5f * isr;
    auto to = [&](Ramp& r, float target) { if (fresh) r.snap(target); else r.to(target, kInvTick); };

    // --- pitch ---
    const float glide = p(ix_.glide), away = note_ - pitch_;
    // SCOOP without GLIDE still needs a slide of its own.
    const float tau = glide < 0.03f && target(ix_.scoop) > 0.0f ? 0.03f : glide;
    if (tau <= 0.0005f) pitch_ = note_;
    else if (pi(ix_.glideCurve) == 0 || glideRate_ > 100.0f) pitch_ += away * (1.0f - exp2Fast(-1.4426950f * dt / tau));
    else if (std::fabs(away) <= glideRate_) pitch_ = note_;
    else pitch_ += away > 0.0f ? glideRate_ : -glideRate_;
    const float vibNow = vibLfo_.tick(p(ix_.vibRate), dt, LfoShape::Sine, p(ix_.vibDelay));
    const float depth = p(ix_.vibrato) + modWheel();
    const float wander = 0.08f * p(ix_.drift);
    const float base = pitch_ + bend() + 0.5f * depth * vibNow;
    const float hz = noteToHz(base + wander * drift_[0].tick(0.27f, dt, LfoShape::SmoothRandom));
    osc1_.f.setHz(hz, isr2);
    oct_.f.setHz(2.0f * hz, isr2);
    sub_.f.setHz(0.5f * hz, isr2);
    osc2_.f.setHz(noteToHz(base + static_cast<float>(kIntervals[pi(ix_.pitch2)]) + 0.01f * p(ix_.detune2) +
                           wander * drift_[1].tick(0.21f, dt, LfoShape::SmoothRandom)), isr2);

    // --- mixer and drive: colour, not loudness ---
    const float l2 = p(ix_.level2), ls = p(ix_.sub), br = p(ix_.breath);
    to(l2_, l2);
    to(ls_, ls);
    to(breath_, br * br * 0.9f);
    const float drive = p(ix_.drive);
    const float g = 0.45f * exp2Fast(3.6f * drive), scale = 0.30f * exp2Fast(1.9f * drive);
    to(gain_, g);
    to(scale_, scale);
    to(bias_, 0.30f * drive * drive);

    // --- filter ---
    const float k = kFeedbackMax * p(ix_.reson) * (1.0f / 0.9f);
    to(k_, k);
    const float fe = filtEnv_.next();
    const float amount = p(ix_.filtEnv), b = p(ix_.bright);
    const float oct = amount * (2.0f + 2.0f * amount) * fe + p(ix_.ktrack) * (base - 60.0f) * kInv12 +
                      p(ix_.velCut) * (velNow_ - 0.75f) * 3.0f + p(ix_.vibCut) * depth * vibNow + 1.5f * pressure();
    const float fc = clampf(p(ix_.cutoff) * (0.15f + b * (1.0f + 1.4f * b)) * exp2Fast(oct), 30.0f, 18000.0f);
    to(f_, tanPi(fc * isr2));
    pole_ = 3u - static_cast<unsigned>(pi(ix_.slope));

    // --- formants ---
    const float talk = p(ix_.talk);
    const bool wasTalking = talk_.value > 1.0e-4f || talk_.inc > 0.0f;
    to(talk_, talk);
    if (talk > 1.0e-4f || wasTalking) {
        const float pos = 4.0f * clampf(p(ix_.vowel) + p(ix_.talkEnv) * fe + 0.5f * pressure(), 0.0f, 0.9999f);
        const int at = static_cast<int>(pos);
        const float t = pos - static_cast<float>(at);
        for (unsigned i = 0; i < 3; ++i) {
            formant_[i].set(lerp(kVowels[at].hz[i], kVowels[at + 1].hz[i], t), 0.90f, isr, kInvTick);
            to(fg_[i], lerp(kVowels[at].gain[i], kVowels[at + 1].gain[i], t) * (i == 1 ? -1.0f : 1.0f));
        }
    }

    // --- loudness ---
    const float level = tanhFast(std::sqrt(1.0f + l2 * l2 + ls * ls) * 0.95f * g) * scale;
    const float post = (0.80f - 0.20f * drive) / std::sqrt(level * level + 0.02f);
    const float vel = 1.0f - p(ix_.velocity) * (1.0f - velNow_);
    amp_.to(ampEnv_.next() * vel * p(ix_.volume) * post, kInvTick);
}

void GfunkEngine::voiceRender(unsigned, float* l, float* r, unsigned n) {
    auto live = [](const Ramp& x) { return x.value > 1.0e-5f || x.inc > 0.0f; };
    const bool use2 = live(l2_), useSub = live(ls_), useBreath = live(breath_), talking = live(talk_);
    const float octave = kWaves1[pi(ix_.wave)].octave;
    for (unsigned i = 0; i < n; ++i) {
        const float g = gain_.next(), k = k_.next(), f = f_.next(), bias = bias_.next();
        const float l2 = l2_.next(), ls = ls_.next(), br = breath_.next();
        const float breath = useBreath ? br * breathTone_.lp(rng_.next()) : 0.0f;
        const float biasOut = tanhFast(bias), comp = scale_.next() * (1.0f + 0.4f * k);
        float y[2];
        for (float& ySample : y) {
            float x = osc1_.next() + breath;
            if (octave > 0.0f) x += octave * oct_.next();
            if (use2) x += l2 * osc2_.next();
            if (useSub) x += ls * sub_.next();
            ladder_.tick((tanhFast(x * g + bias) - biasOut) * comp, f, k);
            ySample = ladder_.pole(pole_);
        }
        float v = hp_.hp(decim_.process(y[0], y[1]));
        const float mix = talk_.next();
        if (talking) {
            float t = 0.0f;
            for (unsigned j = 0; j < 3; ++j) {
                formant_[j].tick(v);
                t += fg_[j].next() * formant_[j].bp;
            }
            v += (t * 0.9f - v) * mix;
        }
        v *= amp_.next();
        l[i] += v;
        r[i] += v;
    }
}

} // namespace zero
