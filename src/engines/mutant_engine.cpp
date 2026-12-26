#include "engines/mutant_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

namespace {
constexpr unsigned kBlock = MutantOsc::kBlock;
static_assert(kBlock == VaEngineBase::kTick, "the oscillator ramps over one control tick");
} // namespace

float CycleEnv::tick(const Times& c, float dt) {
    if (stage_ == 3) {
        if (!c.loop) return v_ = 0.0f;
        trigger();
    }
    t_ += dt * (stage_ == 0 ? c.rise : stage_ == 1 ? c.hold : c.fall);
    for (unsigned guard = 0; t_ >= 1.0f && guard < 4; ++guard) {
        const float rate = stage_ == 0 ? c.rise : stage_ == 1 ? c.hold : c.fall;
        const float left = (t_ - 1.0f) / rate; // seconds already spent in the next stage
        if (++stage_ == 3) {
            if (!c.loop) { from_ = 0.0f; return v_ = 0.0f; }
            stage_ = 0;
            from_ = 0.0f;
        }
        t_ = left * (stage_ == 0 ? c.rise : stage_ == 1 ? c.hold : c.fall);
    }
    t_ = clampf(t_, 0.0f, 1.0f);
    if (stage_ == 0) v_ = from_ + (1.0f - from_) * bend(t_, c.bend);
    else if (stage_ == 1) v_ = 1.0f;
    else v_ = bend(1.0f - t_, c.bend);
    return v_;
}

MutantEngine::MutantEngine() : VaEngineBase("mutant", "MUTANT", EngineCategory::Oscillator, kVoices) {
    info_.tagline = "20 mutant oscillators";
    section("OSC");
    pModel_ = addEnum(1, "MODEL", MutantOsc::modelNames(), 0);
    pWave_ = add(2, "WAVE", 0.0f, 1.0f, 0.0f);
    pTimbre_ = add(3, "TIMBRE", 0.0f, 1.0f, 0.4f);
    pShape_ = add(4, "SHAPE", 0.0f, 1.0f, 0.7f);
    pOctave_ = addEnum(5, "OCTAVE", {"-2", "-1", "0", "+1", "+2"}, 2);
    pTune_ = add(6, "TUNE", -12.0f, 12.0f, 0.0f, "st");
    section("VOICE");
    pVoice_ = addEnum(7, "VOICES", {"POLY", "MONO", "LEGATO", "UNISON"}, 0);
    pGlide_ = addExp(8, "GLIDE", 0.001f, 3.0f, 0.001f, "s");
    pDetune_ = add(9, "DETUNE", 0.0f, 1.0f, 0.4f);
    pSpread_ = add(10, "SPREAD", 0.0f, 1.0f, 0.6f);
    pWheel_ = addEnum(11, "WHEEL", {"VIBRATO", "WAVE", "TIMBRE", "SHAPE", "CUTOFF"}, 0);
    pVolume_ = add(12, "VOLUME", 0.0f, 1.0f, 0.88f);
    section("FILTER");
    pType_ = addEnum(13, "TYPE", VoiceFilter::typeNames(), 0);
    pCutoff_ = addExp(14, "CUTOFF", 20.0f, 20000.0f, 1500.0f, "Hz");
    pReso_ = add(15, "RESO", 0.0f, 1.0f, 0.25f);
    pDrive_ = add(16, "DRIVE", 0.0f, 1.0f, 0.1f);
    section("ENVELOPE");
    pAttack_ = addExp(17, "ATTACK", 0.0005f, 10.0f, 0.004f, "s");
    pDecay_ = addExp(18, "DECAY", 0.005f, 20.0f, 0.8f, "s");
    pSustain_ = add(19, "SUSTAIN", 0.0f, 1.0f, 0.75f);
    pRelease_ = addExp(20, "RELEASE", 0.005f, 20.0f, 0.35f, "s");
    pVca_ = addEnum(25, "VCA", {"ENV", "GATE"}, 0);
    pVelo_ = add(26, "VELOCITY", 0.0f, 1.0f, 0.5f);
    section("CYCLE ENV");
    pCycMode_ = addEnum(27, "CYC MODE", {"ENV", "LOOP", "FREE"}, 0);
    pRise_ = addExp(28, "RISE", 0.001f, 10.0f, 0.01f, "s");
    pHold_ = addExp(29, "HOLD", 0.001f, 10.0f, 0.001f, "s");
    pFall_ = addExp(30, "FALL", 0.001f, 10.0f, 0.3f, "s");
    pBend_ = add(31, "CURVE", -1.0f, 1.0f, 0.5f);
    section("LFO");
    pLfoRate_ = addExp(32, "LFO RATE", 0.03f, 60.0f, 0.6f, "Hz");
    pLfoShape_ = addEnum(33, "LFO SHAPE", {"SINE", "TRI", "SAW UP", "SAW DN", "SQUARE", "S+H", "RANDOM"}, 1);
    pLfoTrig_ = addEnum(34, "LFO TRIG", {"FREE", "NOTE"}, 0);

    // The matrix: id 40 + 5 * source + destination. Depths are bipolar.
    static const char* const kNames[kSources][kDests] = {
        {"CYC>WAVE", "CYC>TIMBRE", "CYC>SHAPE", "CYC>CUTOFF", "CYC>PITCH"},
        {"ENV>WAVE", "ENV>TIMBRE", "ENV>SHAPE", "ENV>CUTOFF", "ENV>PITCH"},
        {"LFO>WAVE", "LFO>TIMBRE", "LFO>SHAPE", "LFO>CUTOFF", "LFO>PITCH"},
        {"PRS>WAVE", "PRS>TIMBRE", "PRS>SHAPE", "PRS>CUTOFF", "PRS>PITCH"},
        {"KEY>WAVE", "KEY>TIMBRE", "KEY>SHAPE", "KEY>CUTOFF", nullptr}};
    static const char* const kPages[kSources] = {"CYCLE TO", "ENV TO", "LFO TO", "PRESS TO", "KEY TO"};
    static constexpr float kDefaults[kSources][kDests] = {
        {0, 0, 0, 0, 0}, {0, 0, 0, 0.40f, 0}, {0, 0.05f, 0, 0, 0}, {0, 0.2f, 0, 0.25f, 0}, {0, 0, 0, 0.35f, 0}};
    for (unsigned s = 0; s < kSources; ++s) {
        section(kPages[s]);
        for (unsigned d = 0; d < kDests; ++d)
            if (kNames[s][d]) pMod_[s][d] = add(40 + 5 * s + d, kNames[s][d], -1.0f, 1.0f, kDefaults[s][d]);
    }
    pMod_[kKey][kToPitch] = pTune_; // never read: the keyboard always sets the pitch

    aliasMacro(21, "WAVE", 2);
    aliasMacro(22, "TIMBRE", 3);
    aliasMacro(23, "SHAPE", 4);
    aliasMacro(24, "CUTOFF", 14);
}

