#include "engines/felucca/felucca_port_engine.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace zero {

using namespace dsp;

namespace {

namespace felucca_param {
constexpr ParameterId kE0 = 1;                                  // 1..8: the core's EDIT params
constexpr ParameterId kAtk = 9, kDec = 10, kSus = 11, kRel = 12;
constexpr ParameterId kFtype = 13;                              // analog filter type 0..2
constexpr ParameterId kVolume = 14;
constexpr ParameterId kVoiceMode = 30, kGlide = 31, kStack = 32, kDetune = 33, kSpread = 34, kDrift = 35, kSub = 36;
constexpr ParameterId kFilter = 40, kCutoff = 41, kReso = 42, kKeyTrack = 43, kVelFilter = 44;
constexpr ParameterId kFltEnv = 50, kFltAttack = 51, kFltDecay = 52, kFltSustain = 53, kEnvTone = 54;
constexpr ParameterId kLfoRate = 60, kLfoShape = 61, kLfoPitch = 62, kLfoTone = 63, kLfoShapeMod = 64, kLfoFilter = 65, kLfoAmp = 66;
constexpr ParameterId kDrive = 70;
} // namespace felucca_param

// Per core: what the adapter shows and how it treats it.
struct Core {
    const char* tagline;
    EngineCategory category;
    std::uint8_t macro[4];      // EDIT params (0..7) behind CC 21..24
    const char* tone;           // what the core's cutoff input is called, 0 = none
    const char* shape;          // the same for its shape input
    float gain;                 // evens out the loudness of the six
};
constexpr Core kCores[FE_ENGINE_COUNT] = {
    {"VIRTUAL ANALOG STACK", EngineCategory::VirtualAnalog, {4, 5, 6, 2}, "CUT", "PW", 0.95f},
    {"PHASE DISTORTION", EngineCategory::VirtualAnalog, {2, 7, 1, 4}, "DCW", nullptr, 0.72f},
    {"CONSOLE CHIP VOICES", EngineCategory::Chiptune, {7, 3, 4, 5}, "TONE", "DUTY", 0.9f},
    {"THREE OSC CHIP SYNTH", EngineCategory::Chiptune, {5, 6, 3, 0}, "CUT", "PW", 0.95f},
    {"TUNED NOISE MACHINE", EngineCategory::Other, {2, 3, 1, 6}, "FREQ", "COLR", 1.45f},
    {"DRAWBARS AND ROTOR", EngineCategory::Other, {0, 4, 6, 7}, nullptr, nullptr, 0.9f},
};

// STACK: the core voices of one key, in semitones. The even ones go to the
// left, the odd ones to the right.
struct Stack { const char* name; std::uint8_t count; std::int8_t semis[4]; };
constexpr Stack kStacks[] = {
    {"OFF", 1, {0, 0, 0, 0}},     {"DUAL", 2, {0, 0, 0, 0}},     {"QUAD", 4, {0, 0, 0, 0}},
    {"OCTAVE", 2, {0, 12, 0, 0}}, {"SUB OCT", 2, {0, -12, 0, 0}}, {"FIFTH", 2, {0, 7, 0, 0}},
    {"POWER", 4, {0, 7, 12, -12}}, {"MAJOR", 4, {0, 4, 7, 12}},  {"MINOR", 4, {0, 3, 7, 12}},
    {"SUS4", 4, {0, 5, 7, 12}},   {"MIN7", 4, {0, 3, 7, 10}},    {"MAJ7", 4, {0, 4, 7, 11}},
};
constexpr unsigned kStackCount = sizeof(kStacks) / sizeof(kStacks[0]);
// Detune of the slots, and the phases they start at.
constexpr float kDetuneAt[4] = {-1.0f, 1.0f, 0.42f, -0.37f};
constexpr std::uint32_t kPhaseAt[4] = {0u, 0x5A3C1000u, 0x9E5D3000u, 0xC7317000u};

} // namespace

