#include "engines/oracle_engine.h"

#include <cmath>

namespace zero {

using namespace dsp;

namespace {
constexpr float kInv12 = 1.0f / 12.0f;
constexpr float kPulse = 0.8f;
constexpr float kPitchDepth = 3.0f; // octaves of PM OSC B at full travel

struct Mix { float saw, pulse, tri, sine; };
constexpr Mix kWaves[5] = {
    {1.0f, 0.0f, 0.0f, 0.0f},      // SAW
    {0.0f, kPulse, 0.0f, 0.0f},    // PULSE
    {0.65f, 0.55f, 0.0f, 0.0f},    // SAW+PLS
    {0.0f, 0.0f, 1.1f, 0.0f},      // TRI
    {0.0f, 0.0f, 0.0f, 1.1f},      // SINE
};
void applyWave(ClassicOsc& o, int i) { o.setWaves(kWaves[i].saw, kWaves[i].pulse, kWaves[i].tri, kWaves[i].sine); }

std::vector<std::string> semitones() {
    std::vector<std::string> v;
    for (int s = -12; s <= 12; ++s) v.push_back((s > 0 ? "+" : "") + std::to_string(s));
    return v;
}
// Alternating pan positions: chords open up, single repeated notes stay near the middle.
constexpr float kPan[OracleEngine::kVoices] = {-0.35f, 0.35f, -0.8f, 0.8f, 0.0f};
constexpr float kUnisonOffset[OracleEngine::kVoices] = {-0.62f, 0.55f, -1.0f, 1.0f, 0.04f};
} // namespace

OracleEngine::OracleEngine() : VaEngineBase("oracle", "ORACLE 5", EngineCategory::VirtualAnalog, kVoices) {
    using namespace oracle_param;
    info_.tagline = "POLY-MOD ANALOG POLY";

    section("OSC A");
    ix_.waveA = addEnum(kWaveA, "A WAVE", {"SAW", "PULSE", "SAW+PLS", "TRI", "SINE"}, 0);
    ix_.rangeA = addEnum(kRangeA, "A RANGE", {"32'", "16'", "8'", "4'", "2'"}, 2);
    ix_.semiA = addEnum(kSemiA, "A SEMI", semitones(), 12);
    ix_.widthA = add(kWidthA, "A WIDTH", 0.03f, 0.97f, 0.5f);
    ix_.sync = addEnum(kSync, "A SYNC", {"OFF", "ON"}, 0);
    section("OSC B");
    ix_.waveB = addEnum(kWaveB, "B WAVE", {"SAW", "PULSE", "SAW+PLS", "TRI", "SINE"}, 0);
    ix_.rangeB = addEnum(kRangeB, "B RANGE", {"LO", "32'", "16'", "8'", "4'", "2'"}, 3);
    ix_.semiB = addEnum(kSemiB, "B SEMI", semitones(), 12);
    ix_.fineB = add(kFineB, "B FINE", -50.0f, 50.0f, 5.0f, "c");
    ix_.widthB = add(kWidthB, "B WIDTH", 0.03f, 0.97f, 0.5f);
    ix_.keysB = addEnum(kKeysB, "B KEYS", {"OFF", "ON"}, 1);
    ix_.loRate = addExp(kLoRate, "B LO RATE", 0.05f, 40.0f, 5.0f, "Hz");
    section("MIXER");
    ix_.levelA = add(kLevelA, "A LEVEL", 0.0f, 1.0f, 0.8f);
    ix_.levelB = add(kLevelB, "B LEVEL", 0.0f, 1.0f, 0.8f);
    ix_.noise = add(kNoise, "NOISE", 0.0f, 1.0f, 0.0f);
    ix_.drive = add(kDrive, "DRIVE", 0.0f, 1.0f, 0.2f);
    section("POLY MOD");
    ix_.pmEnv = add(kPmEnv, "PM ENV", -1.0f, 1.0f, 0.0f);
    ix_.pmOscB = add(kPmOscB, "PM OSC B", 0.0f, 1.0f, 0.0f);
    ix_.pmDest = addEnum(kPmDest, "PM DEST", {"FREQ A", "WIDTH A", "CUTOFF", "FRQ+WID", "FRQ+CUT", "WID+CUT", "ALL"}, 0);
    section("FILTER");
    ix_.filter = addEnum(kFilter, "FILTER", {"LADDER", "STATE V"}, 0);
    ix_.cutoff = addExp(kCutoff, "CUTOFF", 20.0f, 18000.0f, 900.0f, "Hz");
    ix_.reson = add(kReson, "RESON", 0.0f, 1.0f, 0.15f);
    ix_.morph = add(kMorph, "MORPH", 0.0f, 1.0f, 0.0f);
    ix_.envAmt = add(kEnvAmt, "ENV AMT", -1.0f, 1.0f, 0.45f);
    ix_.ktrack = add(kKTrack, "KTRACK", 0.0f, 1.0f, 0.5f);
    ix_.velCut = add(kVelCut, "VEL>CUT", 0.0f, 1.0f, 0.25f);
    section("FILT ENV");
    ix_.fA = addExp(kFAttack, "F ATTACK", 0.001f, 8.0f, 0.004f, "s");
    ix_.fD = addExp(kFDecay, "F DECAY", 0.01f, 12.0f, 0.7f, "s");
    ix_.fS = add(kFSustain, "F SUSTAIN", 0.0f, 1.0f, 0.35f);
    ix_.fR = addExp(kFRelease, "F RELEASE", 0.005f, 12.0f, 0.4f, "s");
    section("AMP");
    ix_.a = addExp(kAttack, "ATTACK", 0.001f, 8.0f, 0.004f, "s");
    ix_.d = addExp(kDecay, "DECAY", 0.01f, 12.0f, 0.8f, "s");
    ix_.s = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.75f);
    ix_.r = addExp(kRelease, "RELEASE", 0.005f, 12.0f, 0.4f, "s");
    ix_.velocity = add(kVelocity, "VELOCITY", 0.0f, 1.0f, 0.6f);
    ix_.volume = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    section("LFO");
    ix_.lfoShape = addEnum(kLfoShape, "LFO SHAPE", {"SINE", "TRI", "SAW UP", "SAW DN", "SQUARE", "S+H", "SMOOTH"}, 1);
    ix_.lfoRate = addExp(kLfoRate, "LFO RATE", 0.05f, 30.0f, 5.2f, "Hz");
    ix_.lfoPitch = add(kLfoPitch, "LFO>PITCH", 0.0f, 1.0f, 0.0f);
    ix_.lfoWidth = add(kLfoWidth, "LFO>WIDTH", 0.0f, 1.0f, 0.0f);
    ix_.lfoCut = add(kLfoCut, "LFO>CUT", 0.0f, 1.0f, 0.0f);
    ix_.lfoFade = add(kLfoFade, "LFO FADE", 0.0f, 4.0f, 0.0f, "s");
    section("VOICE");
    ix_.mode = addEnum(kMode, "MODE", {"POLY", "UNISON", "UNI LEG"}, 0);
    ix_.uniDetune = add(kUniDetune, "UNI DTUNE", 0.0f, 1.0f, 0.3f);
    ix_.glide = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");
    ix_.vintage = add(kVintage, "VINTAGE", 0.0f, 1.0f, 0.3f);
    ix_.spread = add(kSpread, "SPREAD", 0.0f, 1.0f, 0.6f);
    aliasMacro(kMacroCutoff, "CUTOFF", kCutoff);
    aliasMacro(kMacroReson, "RESO", kReson);
    aliasMacro(kMacroEnv, "ENV AMT", kEnvAmt);
    aliasMacro(kMacroPolyMod, "POLY MOD", kPmOscB);
}