bool MutantEngine::onInitialize() {
    std::uint32_t seed = 101;
    for (Voice& v : voices_) {
        v.osc.prepare(sampleRate(), seed++);
        v.env.setSampleRate(sampleRate() / static_cast<float>(kTick)); // the envelope runs once per tick
        v.lfo.seed(seed);
    }
    for (MutantOsc& o : extra_) o.prepare(sampleRate(), seed++);
    freeLfo_.seed(7);
    gateCoef_ = 1.0f - std::exp(-tickSeconds() / 0.0025f);
    return true;
}

void MutantEngine::onReset() {
    freeLfo_.reset();
    vibrato_.reset();
    freeCycle_.reset();
    playedBefore_ = false;
    panStep_ = 0;
}

void MutantEngine::onParameter(unsigned index) {
    if (index == pAttack_ || index == pDecay_ || index == pSustain_ || index == pRelease_) {
        for (Voice& v : voices_) v.env.setAdsr(target(pAttack_), target(pDecay_), target(pSustain_), target(pRelease_));
    } else if (index == pModel_) {
        model_ = static_cast<MutantModel>(pi(pModel_));
        setVoiceLimit(MutantOsc::heavy(model_) ? 6u : kVoices);
    } else if (index == pType_) {
        type_ = static_cast<VoiceFilter::Type>(pi(pType_));
    } else if (index == pVoice_) {
        const int kind = pi(pVoice_);
        setVoiceMode(kind == kPoly ? VoiceMode::Poly : kind == kMono ? VoiceMode::Mono : VoiceMode::Legato);
    }
}