FeluccaPortEngine::FeluccaPortEngine(int engineIndex, const char* id, const char* displayName)
    : VaEngineBase(id, displayName, kCores[engineIndex].category, kVoices), core_(engineIndex) {
    using namespace felucca_param;
    const Core& c = kCores[core_];
    info_.author = "Felucca-Engines (MIT) ported by ZERO-OS contributors";
    info_.license = "MIT";
    info_.tagline = c.tagline;
    info_.minSampleRate = info_.maxSampleRate = 44100.0; // the vendored tables are 44.1 kHz

    const char* labels[8] = {};
    for (int i = 0; i < 8; ++i) {
        if ((i & 3) == 0) section(fe_page_title(core_, i / 4));
        std::int16_t mn = 0, mx = 127, def = 0;
        fe_edit_desc(core_, i, &labels[i], &mn, &mx, &def);
        const ParameterId pid = kE0 + static_cast<ParameterId>(i);
        // Upstream's name arrays are not 0-terminated; the value count is the
        // param's min..max range.
        const char* const* names = fe_edit_is_enum(core_, i) ? fe_edit_names(core_, i) : nullptr;
        if (names) edit_[i] = addEnum(pid, labels[i], std::vector<std::string>(names, names + (mx - mn + 1)), static_cast<unsigned>(def - mn));
        else edit_[i] = add(pid, labels[i], mn, mx, def);
    }
    ftype_ = addEnum(kFtype, "FTYPE", {"LP", "BP", "HP"}, 0);

    section("AMP");
    amp_[0] = add(kAtk, "ATK", 0.0f, 127.0f, 8.0f);
    amp_[1] = add(kDec, "DEC", 0.0f, 127.0f, 40.0f);
    amp_[2] = add(kSus, "SUS", 0.0f, 127.0f, 100.0f);
    amp_[3] = add(kRel, "REL", 0.0f, 127.0f, 40.0f);

    section("STACK");
    std::vector<std::string> stacks;
    for (const Stack& s : kStacks) stacks.emplace_back(s.name);
    stack_ = addEnum(felucca_param::kStack, "STACK", stacks, 0);
    detune_ = add(kDetune, "DETUNE", 0.0f, 60.0f, 9.0f, "ct");
    spread_ = add(kSpread, "SPREAD", 0.0f, 1.0f, 0.0f);
    drift_ = add(kDrift, "DRIFT", 0.0f, 1.0f, 0.0f);
    sub_ = add(kSub, "SUB SINE", 0.0f, 1.0f, 0.0f);
    mode_ = addEnum(kVoiceMode, "VOICE MODE", {"POLY", "MONO", "LEGATO"}, 0);
    glide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f);

    section("LADDER");
    filter_ = addEnum(kFilter, "FLT TYPE", {"OFF", "LP24", "LP12", "BP12", "HP24"}, 0);
    cutoff_ = addExp(kCutoff, "FLT CUT", 30.0f, 18000.0f, 2500.0f, "Hz");
    reso_ = add(kReso, "FLT RES", 0.0f, 1.0f, 0.2f);
    keyTrack_ = add(kKeyTrack, "FLT KEY", 0.0f, 1.0f, 0.4f);
    velFilter_ = add(kVelFilter, "VEL>FLT", 0.0f, 1.0f, 0.0f);

    section("MOD ENV");
    fltAttack_ = addExp(kFltAttack, "ENV ATK", 0.001f, 6.0f, 0.002f, "s");
    fltDecay_ = addExp(kFltDecay, "ENV DEC", 0.01f, 12.0f, 0.4f, "s");
    fltSustain_ = add(kFltSustain, "ENV SUS", 0.0f, 1.0f, 0.0f);
    fltEnv_ = add(kFltEnv, "ENV>FLT", -5.0f, 7.0f, 0.0f, "oct");
    hasTone_ = c.tone != nullptr;
    hasShape_ = c.shape != nullptr;
    if (hasTone_) envTone_ = add(kEnvTone, (std::string("ENV>") + c.tone).c_str(), -1.0f, 1.0f, 0.0f);

    section("LFO");
    lfoRate_ = addExp(kLfoRate, "LFO RATE", 0.03f, 30.0f, 5.0f, "Hz");
    lfoShape_ = addEnum(kLfoShape, "LFO SHAPE", {"SINE", "TRI", "SAW", "RAMP", "SQUARE", "S+H", "DRIFT"}, 0);
    lfoPitch_ = add(kLfoPitch, "LFO>PITCH", -1.0f, 1.0f, 0.0f);
    if (hasTone_) lfoTone_ = add(kLfoTone, (std::string("LFO>") + c.tone).c_str(), -1.0f, 1.0f, 0.0f);
    if (hasShape_) lfoShapeMod_ = add(kLfoShapeMod, (std::string("LFO>") + c.shape).c_str(), -1.0f, 1.0f, 0.0f);
    lfoFilter_ = add(kLfoFilter, "LFO>FLT", -1.0f, 1.0f, 0.0f);
    lfoAmp_ = add(kLfoAmp, "LFO>AMP", 0.0f, 1.0f, 0.0f);

    section("OUT");
    drive2_ = add(kDrive, "DRIVE", 0.0f, 1.0f, 0.0f);
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    for (unsigned i = 0; i < 4; ++i) aliasMacro(21 + i, labels[c.macro[i]], kE0 + c.macro[i]);
}

