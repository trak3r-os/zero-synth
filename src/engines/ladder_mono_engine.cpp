#include "engines/ladder_mono_engine.h"

#include <cmath>

namespace zero {

using namespace dsp;

namespace {
constexpr float kInv12 = 1.0f / 12.0f;
constexpr float kPulseGain = 0.8f;  // a square is 5 dB louder than a saw of the same height
constexpr float kFeedbackMax = 4.6f; // ladder loop gain at full RESON; it oscillates from 4

struct WaveSpec { float saw, pulse, tri, sine, width; };
// OSC 1. SHARK is the triangle/saw hybrid of the classic first oscillator.
constexpr WaveSpec kWaves1[10] = {
    {1.0f, 0.0f, 0.0f, 0.0f, 0.5f},        // SAW
    {0.0f, 0.0f, 1.1f, 0.0f, 0.5f},        // TRI
    {0.45f, 0.0f, 0.65f, 0.0f, 0.5f},      // SHARK
    {0.0f, kPulseGain, 0.0f, 0.0f, 0.49f}, // PULSE (square)
    {0.0f, kPulseGain, 0.0f, 0.0f, 0.30f}, // WIDE
    {0.0f, 0.9f, 0.0f, 0.0f, 0.13f},       // NARROW
    {0.0f, 0.0f, 0.0f, 0.0f, 0.49f},       // SAW+PLS: gains follow OSC MIX
    {0.0f, 0.0f, 0.0f, 1.1f, 0.5f},        // SINE
    {-1.0f, 0.0f, 0.0f, 0.0f, 0.5f},       // RAMP (falling saw)
    {0.55f, 0.45f, 0.0f, 0.0f, 0.49f},     // DETUNE: plus a second saw 12 cents up
};
// OSC 2 and 3, in panel order.
constexpr unsigned kWaveMap23[8] = {0, 1, 2, 3, 4, 5, 7, 8};

void applyWave(ClassicOsc& o, const WaveSpec& w) {
    o.setWaves(w.saw, w.pulse, w.tri, w.sine);
    o.width = pulseWidth(w.width);
}
std::vector<std::string> wave23Names() { return {"SAW", "TRI", "SHARK", "PULSE", "WIDE", "NARROW", "SINE", "RAMP"}; }
std::vector<std::string> semitoneNames() {
    std::vector<std::string> v;
    for (int s = -12; s <= 12; ++s) v.push_back((s > 0 ? "+" : "") + std::to_string(s));
    return v;
}
} // namespace

LadderMonoEngine::LadderMonoEngine() : VaEngineBase("ladder_mono", "LADDER MONO", EngineCategory::VirtualAnalog, 1) {
    using namespace ladder_param;
    info_.version = "2.0.0";
    info_.tagline = "3-OSC LADDER MONSTER";

    section("OSC 1");
    ix_.wave = addEnum(kWave, "WAVE", {"SAW", "TRI", "SHARK", "PULSE", "WIDE", "NARROW", "SAW+PLS", "SINE", "RAMP", "DETUNE"}, 6);
    ix_.range1 = addEnum(kRange1, "RANGE", {"32'", "16'", "8'", "4'", "2'"}, 2);
    ix_.oscMix = add(kOscMix, "OSC MIX", 0.0f, 1.0f, 0.5f);
    ix_.sub = add(kSub, "SUB", 0.0f, 1.0f, 0.0f);
    ix_.drift = add(kDrift, "DRIFT", 0.0f, 1.0f, 0.25f);
    section("OSC 2");
    ix_.wave2 = addEnum(kWave2, "2 WAVE", wave23Names(), 0);
    ix_.range2 = addEnum(kRange2, "2 RANGE", {"32'", "16'", "8'", "4'", "2'"}, 2);
    ix_.semi2 = addEnum(kSemi2, "2 SEMI", semitoneNames(), 12);
    ix_.fine2 = add(kFine2, "2 FINE", -50.0f, 50.0f, 6.0f, "c");
    ix_.sync = addEnum(kSync, "2 SYNC", {"OFF", "ON"}, 0);
    section("OSC 3");
    ix_.wave3 = addEnum(kWave3, "3 WAVE", wave23Names(), 0);
    ix_.range3 = addEnum(kRange3, "3 RANGE", {"LO", "32'", "16'", "8'", "4'", "2'"}, 3);
    ix_.semi3 = addEnum(kSemi3, "3 SEMI", semitoneNames(), 12);
    ix_.fine3 = add(kFine3, "3 FINE", -50.0f, 50.0f, -7.0f, "c");
    ix_.keys3 = addEnum(kKeys3, "3 KEYS", {"OFF", "ON"}, 1);
    ix_.loRate = addExp(kLoRate, "3 LO RATE", 0.05f, 40.0f, 5.0f, "Hz");
    section("MIXER");
    ix_.level1 = add(kLevel1, "1 LEVEL", 0.0f, 1.0f, 1.0f);
    ix_.level2 = add(kLevel2, "2 LEVEL", 0.0f, 1.0f, 0.0f); // off: songs stored before OSC 2 existed keep their sound
    ix_.level3 = add(kLevel3, "3 LEVEL", 0.0f, 1.0f, 0.0f);
    ix_.noise = add(kNoise, "NOISE", 0.0f, 1.0f, 0.0f);
    ix_.color = addEnum(kNoiseColor, "COLOR", {"WHITE", "PINK"}, 0);
    ix_.feedback = add(kFeedback, "FEEDBACK", 0.0f, 1.0f, 0.0f);
    ix_.drive = add(kDrive, "DRIVE", 0.0f, 1.0f, 0.2f);
    section("MOD");
    ix_.modMix = add(kModMix, "OSC3-NOIS", 0.0f, 1.0f, 0.0f);
    ix_.pitchMod = add(kPitchMod, "PITCH MOD", 0.0f, 1.0f, 0.0f);
    ix_.filtMod = add(kFiltMod, "FILT MOD", 0.0f, 1.0f, 0.0f);
    ix_.vibRate = add(kVibRate, "VIB RATE", 2.0f, 9.0f, 5.5f, "Hz");
    ix_.envOsc2 = add(kEnvOsc2, "ENV>OSC2", 0.0f, 1.0f, 0.0f);
    ix_.envPitch = add(kEnvPitch, "ENV>PITCH", -1.0f, 1.0f, 0.0f);
    section("FILTER");
    ix_.cutoff = add(kCutoff, "CUTOFF", 40.0f, 12000.0f, 900.0f, "Hz");
    ix_.reson = add(kResonance, "RESON", 0.0f, 0.95f, 0.3f);
    ix_.slope = addEnum(kSlope, "SLOPE", {"24 DB", "18 DB", "12 DB", "6 DB"}, 0);
    ix_.filtEnv = add(kFiltEnv, "FILT ENV", 0.0f, 1.0f, 0.6f);
    ix_.ktrack = add(kKTrack, "KTRACK", 0.0f, 1.0f, 0.5f);
    ix_.velCut = add(kVelCut, "VEL>CUT", 0.0f, 1.0f, 0.2f);
    ix_.spacing = add(kSpacing, "SPACING", 0.0f, 1.0f, 0.0f);
    ix_.width = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.0f);
    section("CONTOUR");
    ix_.contour = addEnum(kContour, "CONTOUR", {"AS AMP", "OWN"}, 0);
    ix_.fA = addExp(kFAttack, "F ATTACK", 0.001f, 5.0f, 0.003f, "s");
    ix_.fD = addExp(kFDecay, "F DECAY", 0.01f, 10.0f, 0.35f, "s");
    ix_.fS = add(kFSustain, "F SUSTAIN", 0.0f, 1.0f, 0.3f);
    ix_.fR = addExp(kFRelease, "F RELEASE", 0.005f, 10.0f, 0.25f, "s");
    section("AMP");
    ix_.a = add(kAttack, "ATTACK", 0.001f, 2.0f, 0.005f, "s");
    ix_.d = add(kDecay, "DECAY", 0.01f, 3.0f, 0.25f, "s");
    ix_.s = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.7f);
    ix_.r = addExp(kRelease, "RELEASE", 0.005f, 10.0f, 0.2f, "s");
    ix_.velocity = add(kVelocity, "VELOCITY", 0.0f, 1.0f, 0.8f);
    ix_.volume = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    section("GLIDE");
    ix_.glide = add(kGlide, "GLIDE", 0.0f, 2.0f, 0.1f, "s");
    ix_.glideMode = addEnum(kGlideMode, "GLD MODE", {"ALWAYS", "LEGATO"}, 0);
    ix_.trigger = addEnum(kTrigger, "TRIGGER", {"MULTI", "SINGLE"}, 0);
    section("MACRO");
    ix_.macroCutoff = add(kMacroCutoff, "CUTOFF", 0.0f, 1.0f, 0.7f);
    aliasMacro(kMacroResonance, "RESO", kResonance);
    aliasMacro(kMacroDrive, "DRIVE", kDrive);
    aliasMacro(kMacroGlide, "GLIDE", kGlide);
}