void MutantEngine::onControl() {
    const float dt = tickSeconds();
    lfoValue_ = freeLfo_.tick(p(pLfoRate_), dt, static_cast<LfoShape>(pi(pLfoShape_)));
    vibratoValue_ = vibrato_.tick(5.4f, dt, LfoShape::Sine);
    cycleTimes_.rise = 1.0f / p(pRise_);
    cycleTimes_.hold = 1.0f / p(pHold_);
    cycleTimes_.fall = 1.0f / p(pFall_);
    cycleTimes_.bend = exp2Fast(4.0f * p(pBend_));
    cycleTimes_.loop = pi(pCycMode_) != 0;
    cycleValue_ = pi(pCycMode_) == 2 ? freeCycle_.tick(cycleTimes_, dt) : 0.0f;
    const float glide = p(pGlide_);
    glideCoef_ = glide <= 0.0015f ? 1.0f : 1.0f - exp2Fast(-6.0f * dt / glide); // 98 % of the way after GLIDE
    setOutputGain(p(pVolume_) * p(pVolume_) * 1.6f);
}

void MutantEngine::adopt(unsigned i) {
    Voice& v = voices_[i];
    v.filter.reset(type_);
    for (unsigned k = 0; k < v.stack; ++k) osc(i, k).setModel(model_);
}

void MutantEngine::voiceStart(unsigned i, int note, float velocity, bool legato) {
    Voice& v = voices_[i];
    const bool fresh = !v.on;
    const int kind = pi(pVoice_);
    const unsigned stack = kind == kUnison ? kStack : 1u;
    v.note = static_cast<float>(note);
    // LEGATO and UNISON slide between tied notes only; MONO and POLY always
    // slide from the last note (GLIDE at its minimum is off).
    v.glides = playedBefore_ && (legato || kind == kMono || kind == kPoly);
    if (!v.glides) v.pitch = v.note;
    else if (fresh) v.pitch = lastPitch_;
    playedBefore_ = true;
    lastPitch_ = v.note;
    v.held = true;
    v.ending = false;
    if (legato && !fresh) return; // a tied note keeps its envelopes
    v.velocity = velocity;
    if (fresh || v.stack != stack) {
        v.stack = stack;
        static constexpr float kSeats[6] = {-0.35f, 0.35f, -0.75f, 0.75f, 0.1f, -0.1f};
        v.pan = kind == kPoly ? kSeats[panStep_++ % 6] : 0.0f;
        v.duck = 1.0f;
        adopt(i);
        if (fresh) {
            v.ampL.snap(0.0f);
            v.ampR.snap(0.0f);
            v.gate = 0.0f;
            v.env.reset();
            v.cycle.reset();
        }
    }
    for (unsigned k = 0; k < v.stack; ++k) osc(i, k).strike(velocity, fresh);
    v.on = true;
    v.env.noteOn();
    v.cycle.trigger();
    if (pi(pLfoTrig_) == 1) v.lfo.retrigger();
}

void MutantEngine::voiceRelease(unsigned i) {
    voices_[i].held = false;
    voices_[i].env.noteOff();
}

void MutantEngine::voiceKill(unsigned i) {
    Voice& v = voices_[i];
    v.on = v.held = v.ending = false;
    v.env.reset();
    v.cycle.reset();
    v.gate = 0.0f;
    v.ampL.snap(0.0f);
    v.ampR.snap(0.0f);
}