FeluccaPortEngine::~FeluccaPortEngine() { fe_destroy(inst_); }

bool FeluccaPortEngine::onInitialize() {
    if (!inst_) inst_ = fe_create();
    if (!inst_) return false;
    fe_select_engine(inst_, core_);
    // The filter envelope runs once per control tick.
    for (Voice& v : v_) v.env.setSampleRate(sampleRate() / static_cast<float>(kTick));
    return true;
}

void FeluccaPortEngine::onReset() {
    if (inst_) fe_panic(inst_);
    tick_ = 0;
    grid_ = false;
    lfo_.reset();
    lfo_.seed(4321);
    vib_.reset();
    lfoValue_ = vibValue_ = 0.0f;
    drive_.snap(1.0f);
    driveBack_.snap(1.0f);
    driveMix_.snap(0.0f);
}

void FeluccaPortEngine::onParameter(unsigned index) {
    if (index == mode_) setVoiceMode(static_cast<VoiceMode>(pi(mode_)));
    // Four slots a key: six keys, to stay inside the CPU of a Pi Zero.
    if (index == stack_) setVoiceLimit(kStacks[pi(stack_)].count == 4 ? 6 : kVoices);
}

void FeluccaPortEngine::voiceKill(unsigned i) {
    Voice& v = v_[i];
    if (inst_)
        for (unsigned u = 0; u < kStack; ++u) fe_kill_slot(inst_, static_cast<int>(slot(i, u)));
    v.used = v.waiting = false;
    v.env.reset();
    v.rng.seed(60 + i * 7);
    for (unsigned u = 0; u < kStack; ++u) v.drift[u] = v.driftGoal[u] = 0.0f;
    v.flt.reset();
    for (auto& m : v.mix)
        for (float& s : m) s = 0.0f;
    v.pos = 0;
}