bool OracleEngine::onInitialize() {
    NoiseGen n;
    n.seed(1978);
    for (unsigned i = 0; i < kVoices; ++i) {
        Card& c = card_[i];
        c.tune = n.next();
        c.cut = n.next();
        c.pw = n.next();
        c.time = n.next();
        voice_[i].amp.setSampleRate(sampleRate() * kInvTick);
        voice_[i].filt.setSampleRate(sampleRate() * kInvTick);
    }
    onReset();
    return true;
}

void OracleEngine::onReset() {
    rng_.seed(5);
    for (unsigned i = 0; i < kVoices; ++i) {
        // Free-running oscillators with unrelated phases, the same after every reset.
        card_[i].a.phase = 0x1e3779b9u * (i + 1u);
        card_[i].b.phase = 0x7f4a7c15u * (i + 2u);
        card_[i].drift.seed(20u + i);
        card_[i].drift.reset(0x33000000u * i);
        card_[i].silence();
        voice_[i].sounded = false;
    }
    for (HalfbandDecimator& d : decim_) d.reset();
    for (unsigned i = 0; i < 2 * kTick; ++i) osL_[i] = osR_[i] = 0.0f;
    lfo_.seed(9);
    lfo_.reset();
    mixPrimed_ = false;
}

void OracleEngine::updateEnvelopes(unsigned v) {
    const float t = 1.0f + 0.22f * target(ix_.vintage) * card_[v].time;
    voice_[v].amp.setAdsr(target(ix_.a) * t, target(ix_.d) * t, target(ix_.s), target(ix_.r) * t);
    voice_[v].filt.setAdsr(target(ix_.fA) * t, target(ix_.fD) * t, target(ix_.fS), target(ix_.fR) * t);
}

