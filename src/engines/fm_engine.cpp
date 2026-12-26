#include "engines/fm_engine.h"

#include <string>

namespace zero {

using namespace dsp;

namespace {

// Bit i of from[op] = operator i modulates `op`. Operators only take input
// from lower ones, so one pass in order renders every algorithm.
struct Algorithm {
    const char* name;
    std::uint8_t from[4];
    std::uint8_t carriers;
    std::uint8_t deep; // operators that only modulate other modulators
    float gain;        // per carrier
};
constexpr Algorithm kAlgorithms[9] = {
    {"CHAIN", {0, 1, 2, 4}, 8, 3, 1.0f},          // 1>2>3>4
    {"Y STACK", {0, 0, 3, 4}, 8, 3, 1.0f},        // (1+2)>3>4
    {"BRANCH", {0, 1, 0, 6}, 8, 1, 1.0f},         // 1>2>4, 3>4
    {"STACK+1", {0, 1, 2, 0}, 12, 1, 0.58f},      // 1>2>3, 4
    {"PAIRS", {0, 0, 1, 2}, 12, 0, 0.58f},        // 1>3, 2>4
    {"FAN", {0, 1, 1, 1}, 14, 0, 0.44f},          // 1>2, 1>3, 1>4
    {"PAIR+2", {0, 1, 0, 0}, 14, 0, 0.44f},       // 1>2, 3, 4
    {"ADDITIVE", {0, 0, 0, 0}, 15, 0, 0.36f},     // 1, 2, 3, 4
    {"MULTI MOD", {0, 0, 0, 7}, 8, 0, 1.0f},      // (1+2+3)>4
};

constexpr float kVoiceGain = 0.36f; // full-velocity carrier at VOLUME 0.8: 0.29 peak
constexpr float kDepth = 0.45f;     // turns of modulation at INDEX 1, level 1, velocity term 1
// A stack modulating a modulator spreads its side bands geometrically: at the
// same depth a full CHAIN is plain noise, so the upper stages get less.
constexpr float kDeep = 0.42f;
constexpr float kRange[3] = {1.0f, 2.0f, 4.0f};

std::string opName(const char* what, unsigned op) { return std::string(what) + " OP" + std::to_string(op + 1); }

// RATIO sits on simple ratios when it is within 6 cents of one, so a knob or a
// rounded preset value cannot leave a slow unwanted beat. DETUNE does that.
float snapRatio(float r) {
    const float q = static_cast<float>(static_cast<int>(r * 4.0f + 0.5f)) * 0.25f;
    const float d = r - q;
    return (d < 0.0f ? -d : d) < 0.0035f * r ? q : r;
}
} // namespace

FmEngine::FmEngine() : VaEngineBase("fm", "FM", EngineCategory::FM, 8) {
    using namespace fm_param;
    info_.version = "1.0.0";
    info_.tagline = "4-op FM keys & bells";

    section("ALGO");
    std::vector<std::string> names;
    for (const Algorithm& a : kAlgorithms) names.push_back(a.name);
    topology_ = addEnum(kTopology, "TOPOLOGY", names, 4);
    index_ = add(kMacroIndex, "INDEX", 0.0f, 4.0f, 0.55f);
    feedback_ = add(kFeedback, "FEEDBACK", 0.0f, 0.9f, 0.0f);
    fbSrc_ = addEnum(kFeedbackOp, "FB OP", {"OP4", "OP1"}, 0);
    macroRatio_ = add(kMacroRatio, "RATIO", 0.5f, 2.0f, 1.0f, "x");
    keyIndex_ = add(kKeyIndex, "KEY>INDEX", -1.0f, 1.0f, 0.0f); // + = high keys darker, 6 dB/oct at 1
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    // Default: a tine electric piano on PAIRS. It uses only the original
    // parameters: everything added later stays neutral, because a preset that
    // does not list an id gets its default.
    constexpr float ratio[kOps] = {1.0f, 7.0f, 1.0f, 1.0f};
    constexpr float level[kOps] = {0.55f, 0.32f, 1.0f, 0.75f};
    constexpr float decay[kOps] = {1.6f, 0.45f, 2.8f, 2.4f};
    static const char* const kPages[kOps] = {"OP 1", "OP 2", "OP 3", "OP 4"};
    for (unsigned op = 0; op < kOps; ++op) {
        section(kPages[op]);
        ratioP_[op] = add(kOpRatio1 + op, opName("RATIO", op).c_str(), 0.25f, 8.0f, ratio[op], "x");
        range_[op] = addEnum(kOpRange1 + op, opName("RANGE", op).c_str(), {"x1", "x2", "x4", "FIXED"}, 0);
        detune_[op] = add(kOpDetune1 + op, opName("DET", op).c_str(), -50.0f, 50.0f, 0.0f, "ct");
        level_[op] = add(kOpLevel1 + op, opName("LEVEL", op).c_str(), 0.0f, 1.0f, level[op]);
        waveP_[op] = addEnum(kOpWave1 + op, opName("WAVE", op).c_str(),
                             {"SINE", "ROUND", "HALF", "FULL", "SQUARE", "PEAK"}, 0);
        vel_[op] = add(kOpVelocity1 + op, opName("VEL", op).c_str(), 0.0f, 1.0f, 0.0f);
    }
    for (unsigned op = 0; op < kOps; ++op) {
        if ((op & 1u) == 0u) section(op == 0 ? "ENV 1+2" : "ENV 3+4");
        attack_[op] = addExp(kOpAttack1 + op, opName("ATT", op).c_str(), 0.001f, 4.0f, 0.001f, "s");
        decay_[op] = add(kOpDecay1 + op, opName("DECAY", op).c_str(), 0.02f, 3.0f, decay[op], "s");
        opSustain_[op] = add(kOpSustain1 + op, opName("SUS", op).c_str(), -1.0f, 1.0f, 0.0f); // offset to SUSTAIN
    }
    section("ENV ALL");
    macroDecay_ = add(kMacroDecay, "DECAY", 0.1f, 2.0f, 1.0f, "x");
    sustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.0f);
    release_ = addExp(kRelease, "RELEASE", 0.01f, 8.0f, 0.08f, "s");
    keyDecay_ = add(kKeyDecay, "KEY>DECAY", 0.0f, 1.0f, 0.0f);
    pitchEnv_ = add(kPitchEnv, "PITCH ENV", -36.0f, 36.0f, 0.0f, "st");
    pitchTime_ = addExp(kPitchTime, "PITCH TIME", 0.005f, 2.0f, 0.05f, "s");
    section("FILTER");
    cutoff_ = addExp(kCutoff, "CUTOFF", 60.0f, 18000.0f, 18000.0f, "Hz");
    resonance_ = add(kResonance, "RESONANCE", 0.0f, 1.0f, 0.0f);
    filterEnv_ = add(kFilterEnv, "ENV1>CUT", -6.0f, 6.0f, 0.0f, "oct");
    dualP_ = add(kDual, "DUAL", 0.0f, 1.0f, 0.0f);
    spread_ = add(kSpread, "SPREAD", 0.0f, 1.0f, 0.0f);
    section("LFO/MODE");
    lfoRate_ = addExp(kLfoRate, "LFO RATE", 0.05f, 20.0f, 5.0f, "Hz");
    vibrato_ = add(kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f, "st");
    lfoIndex_ = add(kLfoIndex, "LFO>INDEX", 0.0f, 1.0f, 0.0f);
    lfoDelay_ = add(kLfoDelay, "LFO DELAY", 0.0f, 3.0f, 0.0f, "s");
    mode_ = addEnum(kMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);
    glide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");

