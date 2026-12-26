#include "engines/fm6_engine.h"

#include <cmath>
#include <string>

namespace zero {

using namespace dsp;

namespace {
constexpr float kQ24 = 16777216.0f;
constexpr float kFromQ24 = 1.0f / 33554432.0f;  // one carrier at full level = 2^25 -> 1.0
constexpr float kGain = 0.46f;                  // one full-level carrier at VOLUME 0.8: 0.37 peak
constexpr float kBrightOctaves = 2.5f;           // BRIGHT 1: modulators 15 dB up
constexpr float kLog2A4 = 8.78135971f;          // log2(440)

std::uint8_t toByte(float v, float max) {
    return static_cast<std::uint8_t>(clampf(v, 0.0f, max) + 0.5f);
}

// Within 8 cents of a multiple of 0.5 the ratio is meant to be exact.
float snapRatio(float r) {
    const float q = std::floor(r * 2.0f + 0.5f) * 0.5f;
    return std::fabs(r - q) < 0.0046f * r ? q : r;
}
} // namespace

Fm6Engine::Fm6Engine() : VaEngineBase("fm6", "FM6", EngineCategory::FM, FM6_NVOICE) {
    using namespace fm6_param;
    info_.version = "1.0.0";
    info_.author = "ZERO-OS contributors (core: Google Inc. / P. Gauthier, Apache-2.0)";
    info_.license = "MIT (ZERO-OS adapter); core Apache-2.0";
    info_.tagline = "6-op FM, 32 algos";
    info_.minSampleRate = 44100.0; // the vendored tables are 44.1 kHz
    info_.maxSampleRate = 44100.0;

    section("VOICE");
    std::vector<std::string> algorithms;
    for (int a = 0; a < 32; ++a) algorithms.push_back("ALG " + std::to_string(a + 1));
    alg_ = addEnum(kAlg, "ALGORITHM", algorithms, 4);
    feedback_ = add(kFeedback, "FEEDBACK", 0.0f, 7.0f, 5.0f);
    bright_ = add(kBright, "BRIGHT", -1.0f, 1.0f, 0.0f);
    keyTone_ = add(kKeyTone, "KEY>TONE", 0.0f, 1.0f, 0.0f);
    keyRate_ = add(kKeyRate, "KEY>RATE", 0.0f, 7.0f, 0.0f);
    dualP_ = add(kDual, "DUAL", 0.0f, 1.0f, 0.0f);
    spread_ = add(kSpread, "SPREAD", 0.0f, 1.0f, 0.0f);
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    // Default: a tine electric piano on algorithm 5 (three modulator/carrier
    // pairs), core order: operator 0 is the sixth. Parameters newer than the
    // first version (VEL, KEY>..., BRIGHT, DUAL ...) default to what it did,
    // because a preset that does not list an id gets its default.
    struct OpDefault { float ratio, level, attack, decay, sustain, release; };
    constexpr OpDefault kDefault[kOps] = {
        {1.0f, 0.72f, 95, 38, 0.0f, 50}, {1.0f, 0.90f, 95, 34, 0.0f, 58},   // OP6 > OP5
        {1.0f, 0.70f, 95, 36, 0.0f, 50}, {1.0f, 0.97f, 96, 32, 0.0f, 58},   // OP4 > OP3
        {14.0f, 0.58f, 99, 56, 0.0f, 60}, {1.0f, 0.92f, 97, 34, 0.0f, 58}}; // OP2 > OP1
    static const char* const kPages[kOps] = {"OP 6", "OP 5", "OP 4", "OP 3", "OP 2", "OP 1"};
    for (int op = kOps - 1; op >= 0; --op) { // pages in panel order, OP1 first
        const OpDefault& d = kDefault[op];
        const std::string n = "OP" + std::to_string(kOps - op) + " ";
        const auto define = [&](ParameterId which, const char* what, float min, float max, float def, const char* unit = "") {
            op_[op][which] = add(opParam(op, which), (n + what).c_str(), min, max, def, unit);
        };
        section(kPages[op]);
        define(kOpRatio, "RATIO", 0.5f, 16.0f, d.ratio, "x");
        define(kOpLevel, "LEVEL", 0.0f, 1.0f, d.level);
        define(kOpAttack, "ATT", 0.0f, 99.0f, d.attack);
        define(kOpDecay, "DEC", 0.0f, 99.0f, d.decay);
        define(kOpSustain, "SUS", 0.0f, 1.0f, d.sustain);
        define(kOpRelease, "REL", 0.0f, 99.0f, d.release);
        define(kOpVelocity, "VEL", 0.0f, 7.0f, 2.0f);
    }
    section("LFO");
    lfoRate_ = add(kLfoRate, "LFO RATE", 0.0f, 99.0f, 30.0f);
    lfoDepth_ = add(kLfoDepth, "LFO DEPTH", 0.0f, 99.0f, 0.0f);
    lfoAmd_ = add(kLfoAmd, "LFO AMD", 0.0f, 99.0f, 0.0f);
    lfoDelay_ = add(kLfoDelay, "LFO DELAY", 0.0f, 99.0f, 0.0f);
    lfoWave_ = addEnum(kLfoWave, "LFO WAVE", {"TRI", "SAW DOWN", "SAW UP", "SQUARE", "SINE", "S+H"}, 4);
    section("PITCH");
    transpose_ = add(kTranspose, "TRANSPOSE", -24.0f, 24.0f, 0.0f, "st");
    pitchEnv_ = add(kPitchEnv, "PITCH ENV", -24.0f, 24.0f, 0.0f, "st");
    pitchTime_ = addExp(kPitchTime, "PITCH TIME", 0.005f, 2.0f, 0.05f, "s");
    mode_ = addEnum(kMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);
    glide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");

    aliasMacro(kMacroRatio, "RATIO", opParam(0, kOpRatio));
    aliasMacro(kMacroLevel, "LEVEL", opParam(0, kOpLevel));
    aliasMacro(kMacroFeedback, "FEEDBACK", kFeedback);
    aliasMacro(kMacroLfoDepth, "LFO DEPTH", kLfoDepth);
}

Fm6Engine::~Fm6Engine() {
    if (inst_) fm6_destroy(inst_);
}

bool Fm6Engine::onInitialize() {
    if (inst_) fm6_destroy(inst_); // initialize() may be called again (rate/block change)
    inst_ = fm6_create();
    ratiosPrimed_ = false;
    wheelLfo_.seed(9);
    return inst_ != nullptr;
}

void Fm6Engine::onReset() {
    wheelLfo_.reset();
    lastNote_ = -1.0f;
    ratiosPrimed_ = false;
}

void Fm6Engine::onParameter(unsigned index) {
    if (index == mode_) { setVoiceMode(static_cast<VoiceMode>(pi(mode_))); return; }
    if (!inst_) return; // before initialize(): onInitialize() is followed by a full push
    const float v = target(index);
    if (index == alg_) fm6_patch_set(inst_, FM6_FP_ALG, static_cast<std::uint8_t>(pi(alg_)));
    else if (index == lfoRate_) fm6_patch_set(inst_, FM6_FP_LFS, toByte(v, 99.0f));
    else if (index == lfoDepth_) fm6_patch_set(inst_, FM6_FP_LPMD, toByte(v, 99.0f));
    else if (index == lfoAmd_) fm6_patch_set(inst_, FM6_FP_LAMD, toByte(v, 99.0f));
    else if (index == lfoDelay_) fm6_patch_set(inst_, FM6_FP_LFD, toByte(v, 99.0f));
    else if (index == lfoWave_) fm6_patch_set(inst_, FM6_FP_LFW, static_cast<std::uint8_t>(pi(lfoWave_)));
    else if (index == keyRate_)
        for (int op = 0; op < kOps; ++op) fm6_patch_set(inst_, op * FM6_FP_OP + FM6_FP_RS, toByte(v, 7.0f));
    for (int op = 0; op < kOps; ++op) {
        const int base = op * FM6_FP_OP;
        const unsigned* q = op_[op];
        using namespace fm6_param;
        if (index == q[kOpRatio]) ratioGoal_[op] = std::log2(snapRatio(v));
        else if (index == q[kOpLevel]) fm6_patch_set(inst_, base + FM6_FP_OL, toByte(v * 99.0f, 99.0f));
        else if (index == q[kOpAttack]) fm6_patch_set(inst_, base + FM6_FP_R1, toByte(v, 99.0f));
        else if (index == q[kOpRelease]) fm6_patch_set(inst_, base + FM6_FP_R4, toByte(v, 99.0f));
        else if (index == q[kOpVelocity]) fm6_patch_set(inst_, base + FM6_FP_KVS, toByte(v, 7.0f));
        else if (index == q[kOpDecay] || index == q[kOpSustain]) {
            // Peak, then two decay slopes: the first quarter of the fall is
            // quicker, the way struck and plucked sounds lose their attack.
            const float s = target(q[kOpSustain]) * 99.0f, d = target(q[kOpDecay]);
            fm6_patch_set(inst_, base + FM6_FP_L1, 99);
            fm6_patch_set(inst_, base + FM6_FP_L2, toByte(99.0f - 0.25f * (99.0f - s), 99.0f));
            fm6_patch_set(inst_, base + FM6_FP_L3, toByte(s, 99.0f));
            fm6_patch_set(inst_, base + FM6_FP_L4, 0);
            fm6_patch_set(inst_, base + FM6_FP_R2, toByte(d + 6.0f, 99.0f));
            fm6_patch_set(inst_, base + FM6_FP_R3, toByte(d - 2.0f, 99.0f));
        }
    }
    updateLevels();
}

// Output gain from the carriers of the algorithm: a patch with six carriers is
// a little louder than one with a single carrier, not six times as loud, and
// a quiet mix of operator levels is brought up.
void Fm6Engine::updateLevels() {
    const std::uint32_t carriers = fm6_carrier_mask(static_cast<std::uint32_t>(pi(alg_)));
    float sum = 0.0f;
    for (int op = 0; op < kOps; ++op)
        if ((carriers >> op) & 1u) {
            const float level = target(op_[op][fm6_param::kOpLevel]) * 99.0f;
            if (level >= 0.5f) sum += exp2Fast((level - 99.0f) * 0.125f); // 0.75 dB per step
        }
    autoGain_ = 1.0f / (0.3f + 0.7f * sum);
    // BRIGHT opens the side bands, but the same gain inside the feedback loop
    // would tip it into hunting (a whistle near 15 kHz): take it back there,
    // one feedback step per 6 dB. In algorithm 32 the loop is a carrier.
    const float lift = pi(alg_) == 31 ? 0.0f : clampf(kBrightOctaves * target(bright_), 0.0f, 7.0f);
    fm6_patch_set(inst_, FM6_FP_FB, toByte(target(feedback_) - lift, 7.0f));
    for (int op = 0; op < kOps; ++op) // tremolo on the carriers, a softer wah on the modulators
        fm6_patch_set(inst_, op * FM6_FP_OP + FM6_FP_AMS, (carriers >> op) & 1u ? 2 : 1);
}

void Fm6Engine::onControl() {
    const float dt = tickSeconds();
    for (int op = 0; op < kOps; ++op)
        ratio_[op] = ratiosPrimed_ ? ratio_[op] + (ratioGoal_[op] - ratio_[op]) * 0.12f : ratioGoal_[op];
    ratiosPrimed_ = true;
    glideCoef_ = glideCoef(p(glide_), dt);
    pitchCoef_ = decayCoef(p(pitchTime_), dt);
    wheelVibrato_ = 0.45f * modWheel() * wheelLfo_.tick(5.4f, dt, LfoShape::Sine);
    modLevel_ = kBrightOctaves * p(bright_) + 0.5f * modWheel() + 1.6f * pressure();
    dual_ = p(dualP_) > 0.001f;
}

void Fm6Engine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& s = voices_[v];
    const float n = static_cast<float>(note);
    if (!s.active) {
        s.pitch.jump(lastNote_ >= 0.0f && target(glide_) > 0.002f ? lastNote_ : n);
        s.pos = FM6_QUANTUM;
        s.fresh = true;
    } else if (target(glide_) <= 0.002f) {
        s.pitch.jump(n);
    }
    s.pitch.goal = lastNote_ = n;
    s.active = true;
    if (legato && fm6_voice_live(inst_, static_cast<int>(v))) return;
    fm6_voice_on(inst_, static_cast<int>(v), static_cast<std::uint8_t>(note),
                 static_cast<std::uint8_t>(clampf(velocity, 0.0f, 1.0f) * 127.0f + 0.5f));
    s.pitchEnv.trigger();
}