bool LadderMonoEngine::onInitialize() {
    const float tickRate = sampleRate() * kInvTick;
    ampEnv_.setSampleRate(tickRate);
    filtEnv_.setSampleRate(tickRate);
    for (Channel& c : ch_) c.hp.setHz(5.0f, invSampleRate());
    sub_.setWaves(0.0f, 0.0f, 0.0f, 1.0f);
    onReset();
    return true;
}

void LadderMonoEngine::onReset() {
    // Free-running oscillators: never in phase, but the same after every reset.
    osc1_.phase = 0x52000000u; osc1b_.phase = 0x83000000u; osc2_.phase = 0xb5000000u;
    osc3_.phase = 0xc1000000u; sub_.phase = 0x09000000u;
    rng_.seed(3);
    for (unsigned i = 0; i < 3; ++i) { drift_[i].seed(11u + i); drift_[i].reset(0x40000000u * i); }
    vib_.reset();
    pink_.reset();
    for (Channel& c : ch_) c.reset();
    sounded_ = stereo_ = false;
    out_ = mod3_ = 0.0f;
}

void LadderMonoEngine::updateEnvelopes() {
    ampEnv_.setAdsr(target(ix_.a), target(ix_.d), target(ix_.s), target(ix_.r));
    if (pi(ix_.contour) == 0) filtEnv_.setAdsr(target(ix_.a), target(ix_.d), target(ix_.s), target(ix_.r));
    else filtEnv_.setAdsr(target(ix_.fA), target(ix_.fD), target(ix_.fS), target(ix_.fR));
}