void OracleEngine::onParameter(unsigned i) {
    if ((i >= ix_.fA && i <= ix_.r) || i == ix_.vintage) {
        for (unsigned v = 0; v < kVoices; ++v) updateEnvelopes(v);
    } else if (i == ix_.waveA) {
        for (Card& c : card_) applyWave(c.a, pi(ix_.waveA));
    } else if (i == ix_.waveB) {
        for (Card& c : card_) applyWave(c.b, pi(ix_.waveB));
    } else if (i == ix_.filter) {
        svf_ = pi(ix_.filter) == 1;
        for (Card& c : card_) { c.ladder.reset(); c.svf.reset(); }
    } else if (i == ix_.mode) {
        const int m = pi(ix_.mode);
        unison_ = m != 0;
        setVoiceMode(m == 0 ? VoiceMode::Poly : (m == 1 ? VoiceMode::Mono : VoiceMode::Legato));
        for (unsigned v = 0; v < kVoices; ++v) { // the cards change owner
            voiceKill(v);
            card_[v].silence();
        }
    }
}

void OracleEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& o = voice_[v];
    o.note = static_cast<float>(note);
    if (!o.sounded) o.pitch = o.note; // every voice glides from the last note it played
    if (!o.active) {
        if (unison_) for (Card& c : card_) c.silence();
        else card_[v].silence();
    }
    if (!legato || !o.active) {
        o.struck = velocity;
        if (!o.active) o.velocity = velocity;
        o.amp.noteOn();
        o.filt.noteOn();
        bool alone = true;
        for (unsigned i = 0; i < kVoices; ++i) alone = alone && (i == v || !voice_[i].held);
        if (alone) lfo_.startFade();
    }
    o.active = o.held = o.sounded = true;
}

void OracleEngine::voiceRelease(unsigned v) {
    voice_[v].held = false;
    voice_[v].amp.noteOff();
    voice_[v].filt.noteOff();
}

void OracleEngine::voiceKill(unsigned v) {
    Voice& o = voice_[v];
    o.active = o.held = false;
    o.amp.reset();
    o.filt.reset();
    card_[v].gl.snap(0.0f);
    card_[v].gr.snap(0.0f);
}