void Fm6Engine::voiceRelease(unsigned v) { fm6_voice_off(inst_, static_cast<int>(v)); }

void Fm6Engine::voiceKill(unsigned v) {
    voices_[v].active = false;
    voices_[v].pos = FM6_QUANTUM;
    fm6_voice_kill(inst_, static_cast<int>(v));
}

void Fm6Engine::voiceControl(unsigned v) {
    Voice& s = voices_[v];
    if (s.pos == FM6_QUANTUM && !fm6_voice_live(inst_, static_cast<int>(v))) { s.active = false; return; }
    const float key = s.pitch.tick(glideCoef_);
    const float shift = static_cast<float>(static_cast<int>(target(transpose_) + 24.5f) - 24);
    const float st = key + shift + bend() + wheelVibrato_ + p(pitchEnv_) * s.pitchEnv.tick(pitchCoef_);
    s.logHz = kLog2A4 + (st - 69.0f) * (1.0f / 12.0f);
    s.hz = noteToHz(st);
    // Up the keyboard the modulators step back: by KEY>TONE from C3 on, and a
    // little always above C5, where their side bands would pass Nyquist.
    const float octaves = (key + shift - 60.0f) * (1.0f / 12.0f);
    s.toneOffset = -2.0f * p(keyTone_) * octaves - (octaves > 1.0f ? 0.6f * (octaves - 1.0f) : 0.0f);

    static constexpr float kSlotPan[FM6_NVOICE] = {-0.5f, 0.5f, -0.8f, 0.8f, -0.25f, 0.25f, -0.65f, 0.65f, -0.1f, 0.1f};
    const float pan = p(spread_) * kSlotPan[v];
    const float gain = kGain * autoGain_ * p(volume_) * (dual_ ? 0.86f : 1.0f);
    const float gl = gain * (pan > 0.0f ? 1.0f - pan : 1.0f), gr = gain * (pan < 0.0f ? 1.0f + pan : 1.0f);
    if (s.fresh) { s.gainL.snap(gl); s.gainR.snap(gr); s.fresh = false; }
    else { s.gainL.to(gl, kInvTick); s.gainR.to(gr, kInvTick); }
}