void FeluccaPortEngine::voiceStart(unsigned i, int note, float velocity, bool legato) {
    Voice& v = v_[i];
    const float from = v.used ? v.pitch : lastNote_;
    v.note = lastNote_ = static_cast<float>(note);
    v.pitch = target(glide_) > 0.005f ? from : v.note;
    if (legato && v.used) {
        for (unsigned u = 0; u < v.count; ++u) fe_set_note(inst_, static_cast<int>(slot(i, u)), static_cast<std::uint8_t>(note));
        return;
    }
    const Stack& stack = kStacks[pi(stack_)];
    // A stack that shrinks while its voice sounds fades the slots it loses.
    for (unsigned u = stack.count; u < kStack; ++u) fe_note_off(inst_, static_cast<int>(slot(i, u)));
    const std::uint8_t vel = static_cast<std::uint8_t>(velocity * 127.0f + 0.5f);
    for (unsigned u = 0; u < stack.count; ++u) {
        const int s = static_cast<int>(slot(i, u));
        const bool fresh = !fe_slot_active(inst_, s);
        const int key = std::clamp(note + stack.semis[u], 0, 127);
        // `fine` also seeds the noise core: every slot its own noise.
        fe_note_on(inst_, s, static_cast<std::uint8_t>(key), vel, static_cast<std::int32_t>(u));
        if (fresh && u > 0) fe_shift_phase(inst_, s, kPhaseAt[u]);
    }
    if (!v.used) {
        v.waiting = true;
        v.flt.reset();
        v.env.reset();
        v.subPh = 0;
        v.sub.snap(0.0f);
        v.pos = 0;
        for (auto& m : v.mix)
            for (float& s : m) s = 0.0f;
    }
    v.fresh = !v.used;
    v.startTick = tick_;
    v.count = stack.count;
    v.vel = velocity;
    v.used = true;
    v.tail = 0;
    v.env.noteOn();
}

void FeluccaPortEngine::voiceRelease(unsigned i) {
    for (unsigned u = 0; u < kStack; ++u) fe_note_off(inst_, static_cast<int>(slot(i, u)));
    v_[i].env.noteOff();
}

void FeluccaPortEngine::onControl() {
    // The cores have a clock of their own: a quantum every second tick.
    grid_ = (++tick_ & 1u) != 0;
    lfoValue_ = lfo_.tick(p(lfoRate_), tickSeconds(), static_cast<LfoShape>(pi(lfoShape_)));
    vibValue_ = vib_.tick(5.6f, tickSeconds(), LfoShape::Sine);
    const float d = p(drive2_);
    const float push = 1.0f + 9.0f * d * d;
    drive_.to(push, kInvTick);
    driveBack_.to(1.0f / (0.7f + 0.3f * push), kInvTick); // louder, but not by the whole gain
    driveMix_.to(std::min(1.0f, 4.0f * d), kInvTick);
    if (!grid_) return;

    // Envelope rates cost three exponentials: only when a time has moved.
    const float times[4] = {p(fltAttack_), p(fltDecay_), p(fltSustain_), 0.001f + 0.0029f * p(amp_[3])};
    if (!std::equal(times, times + 4, envTimes_)) {
        std::copy(times, times + 4, envTimes_);
        for (Voice& v : v_) v.env.setAdsr(times[0], times[1], times[2], times[3]);
    }
    for (int k = 0; k < 8; ++k) {
        float value = target(edit_[k]);
        // The chip core has no input for its pulse width: move the parameter.
        if (core_ == FE_ENGINE_LOFI && k == 2) value = clampf(value + 63.0f * p(lfoShapeMod_) * lfoValue_, 0.0f, 127.0f);
        // Mod wheel: the rotor of the organ speeds up.
        if (core_ == FE_ENGINE_WHEEL && k == 7 && modWheel() > 0.5f) value = 2.0f;
        fe_set_param(inst_, FE_P_E0 + k, static_cast<std::int16_t>(std::lround(value)));
    }
    for (int k = 0; k < 4; ++k) fe_set_param(inst_, FE_P_ATK + k, static_cast<std::int16_t>(std::lround(target(amp_[k]))));
    fe_set_param(inst_, FE_P_FTYPE, static_cast<std::int16_t>(pi(ftype_)));
    fe_begin_quantum(inst_);
}