    aliasMacro(kMacroFeedback, "FEEDBACK", kFeedback);
}

bool FmEngine::onInitialize() {
    for (Voice& v : voices_)
        for (Op& op : v.op) op.env.setSampleRate(sampleRate() / static_cast<float>(kTick));
    lfoGen_.seed(7);
    return true;
}

void FmEngine::onReset() {
    lfoGen_.reset();
    lastNote_ = -1.0f;
}

void FmEngine::onParameter(unsigned index) {
    if (index == mode_) setVoiceMode(static_cast<VoiceMode>(pi(mode_)));
    envDirty_ = true; // cheap: envelopes are only recomputed for sounding voices
}

void FmEngine::onControl() {
    const float dt = tickSeconds();
    algorithm_ = static_cast<unsigned>(pi(topology_));
    for (unsigned op = 0; op < kOps; ++op) {
        const int range = pi(range_[op]);
        const float cents = p(detune_[op]);
        fixed_[op] = range == 3;
        float r = snapRatio(p(ratioP_[op])) * (fixed_[op] ? 100.0f : kRange[range]);
        if (op == 1) r *= p(macroRatio_);
        ratio_[op] = r * (1.0f + cents * (5.77790e-4f + cents * 1.6692e-7f)); // 2^(cents/1200)
        wave_[op] = static_cast<OpWave>(pi(waveP_[op]));
    }
    feedbackOp_ = pi(fbSrc_) == 0 ? 3u : 0u;
    const float dual = p(dualP_);
    dual_ = dual > 0.001f;
    dualRatio_ = 1.0f + (0.0012f + 0.0088f * dual) * dual; // up to 17 cents between the stacks
    dualGain_ = dual_ ? 0.86f : 1.0f;
    glideCoef_ = glideCoef(p(glide_), dt);
    pitchCoef_ = decayCoef(p(pitchTime_), dt);
    lfo_ = lfoGen_.tick(p(lfoRate_), dt, LfoShape::Sine);
    if (envDirty_) {
        envDirty_ = false;
        for (Voice& v : voices_)
            if (v.active) setEnvelopes(v);
    }
}