void LadderMonoEngine::onParameter(unsigned i) {
    if (i == ix_.a || i == ix_.d || i == ix_.s || i == ix_.r || i == ix_.contour || i == ix_.fA || i == ix_.fD ||
        i == ix_.fS || i == ix_.fR)
        updateEnvelopes();
    else if (i == ix_.trigger) setVoiceMode(pi(ix_.trigger) == 0 ? VoiceMode::Mono : VoiceMode::Legato);
    else if (i == ix_.wave) applyWave(osc1_, kWaves1[pi(ix_.wave)]);
    else if (i == ix_.wave2) applyWave(osc2_, kWaves1[kWaveMap23[pi(ix_.wave2)]]);
    else if (i == ix_.wave3) applyWave(osc3_, kWaves1[kWaveMap23[pi(ix_.wave3)]]);
}

void LadderMonoEngine::voiceStart(unsigned, int note, float velocity, bool legato) {
    note_ = static_cast<float>(note);
    const bool overlapped = held_;
    // The pitch slides from the last note, except the very first one after a reset.
    if (!sounded_ || (pi(ix_.glideMode) == 1 && !overlapped)) pitch_ = note_;
    if (!active_) {
        for (Channel& c : ch_) { c.reset(); if (target(ix_.reson) > 0.8f) c.ladder.excite(); }
        amp_.snap(0.0f);
        velNow_ = velocity;
        out_ = 0.0f;
    }
    if (!legato || !active_) {
        velocity_ = velocity;
        ampEnv_.noteOn();
        filtEnv_.noteOn();
        vib_.startFade();
    }
    held_ = sounded_ = active_ = true;
}