void OracleEngine::onControl() {
    const float dt = tickSeconds();
    lfoNow_ = lfo_.tick(p(ix_.lfoRate), dt, static_cast<LfoShape>(pi(ix_.lfoShape)), p(ix_.lfoFade));
    const float lp = p(ix_.lfoPitch);
    vib_ = lfoNow_ * (lp * lp * 12.0f + 0.6f * modWheel() + 0.12f * pressure());
    octA_ = static_cast<float>(12 * (pi(ix_.rangeA) - 2) + pi(ix_.semiA) - 12);
    octB_ = static_cast<float>(12 * (pi(ix_.rangeB) - 3) + pi(ix_.semiB) - 12) + 0.01f * p(ix_.fineB);
    sync_ = pi(ix_.sync) != 0;

    const int dest = pi(ix_.pmDest);
    pmPitch_ = dest == 0 || dest == 3 || dest == 4 || dest == 6;
    pmWidth_ = dest == 1 || dest == 3 || dest == 5 || dest == 6;
    pmCut_ = dest == 2 || dest == 4 || dest == 5 || dest == 6;
    pmB_ = p(ix_.pmOscB);
    // Audio-rate poly-mod raises the mean pitch of OSC A: retune it. A synced A
    // takes its pitch from B, and in the LO range the swing is a vibrato, which
    // is centred already.
    if (pmPitch_ && pmB_ > 1.0e-4f && !sync_ && pi(ix_.rangeB) != 0) {
        const float width = p(ix_.widthB);
        if (tuned_.depth != pmB_ || tuned_.width != width || tuned_.wave != pi(ix_.waveB)) {
            ClassicOsc probe;
            applyWave(probe, pi(ix_.waveB));
            probe.width = pulseWidth(width);
            pmMean_ = 1.0f / probe.meanRatio(kPitchDepth * pmB_ * pmB_);
            tuned_ = {pmB_, width, pi(ix_.waveB)};
        }
        pmTune_ = pmMean_;
    } else {
        pmTune_ = 1.0f;
    }

    const float a = p(ix_.levelA), n = p(ix_.noise);
    const float b = pi(ix_.rangeB) == 0 ? 0.0f : p(ix_.levelB); // in LO, B only modulates
    if (!mixPrimed_) { mixA_ = a; mixB_ = b; mixN_ = n; stepA_ = stepB_ = stepN_ = 0.0f; mixPrimed_ = true; }
    else {
        mixA_ += stepA_ * kTick; mixB_ += stepB_ * kTick; mixN_ += stepN_ * kTick;
        stepA_ = (a - mixA_) * kInvTick; stepB_ = (b - mixB_) * kInvTick; stepN_ = (n - mixN_) * kInvTick;
    }

    tickOffset_ = 0;

    // DRIVE changes the colour, not the loudness.
    const float drive = p(ix_.drive);
    gain_ = 0.42f * exp2Fast(3.2f * drive);
    const float power = std::sqrt(a * a + b * b + 0.4f * n * n) * gain_;
    const float level = satCubic(0.9f * power);
    post_ = 0.50f * p(ix_.volume) / std::sqrt(level * level + 0.02f);
    resonance_ = p(ix_.reson);
    const float m = p(ix_.morph);
    lpW_ = m < 0.5f ? 1.0f : 2.0f - 2.0f * m;
    hpW_ = m > 0.5f ? 1.0f : 2.0f * m;
}

void OracleEngine::controlCard(Card& c, const Voice& v, float env, float amp, float detune, float pan) {
    const float isr = 0.5f * invSampleRate(); // oversampled
    const float vint = p(ix_.vintage);
    const float wander = c.drift.tick(0.4f, tickSeconds(), LfoShape::SmoothRandom);
    const float err = vint * (0.10f * c.tune + 0.05f * wander) + detune;
    const float pitch = v.pitch + bend() + vib_ + err;
    const float pmEnv = p(ix_.pmEnv) * env;

    const float a = pitch + octA_ + (pmPitch_ ? 48.0f * pmEnv : 0.0f);
    c.a.f.setHz(noteToHz(a), isr);
    const float keys = pi(ix_.keysB) != 0 ? pitch : 60.0f + err;
    if (pi(ix_.rangeB) == 0) c.b.f.setHz(p(ix_.loRate) * semisToRatio(keys - 60.0f), isr);
    else c.b.f.setHz(noteToHz(keys + octB_ - vint * 0.06f * c.pw), isr);

    const float pwm = 0.45f * p(ix_.lfoWidth) * lfoNow_ + 0.04f * vint * c.pw;
    c.a.width = pulseWidth(p(ix_.widthA) + pwm + (pmWidth_ ? 0.6f * pmEnv : 0.0f));
    c.b.width = pulseWidth(p(ix_.widthB) + pwm);

    const float amt = p(ix_.envAmt);
    const float amtOct = 7.5f * amt * (0.4f + 0.6f * (amt < 0.0f ? -amt : amt));
    const float oct = amtOct * env + p(ix_.ktrack) * (v.pitch - 60.0f) * kInv12 +
                      p(ix_.velCut) * (v.velocity - 0.75f) * 4.0f + 1.4f * pressure() +
                      3.0f * p(ix_.lfoCut) * lfoNow_ + 0.35f * vint * c.cut + (pmCut_ ? 5.0f * pmEnv : 0.0f);
    const float fc = p(ix_.cutoff) * exp2Fast(oct);
    if (svf_) c.svf.set(fc, resonance_ * 0.94f, isr, 0.5f * kInvTick);
    else c.ladder.set(fc, resonance_, isr, 0.5f * kInvTick);

    // Balance: 1 in the centre, up to +3 dB on one side at the edge.
    const float g = amp * post_;
    c.gl.to(g * (1.0f - pan * (pan > 0.0f ? 0.9f : 0.35f)), kInvTick);
    c.gr.to(g * (1.0f + pan * (pan < 0.0f ? 0.9f : 0.35f)), kInvTick);
}