void FmEngine::setEnvelopes(Voice& v) {
    // The envelopes used to fall in a straight line; an exponential one needs
    // a longer constant to feel as long as the same DECAY did.
    const float scale = 1.5f * target(macroDecay_) * exp2Fast(-0.7f * target(keyDecay_) * (v.pitch.goal - 60.0f) * (1.0f / 12.0f));
    for (unsigned op = 0; op < kOps; ++op)
        v.op[op].env.setAdsr(target(attack_[op]), target(decay_[op]) * scale,
                             target(sustain_) + target(opSustain_[op]), target(release_));
}

void FmEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& s = voices_[v];
    const float n = static_cast<float>(note);
    if (!s.active) {
        s.pitch.jump(lastNote_ >= 0.0f && target(glide_) > 0.002f ? lastNote_ : n);
        for (Op& op : s.op) {
            op.phase = op.phase2 = 0;
            op.env.reset();
        }
        s.history[0] = s.history[1] = s.history2[0] = s.history2[1] = 0.0f;
        s.filter[0].reset();
        s.filter[1].reset();
        s.dc[0].reset();
        s.dc[1].reset();
        s.fresh = true;
    } else if (target(glide_) <= 0.002f) {
        s.pitch.jump(n);
    }
    s.pitch.goal = lastNote_ = n;
    s.velocity = velocity;
    s.active = true;
    s.ending = false;
    setEnvelopes(s);
    if (legato) return;
    for (Op& op : s.op) op.env.noteOn();
    s.pitchEnv.trigger();
    s.lfoFade = 0.0f;
}

void FmEngine::voiceRelease(unsigned v) {
    for (Op& op : voices_[v].op) op.env.noteOff();
}

void FmEngine::voiceKill(unsigned v) {
    voices_[v].active = false;
    for (Op& op : voices_[v].op) op.env.reset();
}