void LadderMonoEngine::voiceRelease(unsigned) {
    held_ = false;
    ampEnv_.noteOff();
    filtEnv_.noteOff();
}

void LadderMonoEngine::voiceKill(unsigned) {
    held_ = active_ = false;
    ampEnv_.reset();
    filtEnv_.reset();
    amp_.snap(0.0f);
}

void LadderMonoEngine::onControl() {
    if (pi(ix_.wave) == 6) { // SAW+PLS: OSC MIX is live
        const float m = p(ix_.oscMix);
        osc1_.setWaves(1.0f - m, kPulseGain * m, 0.0f);
    }
}

void LadderMonoEngine::voiceControl(unsigned) {
    if (!ampEnv_.active() && amp_.value <= 1.0e-6f) { active_ = false; return; }
    const bool fresh = amp_.value == 0.0f && out_ == 0.0f;
    const float dt = tickSeconds();
    velNow_ += (velocity_ - velNow_) * 0.12f; // ~3 ms
    const float invSr2 = 0.5f * invSampleRate();
    auto to = [&](Ramp& r, float target) { if (fresh) r.snap(target); else r.to(target, kInvTick); };

    // --- pitch ---
    const float fe = filtEnv_.next();
    const float glide = p(ix_.glide);
    if (glide > 0.0005f) pitch_ += (note_ - pitch_) * (1.0f - exp2Fast(-1.4426950f * dt / glide));
    else pitch_ = note_;
    const float vib = vib_.tick(p(ix_.vibRate), dt, LfoShape::Sine, 0.35f) * modWheel() * 0.5f;
    const float ep = p(ix_.envPitch);
    const float base = pitch_ + bend() + vib + 60.0f * ep * std::fabs(ep) * fe;
    const float wander = p(ix_.drift) * 0.10f; // up to 10 cents
    const float d1 = drift_[0].tick(0.31f, dt, LfoShape::SmoothRandom) * wander;
    const float d2 = drift_[1].tick(0.23f, dt, LfoShape::SmoothRandom) * wander;
    const float d3 = drift_[2].tick(0.17f, dt, LfoShape::SmoothRandom) * wander;
    const float n1 = base + d1 + 12.0f * static_cast<float>(pi(ix_.range1) - 2);
    const float hz1 = noteToHz(n1);
    osc1_.f.setHz(hz1, invSr2);
    sub_.f.setHz(0.5f * hz1, invSr2);
    const bool detuned = pi(ix_.wave) == 9;
    if (detuned) osc1b_.f.setHz(hz1 * 1.007f, invSr2);
    osc2_.f.setHz(noteToHz(base + d2 + static_cast<float>(12 * (pi(ix_.range2) - 2) + pi(ix_.semi2) - 12) +
                           0.01f * p(ix_.fine2) + 36.0f * p(ix_.envOsc2) * fe), invSr2);
    const int r3 = pi(ix_.range3);
    const float keys3 = pi(ix_.keys3) != 0 ? base : 60.0f;
    const float semi3 = static_cast<float>(pi(ix_.semi3) - 12) + 0.01f * p(ix_.fine3);
    if (r3 == 0) osc3_.f.setHz(p(ix_.loRate) * semisToRatio(keys3 - 60.0f), invSr2);
    else osc3_.f.setHz(noteToHz(keys3 + d3 + static_cast<float>(12 * (r3 - 3)) + semi3), invSr2);
    syncOn_ = pi(ix_.sync) != 0;

    // --- mixer ---
    const float l1 = p(ix_.level1), l2 = p(ix_.level2), l3 = r3 == 0 ? 0.0f : p(ix_.level3); // LO only modulates
    const float ls = p(ix_.sub) * 0.9f, ln = p(ix_.noise);
    to(l1_, l1);
    to(l1b_, detuned ? 0.5f * l1 : 0.0f);
    to(l2_, l2);
    to(l3_, l3);
    to(ls_, ls);
    to(ln_, ln * 0.9f);
    const float fb = p(ix_.feedback);
    to(fb_, 2.2f * fb * fb + 0.4f * fb);
    const float drive = p(ix_.drive);
    // DRIVE overdrives the mixer stage and, less, the ladder behind it. Low
    // settings leave the ladder linear, so the resonance rings free.
    const float g = 0.45f * exp2Fast(3.8f * drive);
    const float scale = 0.30f * exp2Fast(1.9f * drive);
    to(gain_, g);
    to(scale_, scale);
    to(bias_, 0.35f * drive * drive);

    // --- filter ---
    const float reson = p(ix_.reson) * (1.0f / 0.95f);
    const float k = kFeedbackMax * reson;
    to(k_, k);
    const float amount = p(ix_.filtEnv);
    const float mc = p(ix_.macroCutoff);
    const float knob = 0.06f + mc * (1.3f + 1.64f * mc); // 1 at 0.46, x3 at the top
    const float oct = 5.0f * amount * (0.55f + 0.45f * amount) * fe + p(ix_.ktrack) * (base - 60.0f) * kInv12 +
                      p(ix_.velCut) * (velNow_ - 0.75f) * 4.0f + 1.5f * pressure();
    const float fc = clampf(p(ix_.cutoff) * knob * exp2Fast(oct), 16.0f, 18000.0f);
    // The saturating stages slow down as the oscillation grows: hold its pitch.
    const float tune = k > 4.0f ? 1.0f + 0.045f * (k - 4.0f) : 1.0f;
    const float spacing = p(ix_.spacing), width = p(ix_.width);
    const bool wasStereo = stereo_;
    stereo_ = spacing > 1.0e-3f || width > 1.0e-3f;
    if (stereo_ && !wasStereo) { ch_[1] = ch_[0]; f_[1] = f_[0]; } // both start equal: no click
    if (stereo_) {
        const float s = semisToRatio(12.0f * spacing);
        to(f_[0], tanPi(clampf(fc / s, 16.0f, 18000.0f) * invSr2) * tune);
        to(f_[1], tanPi(clampf(fc * s, 16.0f, 18000.0f) * invSr2) * tune);
    } else {
        to(f_[0], tanPi(fc * invSr2) * tune);
    }
    to(width_, width);
    pole_ = 3u - static_cast<unsigned>(pi(ix_.slope));

    // --- modulation ---
    const float pm = p(ix_.pitchMod), fm = p(ix_.filtMod);
    pitchDepth_ = pm * pm * 2.0f; // octaves
    filtDepth_ = fm * 4.0f;
    modMix_ = p(ix_.modMix);
    audioMod_ = pitchDepth_ > 1.0e-5f || filtDepth_ > 1.0e-4f;
    // At audio rate the swing raises the mean pitch: retune. In the LO range it
    // is a vibrato or a siren, which is centred already.
    if (pitchDepth_ > 1.0e-5f && r3 != 0) {
        const float depth = pitchDepth_ * (1.0f - modMix_);
        if (tuned_.depth != depth || tuned_.wave != pi(ix_.wave3)) {
            pitchMean_ = 1.0f / osc3_.meanRatio(depth);
            tuned_ = {depth, pi(ix_.wave3)};
        }
        pitchTune_ = pitchMean_;
    } else {
        pitchTune_ = 1.0f;
    }

    // --- loudness ---
    // DRIVE and the mixer change the colour, not the level: divide by what the
    // saturator makes of the summed sources.
    const float power = l1 * l1 * (detuned ? 1.4f : 1.0f) + l2 * l2 + l3 * l3 + ls * ls + 0.3f * ln * ln;
    const float level = tanhFast(std::sqrt(power) * 0.95f * g) * scale;
    const float post = (0.80f - 0.20f * drive) / std::sqrt(level * level + 0.025f); // the floor is for the bare resonance
    const float vel = 1.0f - p(ix_.velocity) * (1.0f - velNow_);
    amp_.to(ampEnv_.next() * vel * p(ix_.volume) * post, kInvTick);
}