void Fm6Engine::renderQuantum(unsigned v) {
    Voice& s = voices_[v];
    s.pos = 0;
    if (!fm6_voice_live(inst_, static_cast<int>(v))) {
        s.left.fill(0.0f);
        s.right.fill(0.0f);
        return;
    }
    std::int32_t ratio[kOps];
    const float top = 0.43f * sampleRate();
    for (int op = 0; op < kOps; ++op) {
        float r = ratio_[op];
        // An operator past Nyquist drops by octaves: still in tune, no fold-back.
        for (float f = s.hz * exp2Fast(r); f > top; f *= 0.5f) r -= 1.0f;
        ratio[op] = static_cast<std::int32_t>(r * kQ24);
    }
    std::int32_t a[FM6_QUANTUM], b[FM6_QUANTUM];
    const float dual = p(dualP_);
    const float cents = dual * (2.5f + 13.0f * dual); // up to 15.5 cents between the two
    const std::int32_t modLevel = static_cast<std::int32_t>(clampf(modLevel_ + s.toneOffset, -8.0f, 5.0f) * kQ24);
    fm6_voice_render(inst_, static_cast<int>(v), a, dual_ ? b : nullptr,
                     static_cast<std::int32_t>(clampf(s.logHz, 0.0f, 15.0f) * kQ24),
                     static_cast<std::int32_t>(cents * (1.0f / 1200.0f) * kQ24), ratio, modLevel);
    if (dual_) {
        for (unsigned i = 0; i < FM6_QUANTUM; ++i) {
            const float x = static_cast<float>(a[i]) * kFromQ24, y = static_cast<float>(b[i]) * kFromQ24;
            s.left[i] = x + 0.25f * y; // each side keeps some of the other for punch
            s.right[i] = y + 0.25f * x;
        }
    } else {
        for (unsigned i = 0; i < FM6_QUANTUM; ++i) s.left[i] = s.right[i] = static_cast<float>(a[i]) * kFromQ24;
    }
}

void Fm6Engine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& s = voices_[v];
    Ramp gl = s.gainL, gr = s.gainR;
    for (unsigned done = 0; done < n;) {
        if (s.pos == FM6_QUANTUM) renderQuantum(v);
        const unsigned left = FM6_QUANTUM - s.pos, k = n - done < left ? n - done : left;
        const float* a = s.left.data() + s.pos;
        const float* b = s.right.data() + s.pos;
        for (unsigned i = 0; i < k; ++i) {
            l[done + i] += a[i] * gl.next();
            r[done + i] += b[i] * gr.next();
        }
        s.pos += k;
        done += k;
    }
    s.gainL = gl;
    s.gainR = gr;
}

} // namespace zero