void OracleEngine::voiceControl(unsigned i) {
    Voice& v = voice_[i];
    const Card& own = card_[i];
    if (!v.amp.active() && own.gl.value <= 1.0e-6f && own.gr.value <= 1.0e-6f) { v.active = false; return; }
    const float glide = p(ix_.glide);
    if (glide > 0.0005f) v.pitch += (v.note - v.pitch) * (1.0f - exp2Fast(-1.4426950f * tickSeconds() / glide));
    else v.pitch = v.note;
    v.velocity += (v.struck - v.velocity) * 0.12f; // ~3 ms
    const float env = v.filt.next();
    const float amp = v.amp.next() * (1.0f - p(ix_.velocity) * (1.0f - v.velocity));
    const float spread = p(ix_.spread);
    if (!unison_) { controlCard(card_[i], v, env, amp, 0.0f, kPan[i] * spread); return; }
    const float d = p(ix_.uniDetune);
    const float width = 0.35f * d * d + 0.12f * d; // up to 47 cents
    for (unsigned c = 0; c < kVoices; ++c)
        controlCard(card_[c], v, env, amp * 0.58f, width * kUnisonOffset[c], kPan[c] * spread);
}

void OracleEngine::voiceRender(unsigned i, float*, float*, unsigned n) {
    if (!unison_) { renderCard(card_[i], n); return; }
    for (Card& c : card_) renderCard(c, n);
}

void OracleEngine::onBus(float* l, float* r, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        l[i] += decim_[0].process(osL_[2 * i], osL_[2 * i + 1]);
        r[i] += decim_[1].process(osR_[2 * i], osR_[2 * i + 1]);
        osL_[2 * i] = osL_[2 * i + 1] = osR_[2 * i] = osR_[2 * i + 1] = 0.0f;
    }
    tickOffset_ += n;
}

void OracleEngine::renderCard(Card& c, unsigned n) {
    const bool pm = pmB_ > 1.0e-4f;
    const bool fmPitch = pm && pmPitch_, fmWidth = pm && pmWidth_, fmCut = pm && pmCut_;
    const bool svf = svf_, sync = sync_;
    const float gain = gain_, lpW = lpW_, hpW = hpW_, tune = pmTune_;
    const float depth = pmB_ * pmB_;
    const float pitchDepth = kPitchDepth * depth, cutDepth = 5.0f * depth, widthDepth = 0.45f * pmB_;
    const std::uint32_t baseWidth = c.a.width;
    const float width = static_cast<float>(baseWidth) * (1.0f / 4294967296.0f);
    const float at = static_cast<float>(tickOffset_);
    float ma = mixA_ + stepA_ * at, mb = mixB_ + stepB_ * at, mn = mixN_ + stepN_ * at;
    const bool useB = pm || mb > 1.0e-5f || stepB_ > 0.0f, useN = mn > 1.0e-5f || stepN_ > 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        const float gl = c.gl.next(), gr = c.gr.next();
        float open = 1.0f;
        for (unsigned j = 2 * i; j < 2 * i + 2; ++j) {
            const std::uint32_t master = c.b.phase;
            float b = 0.0f;
            if (useB) b = c.b.next();
            else c.b.phase += c.b.f.inc; // keeps running: sync and beating stay continuous
            float a;
            if (fmWidth) c.a.width = pulseWidth(width + widthDepth * b);
            if (fmPitch) {
                const float ratio = tune * exp2Mod(pitchDepth * b);
                a = sync ? c.a.nextSyncFm(ratio, master, c.b.f) : c.a.nextFm(ratio);
            } else {
                a = sync ? c.a.nextSync(master, c.b.f) : c.a.next();
            }
            float x = ma * a + mb * b;
            if (useN) x += mn * 1.4f * rng_.next();
            x *= gain;
            float y;
            if (fmCut && (j & 1u) == 0u) open = exp2Mod(cutDepth * b); // every other sample is enough here
            if (svf) {
                if (fmCut) c.svf.tickFm(satCubic(x), open);
                else c.svf.tick(satCubic(x));
                y = lpW * c.svf.lp + hpW * (c.svf.x - c.svf.k * c.svf.bp - c.svf.lp);
            } else {
                y = fmCut ? c.ladder.processFm(x, open) : c.ladder.process(x);
            }
            osL_[j] += y * gl;
            osR_[j] += y * gr;
        }
        ma += stepA_; mb += stepB_; mn += stepN_;
    }
    if (fmWidth) c.a.width = baseWidth;
}

} // namespace zero