void LadderMonoEngine::voiceRender(unsigned, float* l, float* r, unsigned n) {
    const bool pink = pi(ix_.color) != 0;
    auto live = [](const Ramp& x) { return x.value > 1.0e-5f || x.inc > 0.0f; };
    const bool useNoise = live(ln_) || (audioMod_ && modMix_ > 0.0f);
    const bool use1b = live(l1b_), use2 = live(l2_), use3 = audioMod_ || live(l3_), useSub = live(ls_);
    const bool stereo = stereo_;
    for (unsigned i = 0; i < n; ++i) {
        const float g = gain_.next(), k = k_.next(), bias = bias_.next();
        const float fl = f_[0].next(), fr = stereo ? f_[1].next() : 0.0f, width = width_.next();
        const float l1 = l1_.next(), l1b = l1b_.next(), l2 = l2_.next(), l3 = l3_.next();
        const float ls = ls_.next(), ln = ln_.next(), fb = fb_.next();
        float noise = 0.0f;
        if (useNoise) {
            noise = rng_.next();
            if (pink) noise = pink_.process(noise) * 1.8f;
        }
        const float biasOut = tanhFast(bias);
        const float comp = scale_.next() * (1.0f + 0.4f * k); // gives back part of the bass the feedback takes
        // The feedback patch: output into the mixer, saturated like its input stage.
        const float fixed = ln * noise + fb * satCubic(out_);
        float yl[2], yr[2];
        for (unsigned h = 0; h < 2; ++h) {
            float x = fixed, side = 0.0f, open = 1.0f;
            if (use3) {
                const float m3 = osc3_.next();
                x += l3 * m3;
                side = -l3 * m3;
                mod3_ = m3;
            }
            const std::uint32_t master = osc1_.phase;
            if (audioMod_) {
                const float m = lerp(mod3_, noise, modMix_);
                const float ratio = pitchTune_ * exp2Mod(m * pitchDepth_);
                open = exp2Mod(m * filtDepth_);
                if (use2) {
                    const float o = l2 * (syncOn_ ? osc2_.nextSyncFm(ratio, master, osc1_.scaled(ratio))
                                                  : osc2_.nextFm(ratio));
                    x += o;
                    side += o;
                }
                x += l1 * osc1_.nextFm(ratio);
            } else {
                if (use2) {
                    const float o = l2 * (syncOn_ ? osc2_.nextSync(master, osc1_.f) : osc2_.next());
                    x += o;
                    side += o;
                }
                x += l1 * osc1_.next();
            }
            if (use1b) x += l1b * osc1b_.next();
            if (useSub) x += ls * sub_.next();
            float cl = fl, cr = fr;
            if (audioMod_) { cl = clampf(fl * open, 0.0005f, 1.0f); cr = clampf(fr * open, 0.0005f, 1.0f); }
            if (stereo) {
                side *= width;
                ch_[0].ladder.tick((tanhFast((x + side) * g + bias) - biasOut) * comp, cl, k);
                ch_[1].ladder.tick((tanhFast((x - side) * g + bias) - biasOut) * comp, cr, k);
                yr[h] = ch_[1].ladder.pole(pole_);
            } else {
                ch_[0].ladder.tick((tanhFast(x * g + bias) - biasOut) * comp, cl, k);
            }
            yl[h] = ch_[0].ladder.pole(pole_);
        }
        const float amp = amp_.next();
        const float vl = ch_[0].hp.hp(ch_[0].decim.process(yl[0], yl[1])) * amp;
        const float vr = stereo ? ch_[1].hp.hp(ch_[1].decim.process(yr[0], yr[1])) * amp : vl;
        out_ = 0.5f * (vl + vr);
        l[i] += vl;
        r[i] += vr;
    }
}

} // namespace zero