void FmEngine::voiceControl(unsigned v) {
    Voice& s = voices_[v];
    if (s.ending) { s.active = false; return; }
    const Algorithm& alg = kAlgorithms[algorithm_];
    float env[kOps];
    bool sounding = false;
    for (unsigned op = 0; op < kOps; ++op) {
        env[op] = s.op[op].env.next();
        if ((alg.carriers >> op) & 1u) sounding = sounding || s.op[op].env.active();
    }
    s.ending = !sounding;

    const float dt = tickSeconds();
    const float delay = p(lfoDelay_);
    s.lfoFade = delay > 0.01f ? clampf(s.lfoFade + dt / delay, 0.0f, 1.0f) : 1.0f;
    const float lfo = lfo_ * s.lfoFade;
    const float key = s.pitch.tick(glideCoef_);
    const float hz = noteToHz(key + bend() + p(vibrato_) * lfo + 0.5f * modWheel() * lfo_
                              + p(pitchEnv_) * s.pitchEnv.tick(pitchCoef_));

    // Modulation depth: velocity, key scaling, LFO, wheel and pressure.
    float depth = kDepth * p(index_) * (0.2f + 2.2f * s.velocity);
    depth *= exp2Fast(-p(keyIndex_) * (key - 60.0f) * (1.0f / 12.0f));
    depth *= 1.0f + 0.6f * p(lfoIndex_) * lfo + 0.35f * modWheel() + 0.8f * pressure();
    depth = depth / (1.0f + 0.4f * depth); // the last third of the knob bends instead of turning to noise
    const float loud = kVoiceGain * alg.gain * s.velocity * p(volume_) * dualGain_;

    float amp[kOps], band[kOps], lowest = 0.5f * sampleRate();
    float hzOp[kOps];
    for (unsigned op = 0; op < kOps; ++op) {
        const float f = ratio_[op] * (fixed_[op] ? 1.0f : hz);
        hzOp[op] = f;
        if (((alg.carriers >> op) & 1u) && f < lowest) lowest = f;
        s.op[op].inc = hzToInc(f, invSampleRate());
        if (dual_) s.op[op].inc2 = hzToInc(f * dualRatio_, invSampleRate());
        else s.op[op].phase2 = s.op[op].phase;
        const float a = env[op] * p(level_[op]) * (1.0f - p(vel_[op]) * (1.0f - s.velocity));
        amp[op] = a * (((alg.carriers >> op) & 1u) ? loud * clampf((0.47f * sampleRate() - f) * 5.0e-4f, 0.0f, 1.0f)
                                                   : ((alg.deep >> op) & 1u ? kDeep * depth : depth));
        // Bandwidth of what reaches this operator, Carson style: a modulator of
        // bandwidth B and depth beta (radians) spreads the spectrum by about
        // (beta + 1.5) B, and by one weak pair of side bands (2.5 beta B covers
        // it) when beta < 1. Depth that would pass the limit is taken off. An
        // operator that feeds another one gets less room: its side bands are
        // spread again by the next stage.
        const bool carrier = ((alg.carriers >> op) & 1u) != 0u;
        float dev = 0.0f, widest = 0.0f;
        for (unsigned m = 0; m < op; ++m)
            if ((alg.from[op] >> m) & 1u) {
                dev += kTwoPi * amp[m] * band[m];
                widest = band[m] > widest ? band[m] : widest;
            }
        const float room = (carrier ? 0.45f : 0.25f) * sampleRate() - f;
        const float most = room <= 0.0f ? 0.0f : (room < 2.5f * widest ? 0.4f * room : room - 1.5f * widest);
        if (dev > most) {
            const float k = most / dev;
            for (unsigned m = 0; m < op; ++m)
                if ((alg.from[op] >> m) & 1u) amp[m] *= k;
            dev = most;
        }
        band[op] = f + dev;
    }
    // Feedback: on OP4 it scales with INDEX like any other modulation; on OP1
    // it is the classic self-modulated top operator. Fades out in the top
    // octaves, where a saw-like wave would alias.
    const float fbEnv = env[feedbackOp_] * p(level_[feedbackOp_]);
    float fb = p(feedback_) * fbEnv * (feedbackOp_ == 3u ? 0.5f * depth : 0.3f);
    fb *= clampf(1.3f - hzOp[feedbackOp_] * 2.2e-4f, 0.0f, 1.0f);
    // Steep waves raise the loop gain: without this SQUARE whistles near fs/3.
    static constexpr float kWaveFeedback[6] = {1.0f, 0.7f, 0.8f, 0.6f, 0.28f, 0.4f};
    fb *= kWaveFeedback[static_cast<unsigned>(wave_[feedbackOp_])];
    fb = fb / (1.0f + 3.0f * fb); // saw-like around half way, rough at the top, never white noise

    // Two or more carriers fan out inside the voice, a single one per voice slot.
    static constexpr float kSlotPan[8] = {-0.5f, 0.5f, -0.8f, 0.8f, -0.25f, 0.25f, -0.65f, 0.65f};
    static constexpr float kOpPan[kOps] = {0.35f, -0.35f, -0.8f, 0.8f};
    const bool single = (alg.carriers & (alg.carriers - 1u)) == 0u;
    for (unsigned op = 0; op < kOps; ++op) {
        const float pan = p(spread_) * (single ? kSlotPan[v & 7u] : kOpPan[op]);
        s.panL[op] = pan > 0.0f ? 1.0f - pan : 1.0f;
        s.panR[op] = pan < 0.0f ? 1.0f + pan : 1.0f;
        if (s.fresh) s.op[op].amp.snap((alg.carriers >> op) & 1u ? 0.0f : amp[op]);
        s.op[op].amp.to(amp[op], kInvTick);
    }
    if (s.fresh) s.feedback.snap(fb);
    else s.feedback.to(fb, kInvTick);
    s.fresh = false;

    // Operators at nearly the same frequency (DET at ratio 1:1) leave a subsonic
    // difference tone, exact ones a DC step at every note: neither is heard,
    // both eat headroom. A high-pass well under the lowest carrier takes them.
    s.dc[0].r = s.dc[1].r = 1.0f - kTwoPi * (lowest > 80.0f ? 0.12f * lowest : 10.0f) * invSampleRate();

    // The filter is skipped while it is wide open.
    const float cutoff = p(cutoff_), octaves = p(filterEnv_) * env[0];
    s.stereo = dual_ || p(spread_) > 0.0f;
    const bool on = cutoff < 17500.0f;
    if (on) {
        const float hzCut = cutoff * exp2Fast(clampf(octaves + 1.2f * pressure(), -8.0f, 8.0f));
        for (unsigned side = 0; side < (s.stereo ? 2u : 1u); ++side) {
            if (!s.filtered || (side == 1u && !s.stereo)) s.filter[side].reset();
            s.filter[side].set(hzCut, 0.92f * p(resonance_), invSampleRate(), kInvTick);
        }
        if (!s.stereo) s.filter[1] = s.filter[0]; // ready if SPREAD or DUAL comes in
    }
    s.filtered = on;
}