void MutantEngine::voiceControl(unsigned i) {
    Voice& v = voices_[i];
    const float dt = tickSeconds();

    // --- modulators
    const float env = v.env.next();
    v.gate += ((v.held ? 1.0f : 0.0f) - v.gate) * gateCoef_;
    const bool gated = pi(pVca_) == 1;
    const bool alive = gated ? (v.held || v.gate > 2.0e-4f) : v.env.active();
    if (!alive && v.ending) { v.on = false; return; } // the last ramp already reached zero
    v.ending = !alive;
    float src[kSources];
    src[kCycle] = pi(pCycMode_) == 2 ? cycleValue_ : v.cycle.tick(cycleTimes_, dt);
    src[kEnv] = env;
    src[kLfo] = pi(pLfoTrig_) == 1 ? v.lfo.tick(p(pLfoRate_), dt, static_cast<LfoShape>(pi(pLfoShape_))) : lfoValue_;
    src[kPress] = pressure();
    src[kKey] = (v.note - 60.0f) * (1.0f / 12.0f);
    const auto sum = [&](Dest d) {
        return src[kCycle] * p(pMod_[kCycle][d]) + src[kEnv] * p(pMod_[kEnv][d]) + src[kLfo] * p(pMod_[kLfo][d]) +
               src[kPress] * p(pMod_[kPress][d]);
    };
    const auto cubic = [&](Source s) { // fine control near zero, two octaves at the end
        const float a = p(pMod_[s][kToPitch]);
        return 24.0f * a * a * a * src[s];
    };
    const int wheel = pi(pWheel_);
    const float key = 0.33f * src[kKey];

    // --- model or filter-type change: fade out, swap, fade in
    if (v.filter.type() != type_ || osc(i, 0).model() != model_) {
        if (v.duck <= 0.0f) adopt(i);
        else v.duck -= 0.125f;
    } else if (v.duck < 1.0f) {
        v.duck += 0.125f;
    }

    // --- oscillator
    v.pitch += (v.note - v.pitch) * (v.glides ? glideCoef_ : 1.0f);
    const float pitch = v.pitch + 12.0f * static_cast<float>(pi(pOctave_) - 2) + p(pTune_) + bend() + cubic(kCycle) +
                        cubic(kEnv) + cubic(kLfo) + cubic(kPress) +
                        (wheel == 0 ? 0.6f * modWheel() * vibratoValue_ : 0.0f);
    MutantOsc::Control c;
    c.wave = clampf(p(pWave_) + sum(kToWave) + key * p(pMod_[kKey][kToWave]) + (wheel == 1 ? modWheel() : 0.0f), 0.0f, 1.0f);
    c.aim = c.wave + target(pWave_) - p(pWave_);
    c.timbre = clampf(p(pTimbre_) + sum(kToTimbre) + key * p(pMod_[kKey][kToTimbre]) + (wheel == 2 ? modWheel() : 0.0f), 0.0f, 1.0f);
    c.shape = clampf(p(pShape_) + sum(kToShape) + key * p(pMod_[kKey][kToShape]) + (wheel == 3 ? modWheel() : 0.0f), 0.0f, 1.0f);
    c.width = p(pSpread_);
    if (v.stack == 1) {
        c.hz = noteToHz(pitch);
        v.osc.control(c);
    } else {
        static constexpr float kOffset[kStack] = {-0.12f, 0.17f, -0.46f, 0.50f, -1.0f, 0.95f};
        const float d = p(pDetune_);
        for (unsigned k = 0; k < v.stack; ++k) {
            c.hz = noteToHz(pitch + 0.7f * d * d * kOffset[k]);
            osc(i, k).control(c);
        }
    }

    // --- filter
    const float velocity = p(pVelo_) * (v.velocity - 1.0f); // 0 at full velocity, down to -VELOCITY
    const float octaves = 6.0f * sum(kToCutoff) + src[kKey] * p(pMod_[kKey][kToCutoff]) + 2.5f * velocity +
                          (wheel == 4 ? 5.0f * modWheel() : 0.0f);
    const float hz = clampf(p(pCutoff_) * exp2Fast(octaves), 18.0f, 20000.0f);
    v.filter.set(hz, p(pReso_), p(pDrive_), v.stack > 1 || v.osc.stereo(), invSampleRate(), kInvTick);

    // --- amplifier
    const float a = clampf(1.0f + velocity, 0.0f, 1.0f);
    const float amp = 0.33f * a * a * (gated ? v.gate : env) * v.duck * v.osc.level() * (alive ? 1.0f : 0.0f) *
                      (v.stack > 1 ? 0.45f : 1.0f);
    const float pan = v.pan * p(pSpread_);
    v.ampL.to(amp * (1.0f - pan), kInvTick);
    v.ampR.to(amp * (1.0f + pan), kInvTick);
}

void MutantEngine::voiceRender(unsigned i, float* l, float* r, unsigned n) {
    Voice& v = voices_[i];
    float a[kBlock], b[kBlock];
    bool stereo = v.osc.render(a, b, n);
    if (v.stack > 1) {
        static constexpr float kPan[kStack] = {-0.25f, 0.25f, 0.65f, -0.65f, -1.0f, 1.0f};
        const float width = target(pSpread_);
        float x[kBlock], y[kBlock];
        for (unsigned k = 0; k < v.stack; ++k) {
            const bool own = k == 0 ? stereo : osc(i, k).render(x, y, n);
            const float *pl = k == 0 ? a : x, *pr = own ? (k == 0 ? b : y) : pl;
            const float gl = 1.0f - kPan[k] * width, gr = 1.0f + kPan[k] * width;
            for (unsigned s = 0; s < n; ++s) {
                const float vl = pl[s] * gl, vr = pr[s] * gr;
                a[s] = k == 0 ? vl : a[s] + vl;
                b[s] = k == 0 ? vr : b[s] + vr;
            }
        }
        stereo = true;
    }
    v.filter.process(a, stereo ? b : nullptr, n);
    const float* right = stereo ? b : a;
    for (unsigned s = 0; s < n; ++s) {
        l[s] += a[s] * v.ampL.next();
        r[s] += right[s] * v.ampR.next();
    }
}

} // namespace zero