// 32 samples of all the core voices of one key.
void FeluccaPortEngine::renderQuantum(unsigned i) {
    Voice& v = v_[i];
    const float dt = 2.0f * tickSeconds();
    v.waiting = false;
    v.pos = 0;

    const float glide = p(glide_);
    if (glide > 0.005f) v.pitch += (v.note - v.pitch) * (1.0f - exp2Fast(-5.0f * dt / (0.02f + 1.5f * glide * glide)));
    else v.pitch = v.note;
    const bool organ = core_ == FE_ENGINE_WHEEL;
    const float lfoDepth = p(lfoPitch_);
    const float semis = v.pitch + bend() + lfoValue_ * lfoDepth * (lfoDepth < 0.0f ? -lfoDepth : lfoDepth) * 12.0f +
                        vibValue_ * modWheel() * (organ ? 0.0f : 0.35f);
    const float env = v.env.value();

    fe_mod_t mod{};
    if (hasTone_)
        mod.cutoff_mod = static_cast<std::int32_t>(clampf(p(envTone_) * env + p(lfoTone_) * lfoValue_ * 0.5f + 0.25f * pressure(), -1.0f, 1.0f) * 127.0f * 256.0f);
    if (hasShape_ && core_ != FE_ENGINE_LOFI)
        mod.shape_mod = static_cast<std::int32_t>(p(lfoShapeMod_) * lfoValue_ * 127.0f * 256.0f);

    std::int32_t sum[2][kQuantum] = {};
    const Stack& stack = kStacks[pi(stack_)];
    bool sounding = false;
    float peakAmp = 0.0f;
    const float drift = p(drift_);
    for (unsigned u = 0; u < kStack; ++u) {
        const int s = static_cast<int>(slot(i, u));
        if (!fe_slot_active(inst_, s)) continue;
        // Slow random walk of the tuning, a new goal about four times a second.
        if ((v.rng.nextU32() >> 24) < 2u) v.driftGoal[u] = v.rng.next();
        v.drift[u] += (v.driftGoal[u] - v.drift[u]) * 0.004f;
        float cents = drift * v.drift[u] * 25.0f;
        if (v.count > 1) cents += kDetuneAt[u] * 0.5f * p(detune_);
        const float pitch16 = clampf((semis + static_cast<float>(u < v.count ? stack.semis[u] : 0) + cents * 0.01f) * 16.0f, 0.0f, 2046.0f);
        mod.pitch16 = static_cast<std::int32_t>(pitch16);
        // The rest below 1/16 semitone, as a factor: 2^(x/192) - 1 in 1/4096.
        mod.fine = static_cast<std::int32_t>((pitch16 - static_cast<float>(mod.pitch16)) * 14.8f + 0.5f);
        std::int32_t amp[2];
        fe_render_slot(inst_, s, sum[u & 1u], &mod, amp);
        sounding = true;
        peakAmp = std::max(peakAmp, static_cast<float>(amp[1]) * (1.0f / 32768.0f));
    }
    if (!sounding) {
        // Leave the filter a moment to ring out.
        if (pi(filter_) == 0 || ++v.tail > 24u) { v.used = false; return; }
    }

    // Slots left and right; one mono channel when that is all there is.
    float gain = kCores[core_].gain * (0.40f / 32768.0f) * (v.count == 4 ? 0.5f : (v.count == 2 ? 0.7071f : 1.0f));
    const float spread = p(spread_);
    v.stereo = v.count > 1 && spread > 0.01f;
    if (v.stereo) gain *= 1.0f + 0.41f * spread; // each side loses the other's slots
    const float far = 1.0f - 0.95f * spread;
    for (unsigned k = 0; k < kQuantum; ++k) {
        const float a = static_cast<float>(sum[0][k]) * gain;
        if (v.count == 1 && sum[1][k] == 0) { v.mix[0][k] = a; continue; }
        const float b = static_cast<float>(sum[1][k]) * gain;
        if (v.stereo) {
            v.mix[0][k] = a + b * far;
            v.mix[1][k] = b + a * far;
        } else {
            v.mix[0][k] = a + b;
        }
    }
    v.subInc = hzToInc(noteToHz(semis - 12.0f), invSampleRate());
    v.sub.to(p(sub_) * 0.35f * peakAmp, 1.0f / static_cast<float>(kQuantum));
}