void FmEngine::renderStack(Voice& s, bool second, float* l, float* r, unsigned n) {
    const Algorithm& alg = kAlgorithms[algorithm_];
    float buf[kOps][kTick], sum[kTick];
    float(&history)[2] = second ? s.history2 : s.history;
    // The double leans to the other side; both keep some centre for punch.
    constexpr float kFar = 0.25f;
    unsigned live = 0; // operators that produced a signal in this chunk
    for (unsigned op = 0; op < kOps; ++op) {
        Op& o = s.op[op];
        std::uint32_t& phase = second ? o.phase2 : o.phase;
        const std::uint32_t inc = second ? o.inc2 : o.inc;
        const float end = o.amp.value + o.amp.inc * static_cast<float>(n);
        if (o.amp.value < 1.0e-6f && end < 1.0e-6f) {
            o.amp.value = end;
            phase += inc * n;
            continue;
        }
        const float* mod = nullptr;
        for (unsigned m = 0; m < op; ++m) {
            if (!(((alg.from[op] & live) >> m) & 1u)) continue;
            if (!mod) { mod = buf[m]; continue; }
            for (unsigned i = 0; i < n; ++i) sum[i] = mod[i] + buf[m][i];
            mod = sum;
        }
        if (op == feedbackOp_ && (s.feedback.value > 1.0e-4f || s.feedback.inc > 0.0f))
            opFeedback(wave_[op], buf[op], mod, phase, inc, o.amp, s.feedback, history, n);
        else
            opRun(wave_[op], buf[op], mod, phase, inc, o.amp, n);
        live |= 1u << op;
        if (!((alg.carriers >> op) & 1u)) continue;
        float gl = s.panL[op], gr = s.panR[op];
        if (dual_) (second ? gl : gr) *= kFar;
        for (unsigned i = 0; i < n; ++i) {
            l[i] += buf[op][i] * gl;
            r[i] += buf[op][i] * gr;
        }
    }
}

void FmEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& s = voices_[v];
    float vl[kTick] = {}, vr[kTick] = {};
    if (dual_) {
        Ramp amp[kOps];
        for (unsigned op = 0; op < kOps; ++op) amp[op] = s.op[op].amp;
        const Ramp fb = s.feedback;
        renderStack(s, true, vl, vr, n);
        for (unsigned op = 0; op < kOps; ++op) s.op[op].amp = amp[op];
        s.feedback = fb;
    }
    renderStack(s, false, vl, vr, n);
    // Local copies: through the members every sample would go to memory and back.
    DcBlocker d0 = s.dc[0];
    if (s.stereo) {
        DcBlocker d1 = s.dc[1];
        for (unsigned i = 0; i < n; ++i) {
            vl[i] = d0.process(vl[i]);
            vr[i] = d1.process(vr[i]);
        }
        s.dc[1] = d1;
    } else {
        for (unsigned i = 0; i < n; ++i) vl[i] = d0.process(vl[i]);
        s.dc[1] = d0; // ready if SPREAD or DUAL comes in
    }
    s.dc[0] = d0;
    if (!s.filtered) {
        const float* right = s.stereo ? vr : vl;
        for (unsigned i = 0; i < n; ++i) {
            l[i] += vl[i];
            r[i] += right[i];
        }
        return;
    }
    SvfFilter f0 = s.filter[0];
    if (s.stereo) {
        SvfFilter f1 = s.filter[1];
        for (unsigned i = 0; i < n; ++i) {
            f0.tick(vl[i]);
            f1.tick(vr[i]);
            l[i] += f0.lp;
            r[i] += f1.lp;
        }
        s.filter[1] = f1;
    } else {
        for (unsigned i = 0; i < n; ++i) {
            f0.tick(vl[i]);
            l[i] += f0.lp;
            r[i] += f0.lp;
        }
    }
    s.filter[0] = f0;
}

} // namespace zero