void FeluccaPortEngine::voiceControl(unsigned i) {
    Voice& v = v_[i];
    // No quantum when this is the extra call for a note that starts inside a
    // tick: the cores wait for the next step of their own clock.
    const bool step = tick_ != v.startTick;
    if (step) v.env.next();
    if (step && grid_) renderQuantum(i);
    if (!v.used || v.waiting) return;

    const float tremolo = 1.0f - p(lfoAmp_) * 0.5f * (1.0f - lfoValue_);
    // Without a stack SPREAD places the keys side by side.
    const float place = v.count > 1 ? 0.0f : p(spread_) * 0.8f * (static_cast<float>((i * 3u) % kVoices) * (2.0f / 7.0f) - 1.0f);
    const float level = p(volume_) * tremolo * (1.0f + 0.25f * pressure()) * (1.0f + 0.3f * (place < 0.0f ? -place : place));
    const float to[2] = {level * (place > 0.0f ? 1.0f - place : 1.0f), level * (place < 0.0f ? 1.0f + place : 1.0f)};
    for (unsigned c = 0; c < 2; ++c) {
        if (v.fresh) v.gain[c].snap(to[c]);
        else v.gain[c].to(to[c], kInvTick);
    }
    v.fresh = false;

    if (pi(filter_) > 0) {
        const float oct = v.env.value() * p(fltEnv_) + p(keyTrack_) * (v.pitch - 60.0f) * (1.0f / 12.0f) +
                          p(velFilter_) * (v.vel - 0.75f) * 4.0f + p(lfoFilter_) * lfoValue_ * 3.0f + 1.5f * modWheel() + pressure();
        const float hz = p(cutoff_) * exp2Fast(oct);
        v.flt.set(hz, p(reso_), invSampleRate(), kInvTick);
    }
}

void FeluccaPortEngine::voiceRender(unsigned i, float* outL, float* outR, unsigned n) {
    Voice& v = v_[i];
    if (v.waiting) return;
    float l[kTick], r[kTick];
    const float* a = &v.mix[0][v.pos];
    const float* b = &v.mix[1][v.pos];
    v.pos += n;
    const bool stereo = v.stereo, plain = v.sub.value <= 1.0e-6f && v.sub.inc <= 0.0f && pi(filter_) == 0;
    if (plain && !stereo) { // the bare core
        v.sub.snap(0.0f);
        for (unsigned k = 0; k < n; ++k) {
            outL[k] += a[k] * v.gain[0].next();
            outR[k] += a[k] * v.gain[1].next();
        }
        return;
    }
    for (unsigned k = 0; k < n; ++k) l[k] = a[k];
    if (stereo)
        for (unsigned k = 0; k < n; ++k) r[k] = b[k];
    if (v.sub.value > 1.0e-6f || v.sub.inc > 0.0f) {
        for (unsigned k = 0; k < n; ++k) {
            const float s = sinPhase(v.subPh) * v.sub.next();
            v.subPh += v.subInc;
            l[k] += s;
            if (stereo) r[k] += s;
        }
    } else {
        v.sub.snap(0.0f);
    }
    const int type = pi(filter_);
    if (type > 0) v.flt.process(l, stereo ? r : nullptr, n, static_cast<LadderMode>(type - 1));
    const float* right = stereo ? r : l;
    for (unsigned k = 0; k < n; ++k) {
        outL[k] += l[k] * v.gain[0].next();
        outR[k] += right[k] * v.gain[1].next();
    }
}

void FeluccaPortEngine::onBus(float* l, float* r, unsigned n) {
    if (driveMix_.value < 1.0e-4f && driveMix_.inc <= 0.0f) return;
    for (unsigned k = 0; k < n; ++k) {
        const float g = drive_.next(), m = driveMix_.next(), back = driveBack_.next();
        l[k] += (tanhFast(l[k] * g) * back - l[k]) * m;
        r[k] += (tanhFast(r[k] * g) * back - r[k]) * m;
    }
}

} // namespace zero
