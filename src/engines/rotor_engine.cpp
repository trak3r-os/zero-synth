#include "engines/rotor_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
namespace rp = rotor_param;

namespace {
constexpr float kTurn = 4294967296.0f;
constexpr float kHalf = 1.0f / 2147483648.0f;
constexpr float kInvChunk = 1.0f / 16.0f;
constexpr std::uint32_t kEdgePhase = 0x80000000u; // half-way between two blades

struct Spec {
    const char* name;
    float beatHz;      // cycle rate at SPEED 1: blade pass, chuffs, rail joints, press cycles
    float toneHz;      // pitch at SPEED 1 with KEYS = SPEED
    unsigned blades;
    float second;      // interval of the second source, semitones
    float whine;       // whine / tone frequency
    float metalHz, bodyHz;
    bool rhythm;       // the beat is what you hear (else SYNC drives the surge LFO)
    bool toneSpins;    // the pitch follows the spin-up
    bool metalTuned;   // KEYS = TUNE tunes the metal
    float gain;
};

constexpr Spec kSpecs[static_cast<unsigned>(RotorModel::Count)] = {
    {"HELI", 11.0f, 58.0f, 2, 0.0f, 19.0f, 1150.0f, 92.0f, true, true, false, 1.15f},
    {"PROP", 0.8f, 84.0f, 3, 0.0f, 6.0f, 900.0f, 110.0f, false, true, false, 0.75f},
    {"JET", 0.2f, 1700.0f, 18, 5.0f, 2.63f, 2300.0f, 70.0f, false, true, false, 0.9f},
    {"DRONE", 1.0f, 196.0f, 2, 0.0f, 8.0f, 2600.0f, 300.0f, false, true, false, 0.85f},
    {"TRAM", 0.3f, 587.0f, 3, -5.0f, 0.62f, 1500.0f, 640.0f, false, true, false, 0.7f},
    {"STEAM", 2.6f, 523.0f, 4, 3.86f, 2.0f, 1900.0f, 105.0f, true, false, false, 1.0f},
    {"TRAIN", 1.15f, 880.0f, 4, 12.0f, 1.0f, 740.0f, 78.0f, true, false, true, 1.0f},
    {"PRESS", 0.5f, 196.0f, 1, 7.0f, 1.0f, 196.0f, 54.0f, true, false, true, 1.0f},
    {"DRILL", 3.0f, 1050.0f, 6, 12.0f, 2.02f, 3100.0f, 900.0f, false, true, false, 0.9f},
    {"SIREN", 0.12f, 466.0f, 12, 3.16f, 0.25f, 1300.0f, 420.0f, false, true, false, 0.78f},
};
const Spec& specOf(int model) { return kSpecs[model]; }

constexpr float kModeRatio[5] = {1.0f, 1.71f, 2.43f, 3.86f, 5.17f};
constexpr float kModeGain[5] = {1.0f, 0.8f, 0.62f, 0.45f, 0.32f};

// Quarter notes per cycle for each SYNC setting after FREE.
constexpr float kQuarters[9] = {16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 0.125f};

// Where the axles stand along one rail length: bogies come in pairs.
constexpr float kAxles[6][6] = {{0}, {0, 0.15f}, {0, 0.14f, 0.5f}, {0, 0.13f, 0.38f, 0.51f}, {0, 0.1f, 0.2f, 0.5f, 0.6f}, {0, 0.09f, 0.18f, 0.5f, 0.59f, 0.68f}};
constexpr float kAxleSize[6] = {1.0f, 0.82f, 0.55f, 0.48f, 0.4f, 0.36f};

// Cam programs of the press: one 16-step cycle, step 0 = most significant bit.
struct Cam { std::uint16_t stamp, clank, ratchet, valve; };
constexpr Cam kCams[12] = {
    {0x8000, 0x4080, 0x0E0E, 0x0820}, // one blow, return, two ratchets
    {0x8080, 0x0808, 0x3333, 0x0101}, // double-acting
    {0x8888, 0x0000, 0x2222, 0x4040}, // hammer on every quarter
    {0x8200, 0x0820, 0x5555, 0x1010}, // syncopated feeder
    {0x9240, 0x0008, 0x0FF0, 0x0002}, // three against four
    {0x8020, 0x1012, 0xA5A5, 0x0400},
    {0x8000, 0x2A2A, 0x0000, 0x0100}, // riveter
    {0xA000, 0x0A00, 0x00F8, 0x0004},
    {0x8088, 0x2200, 0x7777, 0x0010},
    {0x8410, 0x0842, 0x2108, 0x4000}, // five-step cam in a sixteen
    {0x8000, 0x0000, 0xFFFF, 0x0080}, // sewing machine
    {0xC0C0, 0x0404, 0x1B1B, 0x2000},
};

inline float smooth(float from, float to, float amount) { return from + (to - from) * (amount < 1.0f ? amount : 1.0f); }
} // namespace

RotorEngine::RotorEngine() : VaEngineBase("rotor", "ROTOR", EngineCategory::Simulation, kMachines) {
    info_.tagline = "SPINNING MACHINES";
    std::vector<std::string> models, blades = {"AUTO"};
    for (const Spec& s : kSpecs) models.push_back(s.name);
    for (unsigned b = 1; b <= 12; ++b) blades.push_back(std::to_string(b));
    // Order must match enum Param.
    section("MACHINE");
    addEnum(rp::kModel, "MODEL", models, 0);
    addExp(rp::kSize, "SIZE", 0.4f, 2.5f, 1.0f, "x");
    addEnum(rp::kBlades, "BLADES", blades, 0);
    add(rp::kWear, "WEAR", 0.0f, 1.0f, 0.3f);
    add(rp::kEdge, "EDGE", 0.0f, 1.0f, 0.5f);
    add(rp::kLoad, "LOAD", 0.0f, 1.0f, 0.6f);
    add(rp::kVelocity, "VELOCITY", 0.0f, 1.0f, 0.6f);
    add(rp::kWheel, "WHEEL", 0.0f, 24.0f, 7.0f, "st");
    section("PLAY");
    addEnum(rp::kKeys, "KEYS", {"TUNE", "SPEED"}, 1);
    addEnum(rp::kOctave, "OCTAVE", {"-2", "-1", "0", "+1", "+2"}, 2);
    addEnum(rp::kVoices, "VOICES", {"MONO", "LEGATO", "POLY"}, 1);
    addExp(rp::kGlide, "GLIDE", 0.003f, 3.0f, 0.05f, "s");
    addExp(rp::kDecay, "DECAY", 0.03f, 10.0f, 10.0f, "s"); // fully up = holds
    addEnum(rp::kNoteOff, "NOTE OFF", {"GATE", "SPIN DOWN"}, 1);
    addExp(rp::kRelease, "RELEASE", 0.01f, 6.0f, 0.2f, "s");
    section("SPEED");
    addExp(rp::kSpeed, "SPEED", 0.125f, 8.0f, 1.0f, "x");
    addEnum(rp::kSync, "SYNC", {"FREE", "4/1", "2/1", "1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/32"}, 0);
    add(rp::kTempo, "TEMPO", 40.0f, 240.0f, 120.0f, "bpm");
    addExp(rp::kSpinUp, "SPIN UP", 0.005f, 12.0f, 0.5f, "s");
    addExp(rp::kSpinDown, "SPIN DOWN", 0.05f, 12.0f, 1.2f, "s");
    add(rp::kSurge, "SURGE", 0.0f, 1.0f, 0.0f);
    addExp(rp::kSrgRate, "SRG RATE", 0.05f, 20.0f, 0.4f, "Hz");
    addEnum(rp::kSrgShape, "SRG SHAPE", {"SINE", "RISE", "GATE", "RANDOM"}, 0);
    section("ROTOR");
    add(rp::kSlap, "SLAP", 0.0f, 1.0f, 0.7f);
    add(rp::kThump, "THUMP", 0.0f, 1.0f, 0.5f);
    add(rp::kChop, "CHOP", 0.0f, 1.0f, 0.75f);
    add(rp::kSecond, "SECOND", 0.0f, 1.0f, 0.4f);
    add(rp::kSecTune, "SEC TUNE", -24.0f, 24.0f, 0.0f, "st");
    section("AIR");
    add(rp::kNoise, "NOISE", 0.0f, 1.0f, 0.5f);
    addExp(rp::kColor, "COLOR", 0.2f, 5.0f, 1.0f, "x");
    add(rp::kFocus, "FOCUS", 0.0f, 1.0f, 0.3f);
    add(rp::kHiss, "HISS", 0.0f, 1.0f, 0.15f);
    section("WHINE");
    add(rp::kWhine, "WHINE", 0.0f, 1.0f, 0.25f);
    addExp(rp::kWhRatio, "WH RATIO", 0.125f, 8.0f, 1.0f, "x");
    add(rp::kWhTone, "WH TONE", 0.0f, 1.0f, 0.4f);
    addEnum(rp::kSteps, "STEPS", {"GLIDE", "SCALE", "GTO", "RANDOM"}, 1);
    section("BODY");
    add(rp::kMetal, "METAL", 0.0f, 1.0f, 0.3f);
    addExp(rp::kMtlTune, "MTL TUNE", 0.25f, 4.0f, 1.0f, "x");
    addExp(rp::kMtlDecay, "MTL DECAY", 0.02f, 4.0f, 0.25f, "s");
    add(rp::kBody, "BODY", 0.0f, 1.0f, 0.5f);
    section("SCENE");
    addEnum(rp::kMove, "MOVE", {"OFF", "PASS", "LAPS", "ORBIT"}, 0);
    addExp(rp::kMvSpeed, "KM/H", 20.0f, 900.0f, 180.0f, "km/h");
    addExp(rp::kMvDist, "DISTANCE", 1.5f, 200.0f, 20.0f, "m");
    addExp(rp::kMvHeight, "HEIGHT", 0.5f, 200.0f, 15.0f, "m");
    addExp(rp::kMvLead, "APPROACH", 0.2f, 12.0f, 2.0f, "s");
    section("MASTER");
    add(rp::kRumble, "RUMBLE", 0.0f, 1.0f, 0.4f);
    addExp(rp::kTone, "TONE", 400.0f, 18000.0f, 16000.0f, "Hz");
    add(rp::kGrit, "GRIT", 0.0f, 1.0f, 0.12f);
    add(rp::kGlue, "GLUE", 0.0f, 1.0f, 0.5f);
    add(rp::kWidth, "WIDTH", 0.0f, 1.5f, 1.0f);
    add(rp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "SPEED", rp::kSpeed);
    aliasMacro(22, "LOAD", rp::kLoad);
    aliasMacro(23, "CHOP", rp::kChop);
    aliasMacro(24, "SURGE", rp::kSurge);
    setVoiceMode(VoiceMode::Legato);
}

bool RotorEngine::onInitialize() {
    for (Voice& s : voices_) s.env.setSampleRate(sampleRate() * kInvChunk);
    fly_.prepare(sampleRate());
    glue_.prepare(sampleRate());
    return true;
}

void RotorEngine::onReset() {
    fly_.reset();
    glue_.reset();
    for (auto& g : grit_) g.reset();
    toneL_.reset();
    toneR_.reset();
    low_.reset();
    width_.snap(p(pWidth));
    rumble_.snap(p(pRumble));
}

void RotorEngine::onParameter(unsigned index) {
    if (index == pVoices) {
        static constexpr VoiceMode kModes[3] = {VoiceMode::Mono, VoiceMode::Legato, VoiceMode::Poly};
        setVoiceMode(kModes[pi(pVoices)]);
    }
}

void RotorEngine::onControl() {
    fly_.control(static_cast<Motion>(pi(pMove)), p(pMvSpeed) * (1.0f / 3.6f), p(pMvDist), p(pMvHeight), p(pMvLead), tickSeconds(), kInvTick);
    for (auto& g : grit_) g.set(ShaperCurve::Soft, 0.8f * p(pGrit), invSampleRate(), kInvTick);
    toneL_.setHz(p(pTone), invSampleRate());
    toneR_.a = toneL_.a;
    low_.set(62.0f, 0.8f, invSampleRate());
    width_.to(p(pWidth), kInvTick);
    rumble_.to(1.6f * p(pRumble), kInvTick);
    setOutputGain(p(pVolume) * 1.25f);
}

// --- keys ------------------------------------------------------------------------

// What a note latches comes from target(): p() is still on its way when a preset
// change and a note arrive together.
void RotorEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& s = voices_[v];
    const Spec& spec = specOf(pi(pModel));
    const bool fresh = !s.alive;
    s.note = note;
    s.velocity = velocity;
    s.held = true;
    if (fresh) {
        s.alive = true;
        s.fifo = kChunk;
        s.spin = target(pSpinUp) < 0.012f ? 1.0f : 0.0f;
        s.amp.snap(0.0f);
        s.glide = std::log2(noteToHz(static_cast<float>(note + 12 * (pi(pOctave) - 2))));
        for (float& h : s.height) h = s.rng.next(); // scaled by WEAR where it is used
        for (Blades& b : s.rotor) b = Blades{};
        s.burst = s.puff = s.boom = s.click = s.squeal = s.breath = 0.0f;
        s.surge = pi(pSrgShape) == 1 ? 0.0f : 1.0f;
    }
    // Locked to the tempo, or gated by the key: every new note strikes. A machine
    // that was left to spin down just keeps its rhythm.
    if (fresh || (!legato && spec.rhythm && (pi(pSync) != 0 || pi(pNoteOff) == 0))) {
        s.cycle = 0u - 1u; // the first event of the cycle comes with the key
        s.step = 15;
        s.beats = 0;
    }
    if (!legato) {
        s.surgePhase = 0;
        s.surgeHold = s.surgeHold2 = 1.0f;
        const Motion m = static_cast<Motion>(pi(pMove));
        if (m == Motion::Pass || (fresh && m != Motion::Still && started_ == 0)) fly_.start();
    }
    ++started_;
    s.env.setAdsr(0.003f, target(pDecay), target(pDecay) > 9.5f ? 1.0f : 0.0f, target(pRelease));
    s.env.noteOn();
}

void RotorEngine::voiceRelease(unsigned v) {
    Voice& s = voices_[v];
    s.held = false;
    if (pi(pNoteOff) == 0) {
        s.env.setAdsr(0.003f, target(pDecay), target(pDecay) > 9.5f ? 1.0f : 0.0f, target(pRelease));
        s.env.noteOff();
    }
}

void RotorEngine::voiceKill(unsigned v) { // only from reset(): the random sequence restarts here
    Voice& s = voices_[v];
    s = Voice{};
    s.env.setSampleRate(sampleRate() * kInvChunk);
    s.rng.seed(501u + 29u * v);
    started_ = 0;
}

// --- parts shared by the machines --------------------------------------------------

std::uint32_t RotorEngine::inc(float hz) const { return static_cast<std::uint32_t>(clampf(hz * invSampleRate(), 0.0f, 0.42f) * kTurn); }

// One pressure pulse per blade pass, (1 - w^2)^2 inside its window: a broad one
// is nearly a sine, a narrow one a buzz. Never narrower than six samples.
void RotorEngine::bladeTone(const Voice& s, Blades& b, std::uint32_t step, unsigned blades, float width, float level, float* l, float gl, float* r, float gr) const {
    width = clampf(width, 3.0f * static_cast<float>(step) * kHalf, 1.0f);
    const std::int32_t limit = static_cast<std::int32_t>(width * 2147480000.0f);
    const float scale = kHalf / width, wear = 0.9f * p(pWear), mean = 0.5333f * width * level;
    float a = level * (1.0f + wear * s.height[b.index]);
    std::uint32_t phase = b.phase;
    for (unsigned i = 0; i < kChunk; ++i) {
        const std::int32_t x = static_cast<std::int32_t>(phase);
        float y = -mean;
        if (x < limit && x > -limit) {
            const float w = static_cast<float>(x) * scale, u = 1.0f - w * w;
            y += a * u * u;
        }
        l[i] += gl * y;
        r[i] += gr * y;
        const std::uint32_t before = phase - kEdgePhase;
        phase += step;
        if (phase - kEdgePhase < before) {
            if (++b.index >= blades) b.index = 0;
            a = level * (1.0f + wear * s.height[b.index]);
        }
    }
    b.phase = phase;
}

void RotorEngine::whine(Voice& s, unsigned osc, float hz, float level, float tone, float* l, float gl, float* r, float gr) const {
    if (level < 1.0e-4f) return;
    // Partials fade out before they fold.
    const float x = hz * invSampleRate();
    const float a2 = tone * clampf((0.45f - 2.0f * x) * 12.0f, 0.0f, 1.0f) * 0.6f, a3 = tone * tone * clampf((0.45f - 3.0f * x) * 12.0f, 0.0f, 1.0f) * 0.5f;
    const std::uint32_t step = inc(hz);
    std::uint32_t phase = s.osc[osc];
    for (unsigned i = 0; i < kChunk; ++i) {
        const float y = level * (sinPhase(phase) + a2 * sinPhase(phase * 2u) + a3 * sinPhase(phase * 3u));
        l[i] += gl * y;
        r[i] += gr * y;
        phase += step;
    }
    s.osc[osc] = phase;
}

void RotorEngine::spinUp(Voice& s, float dt) {
    // Constant torque against rising drag: fast at first, 1 after SPIN UP s.
    if (s.held || pi(pNoteOff) == 0) {
        if (s.spin < 1.0f) s.spin = std::min(1.0f, s.spin + (1.15f - s.spin) * std::min(1.0f, dt * 2.0369f / p(pSpinUp)));
    } else {
        s.spin -= s.spin * std::min(0.5f, dt * 2.7f / p(pSpinDown)) + dt * 0.02f / p(pSpinDown);
        if (s.spin < 0.0f) s.spin = 0.0f;
    }
}

// --- one chunk of sound --------------------------------------------------------------

void RotorEngine::renderChunk(Voice& s) {
    const int model = pi(pModel);
    const Spec& spec = specOf(model);
    Chunk c{};
    c.inv = invSampleRate();
    c.dt = static_cast<float>(kChunk) * c.inv;
    c.doppler = fly_.ratio();
    c.edge = p(pEdge);
    c.wear = p(pWear);
    c.blades = pi(pBlades) == 0 ? spec.blades : static_cast<unsigned>(pi(pBlades));
    spinUp(s, c.dt);

    // Level: a machine that turns slowly is quiet.
    const float effort = 1.0f - p(pVelocity) * (1.0f - s.velocity);
    float level = s.env.next() * (0.55f + 0.45f * effort) * spec.gain;
    level *= clampf(s.spin * (2.2f - 1.2f * s.spin), 0.0f, 1.0f);
    if (!s.held && pi(pNoteOff) == 1 && s.spin < 0.05f) level = 0.0f;
    if (!s.env.active() || fly_.gone()) level = 0.0f;
    if (level <= 0.0f && s.amp.value <= 1.0e-5f && (!s.held || !s.env.active())) {
        s.alive = false;
        s.env.reset();
        std::fill(s.outL, s.outL + kChunk, 0.0f);
        std::fill(s.outR, s.outR + kChunk, 0.0f);
        started_ = 0;
        for (const Voice& o : voices_) started_ += o.alive ? 1u : 0u;
        return;
    }

    // Surge: the hand on the regulator.
    const bool synced = pi(pSync) != 0;
    const float syncHz = synced ? p(pTempo) * (1.0f / 60.0f) / kQuarters[pi(pSync) - 1] : 0.0f;
    const float surgeHz = synced && !spec.rhythm ? syncHz : p(pSrgRate);
    const std::uint32_t before = s.surgePhase;
    s.surgePhase += static_cast<std::uint32_t>(clampf(surgeHz * c.dt, 0.0f, 0.4f) * kTurn);
    if (s.surgePhase < before) { s.surgeHold2 = s.surgeHold; s.surgeHold = 0.5f * (s.rng.next() + 1.0f); }
    const float turn = static_cast<float>(s.surgePhase >> 8) * (1.0f / 16777216.0f);
    float hand = 1.0f, slew = 1.0f;
    switch (pi(pSrgShape)) {
    case 0: hand = 0.5f + 0.5f * sinPhase(s.surgePhase + 0x40000000u); break;
    case 1: hand = turn; slew = c.dt * 200.0f; break;
    case 2: hand = turn < 0.5f ? 1.0f : 0.0f; slew = c.dt * 160.0f; break;
    default: hand = smooth(s.surgeHold2, s.surgeHold, turn * 3.0f); break;
    }
    s.surge = smooth(s.surge, hand, slew);
    const float depth = p(pSurge), shut = depth * (1.0f - s.surge);
    if (pi(pSrgShape) == 2) level *= 1.0f - 0.97f * shut;

    for (unsigned k = 0; k < 4; ++k) {
        if ((s.rng.nextU32() >> 22) == 0u) s.huntTo[k] = s.rng.next();
        s.hunt[k] += (s.huntTo[k] - s.hunt[k]) * std::min(1.0f, c.dt * 4.0f);
    }

    // Rates.
    const bool tune = pi(pKeys) == 0;
    const float push = p(pWheel) * modWheel() * (1.0f / 12.0f);
    const float keyOctaves = (static_cast<float>(s.note - 60) + bend()) * (1.0f / 12.0f) + static_cast<float>(pi(pOctave) - 2);
    const float aim = std::log2(noteToHz(static_cast<float>(s.note + 12 * (pi(pOctave) - 2))));
    s.glide += (aim - s.glide) * std::min(1.0f, c.dt * 4.0f / target(pGlide));
    const float run = p(pSpeed) * exp2Fast(push - 2.0f * shut) / (0.5f + 0.5f * p(pSize));
    const float spin = 0.02f + 0.98f * s.spin;
    float beat = spec.beatHz * run * spin * c.doppler * (1.0f + 0.03f * c.wear * s.hunt[0]);
    float tone;
    if (tune) tone = exp2Fast(s.glide + bend() * (1.0f / 12.0f) - 2.0f * shut);
    else {
        const float key = exp2Fast(keyOctaves);
        beat *= key;
        tone = spec.toneHz * run * key;
    }
    if (spec.toneSpins && (model != static_cast<int>(RotorModel::Tram))) tone *= spin;
    if (synced && spec.rhythm) beat = syncHz;
    tone *= c.doppler;
    s.beatHz = beat;
    s.toneHz = tone;
    const float load = clampf(p(pLoad) * (0.5f + 0.5f * effort) + 0.5f * modWheel() + 0.6f * pressure(), 0.0f, 1.0f) * (1.0f - 0.6f * shut);
    s.load += (load - s.load) * std::min(1.0f, c.dt * 40.0f);
    c.load = s.load;

    for (unsigned i = 0; i < kChunk; ++i) { s.nz[i] = s.rng.next(); s.nz2[i] = s.rng.next(); }

    switch (static_cast<RotorModel>(model)) {
    case RotorModel::Heli: heli(s, c); break;
    case RotorModel::Prop: prop(s, c); break;
    case RotorModel::Jet: jet(s, c); break;
    case RotorModel::Drone: drone(s, c); break;
    case RotorModel::Tram: tram(s, c); break;
    case RotorModel::Steam: steam(s, c); break;
    case RotorModel::Train: train(s, c); break;
    case RotorModel::Press: press(s, c); break;
    case RotorModel::Drill: drill(s, c); break;
    default: siren(s, c); break;
    }

    // Struck metal and the low resonance of the hull.
    const float size = p(pSize);
    if (p(pMetal) > 0.002f) {
        float hz = (tune && spec.metalTuned ? tone / c.doppler : spec.metalHz / size) * p(pMtlTune) * c.doppler;
        const float gain = 1.4f * p(pMetal), decay = p(pMtlDecay);
        for (unsigned m = 0; m < kModes; ++m) {
            const float f = hz * kModeRatio[m], fit = clampf((0.42f / c.inv - f) * 0.001f, 0.0f, 1.0f);
            const float t60 = decay / (1.0f + 0.35f * static_cast<float>(m));
            s.metalL.set(m, std::min(f, 0.42f / c.inv), t60, gain * kModeGain[m] * fit, c.inv);
            s.metalR.set(m, std::min(f * 1.006f, 0.42f / c.inv), t60, gain * kModeGain[m] * fit, c.inv);
        }
        s.metalL.add(c.hitL, c.l, kChunk);
        s.metalR.add(c.hitR, c.r, kChunk);
    }
    if (p(pBody) > 0.002f) {
        s.body.set(0, spec.bodyHz / size * c.doppler, 0.16f, 0.8f * p(pBody), c.inv);
        s.body.set(1, 2.37f * spec.bodyHz / size * c.doppler, 0.09f, 0.7f * p(pBody), c.inv);
        float in[kChunk];
        for (unsigned i = 0; i < kChunk; ++i) in[i] = 0.5f * (c.hitL[i] + c.hitR[i]);
        s.body.add(in, c.low, kChunk);
    }
    s.amp.to(level, kInvChunk);
    for (unsigned i = 0; i < kChunk; ++i) {
        const float a = s.amp.next();
        s.outL[i] = a * (c.l[i] + c.low[i]);
        s.outR[i] = a * (c.r[i] + c.low[i]);
    }
}

// Helicopter: the advancing blade slaps the vortex of the one before it.
void RotorEngine::heli(Voice& s, Chunk& c) {
    const std::uint32_t step = inc(s.beatHz);
    const float width = std::max(0.012f + 0.11f * (1.0f - c.edge) * (1.0f - c.edge), 3.0f * static_cast<float>(step) * kHalf);
    const std::int32_t limit = static_cast<std::int32_t>(std::min(width, 0.98f) * 2147480000.0f);
    const float scale = 1.0f / width, slap = 1.5f * p(pSlap) * (0.35f + 0.85f * c.load), thump = 0.75f * p(pThump);
    const float chop = p(pChop), quiet = 1.0f - chop, wash = 1.9f * p(pNoise);
    s.air.set(620.0f * p(pColor) / p(pSize) * c.doppler, 1.6f - 1.4f * p(pFocus), c.inv);
    float air[kChunk];
    s.air.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) { air[i] = lp + 0.5f * bp; });
    Blades& b = s.rotor[3];
    const float wear = 0.5f * c.wear;
    float h = 1.0f + wear * s.height[b.index];
    // The disc turns over the listener: each blade comes in on the other side.
    const float where = (b.index & 1u) != 0u ? 1.0f : -1.0f;
    for (unsigned i = 0; i < kChunk; ++i) {
        const std::int32_t x = static_cast<std::int32_t>(s.cycle);
        const float t = static_cast<float>(x) * kHalf, u = 1.0f - t * t, hump = u * u * h;
        const float a = air[i] * wash * (quiet + 1.7f * chop * hump);
        const float pan = 0.42f * where * u;
        float y = 0.0f;
        if (x < limit && x > -limit) {
            const float w = t * scale, q = 1.0f - w * w;
            y = slap * h * q * (0.75f * q * (1.0f + 0.7f * s.nz2[i]) - 2.4f * w);
            c.hitL[i] += 0.012f * y;
            c.hitR[i] += 0.012f * y;
        }
        c.l[i] += (y + a) * (1.0f - pan);
        c.r[i] += (y + a) * (1.0f + pan);
        c.low[i] += thump * (hump - 0.533f);
        const std::uint32_t before = s.cycle - kEdgePhase;
        s.cycle += step;
        if (s.cycle - kEdgePhase < before) {
            if (++b.index >= c.blades) b.index = 0;
            ++s.beats;
            h = 1.0f + wear * s.height[b.index] + 0.12f * c.wear * s.nz[i];
        }
    }
    const float tail = s.toneHz * semisToRatio(p(pSecTune)) * (1.0f + 0.003f * s.hunt[1]);
    bladeTone(s, s.rotor[0], inc(tail), 2, 0.55f - 0.35f * c.edge, 0.55f * p(pSecond), c.l, 0.8f, c.r, 1.15f);
    const float gear = s.toneHz * 19.0f * p(pWhRatio);
    whine(s, 0, gear * (1.0f + 0.002f * s.hunt[2]), 0.13f * p(pWhine) * (0.6f + 0.4f * c.load), p(pWhTone), c.l, 1.0f, c.r, 0.75f);
    whine(s, 1, gear * 5.31f, 0.05f * p(pWhine), 0.0f, c.l, 0.7f, c.r, 1.0f);
    if (p(pHiss) > 0.002f) {
        const float g = 0.22f * p(pHiss);
        for (unsigned i = 0; i < kChunk; ++i) { const float x = s.soft[0].hp(s.nz2[i]) * g; c.l[i] += x; c.r[i] += x * 0.8f; }
    }
}

// Propeller aircraft: two engines that never agree, each blade pass a pulse,
// exhaust stubs behind.
void RotorEngine::prop(Voice& s, Chunk& c) {
    const float slip = 0.0045f * (0.35f + c.wear), other = semisToRatio(p(pSecTune));
    const float a = s.toneHz * (1.0f + slip * 0.5f * s.hunt[1]);
    const float b = s.toneHz * other * (1.0f - slip * (0.7f + 0.5f * s.hunt[2]));
    const float width = 0.46f - 0.41f * c.edge, level = 1.8f * p(pSlap) * (0.45f + 0.65f * c.load);
    const float second = p(pSecond) * 1.25f;
    float left[kChunk] = {}, right[kChunk] = {};
    bladeTone(s, s.rotor[0], inc(a), c.blades, width, level, left, 1.0f, right, 0.35f);
    bladeTone(s, s.rotor[1], inc(b), c.blades, width, level * second, left, 0.35f, right, 1.0f);
    const float pops = 0.75f * p(pBody) * (0.25f + c.load);
    if (pops > 0.002f) {
        bladeTone(s, s.rotor[2], inc(a * 1.5f), 6, 0.13f, pops, left, 1.0f, right, 0.4f);
        if (second > 0.01f) bladeTone(s, s.rotor[3], inc(b * 1.5f), 6, 0.13f, pops * second, left, 0.4f, right, 1.0f);
    }
    s.air.set(900.0f * p(pColor) * c.doppler, 1.6f - 1.4f * p(pFocus), c.inv);
    const float wash = 1.3f * p(pNoise) * (0.4f + 0.6f * c.load), chop = p(pChop), quiet = 1.0f - 0.75f * chop;
    s.air.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) {
        const float n = wash * (lp + 0.5f * bp);
        c.l[i] += left[i] + n * (quiet + 1.5f * chop * std::fabs(left[i]));
        c.r[i] += right[i] + n * (quiet + 1.5f * chop * std::fabs(right[i]));
        c.low[i] += 0.7f * p(pThump) * s.soft[1].lp(left[i] + right[i]);
        c.hitL[i] = 0.012f * left[i];
        c.hitR[i] = 0.012f * right[i];
    });
    s.soft[1].a = clampf(kTwoPi * 150.0f * c.inv, 0.0f, 1.0f);
    whine(s, 0, s.toneHz * 6.0f * p(pWhRatio), 0.12f * p(pWhine), p(pWhTone), c.l, 1.0f, c.r, 0.8f);
    if (p(pHiss) > 0.002f) for (unsigned i = 0; i < kChunk; ++i) { const float x = 0.25f * p(pHiss) * s.soft[0].hp(s.nz2[i]); c.l[i] += x; c.r[i] -= x; }
}

// Turbofan: blades are never identical, so at speed their shocks repeat once a
// turn (buzz-saw); behind, the core roars and crackles.
void RotorEngine::jet(Voice& s, Chunk& c) {
    const float v = s.spin;
    const float flutter = 0.004f * s.soft[2].lp(s.nz2[0]);
    s.soft[2].a = 0.12f;
    const float fan = s.toneHz * (1.0f + flutter + 0.002f * s.hunt[1]);
    const float tip = p(pSlap) * (0.25f + 0.75f * c.load);
    bladeTone(s, s.rotor[0], inc(fan), std::min(c.blades, kMaxBlades), 0.95f - 0.6f * c.edge * c.load, 0.75f * tip, c.l, 1.0f, c.r, 0.55f);
    bladeTone(s, s.rotor[1], inc(fan * 1.0012f), std::min(c.blades, kMaxBlades), 0.95f - 0.6f * c.edge * c.load, 0.75f * tip, c.l, 0.45f, c.r, 1.0f);
    whine(s, 0, s.toneHz * semisToRatio(5.0f + p(pSecTune)) * (1.0f + 0.003f * s.hunt[2]), 0.24f * p(pSecond), 0.5f * p(pWhTone), c.l, 0.7f, c.r, 1.0f);
    whine(s, 1, s.toneHz * 2.63f * p(pWhRatio), 0.16f * p(pWhine), p(pWhTone), c.l, 1.0f, c.r, 0.8f);
    const float roar = 2.6f * p(pNoise) * (0.08f + 0.92f * c.load * c.load) * v;
    const float chop = p(pChop), swirl = 1.0f + 0.7f * chop * s.hunt[0], swirl2 = 1.0f + 0.7f * chop * s.hunt[3];
    const float hz = 380.0f * p(pColor) * (0.5f + 0.7f * c.load) / p(pSize) * c.doppler, damp = 1.7f - 1.4f * p(pFocus);
    s.air.set(hz, damp, c.inv);
    s.air2.set(hz * 1.13f, damp, c.inv);
    const float hiss = 0.30f * p(pHiss) * (0.3f + 0.7f * v), thump = 2.2f * p(pThump) * c.load * v;
    s.soft[1].a = clampf(kTwoPi * 85.0f * c.inv, 0.0f, 1.0f);
    s.soft[0].a = clampf(kTwoPi * 3500.0f * c.inv, 0.0f, 1.0f);
    s.soft[3].a = s.soft[0].a;
    s.air.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) {
        const float y = lp + 0.4f * bp;
        c.l[i] += roar * swirl * (y + 1.6f * y * std::fabs(y)) + hiss * s.soft[0].hp(s.nz[i]);
        c.low[i] += thump * s.soft[1].lp(s.nz2[i]);
        c.hitL[i] = c.hitR[i] = 0.012f * y;
    });
    s.air2.run(s.nz2, kChunk, [&](unsigned i, float lp, float bp) {
        const float y = lp + 0.4f * bp;
        c.r[i] += roar * swirl2 * (y + 1.6f * y * std::fabs(y)) + hiss * s.soft[3].hp(s.nz2[i]);
    });
}

// Quadcopter: four small rotors whose speeds are corrected all the time.
void RotorEngine::drone(Voice& s, Chunk& c) {
    static constexpr float kPan[4][2] = {{1.0f, 0.25f}, {0.25f, 1.0f}, {0.9f, 0.5f}, {0.5f, 0.9f}};
    static constexpr float kOffset[4] = {0.0f, 0.011f, -0.008f, 0.017f};
    const float nervous = 0.2f + 1.3f * c.wear, level = 0.85f * p(pSlap) * (0.55f + 0.45f * c.load);
    const float width = 0.62f - 0.54f * c.edge, second = p(pSecond), other = semisToRatio(p(pSecTune));
    float left[kChunk] = {}, right[kChunk] = {};
    for (unsigned k = 0; k < 4; ++k) {
        const float hz = s.toneHz * (k < 2 ? 1.0f : other) * (1.0f + nervous * (kOffset[k] + 0.02f * s.hunt[k]) + 0.0015f * nervous * s.nz[k]);
        const float a = k < 2 ? level : level * second * 1.6f;
        if (a > 1.0e-4f) bladeTone(s, s.rotor[k], inc(hz), c.blades, width, a, left, kPan[k][0], right, kPan[k][1]);
    }
    s.air.set(2600.0f * p(pColor) * c.doppler, 1.6f - 1.4f * p(pFocus), c.inv);
    const float wash = 0.75f * p(pNoise), chop = p(pChop), quiet = 1.0f - chop;
    s.soft[1].a = clampf(kTwoPi * 140.0f * c.inv, 0.0f, 1.0f);
    s.air.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) {
        const float n = wash * (0.4f * lp + bp);
        c.l[i] += left[i] + n * (quiet + 1.8f * chop * std::fabs(left[i]));
        c.r[i] += right[i] + n * (quiet + 1.8f * chop * std::fabs(right[i]));
        c.low[i] += 0.8f * p(pThump) * s.soft[1].lp(left[i] + right[i]);
        c.hitL[i] = 0.012f * left[i];
        c.hitR[i] = 0.012f * right[i];
    });
    whine(s, 0, s.toneHz * 8.0f * p(pWhRatio) * (1.0f + 0.01f * nervous * s.hunt[0]), 0.10f * p(pWhine), p(pWhTone), c.l, 1.0f, c.r, 0.5f);
    whine(s, 1, s.toneHz * 8.0f * p(pWhRatio) * (1.0f + 0.01f * nervous * s.hunt[1]), 0.10f * p(pWhine), p(pWhTone), c.l, 0.5f, c.r, 1.0f);
    if (p(pHiss) > 0.002f) for (unsigned i = 0; i < kChunk; ++i) { const float x = 0.22f * p(pHiss) * s.soft[0].hp(s.nz2[i]); c.l[i] += x; c.r[i] -= x; }
}

// Electric train or tram: the motor sings the switching pattern of its
// inverter. The pattern is generated for real: a sine reference compared with a
// triangle carrier; what is left after the motor inductance is the sound.
void RotorEngine::tram(Voice& s, Chunk& c) {
    static constexpr float kScale[8] = {-12, -10, -8, -7, -5, -3, -1, 0};
    const float v = clampf(s.spin, 0.0f, 1.0f);
    float carrier = s.toneHz, field = 0.11f * v * s.toneHz; // electrical frequency of the motor
    switch (pi(pSteps)) {
    case 1: carrier *= semisToRatio(kScale[std::min(7u, static_cast<unsigned>(v * 8.0f))]); break;
    case 2: { // synchronous patterns: fewer pulses per turn as the speed rises
        field = v * s.toneHz * (1.0f / 3.0f);
        const float pulses = v < 0.45f ? 15.0f : (v < 0.7f ? 9.0f : (v < 0.92f ? 5.0f : 3.0f));
        if (v > 0.25f) carrier = pulses * field;
        break;
    }
    case 3: carrier *= 1.0f + 0.45f * s.nz[0] * s.nz[0] * (s.nz[1] > 0.0f ? 1.0f : -1.0f); break;
    default: break;
    }
    const float depth = 0.2f + 0.78f * v;
    const std::uint32_t fs = inc(field);
    const float level = 0.85f * p(pSlap) * (0.35f + 0.75f * c.load);
    s.coil.set(clampf(2600.0f * p(pColor) * c.doppler, 200.0f, 12000.0f), 1.5f - 1.2f * p(pFocus), c.inv);
    s.jet.set(clampf(2600.0f * p(pColor) * c.doppler, 200.0f, 12000.0f), 1.5f - 1.2f * p(pFocus), c.inv);
    float left[kChunk] = {}, right[kChunk] = {};
    const unsigned cars = p(pSecond) > 0.01f ? 2u : 1u;
    for (unsigned k = 0; k < cars; ++k) {
        const float hz = k == 0 ? carrier : carrier * semisToRatio(p(pSecTune)) * (1.0f + 0.0035f * (1.0f + s.hunt[1]));
        const std::uint32_t cs = inc(hz);
        const float g = k == 0 ? level : level * p(pSecond);
        // The comparator is averaged over one sample: edges without aliasing.
        const float slope = 0.25f / std::max(1.0e-4f, hz * c.inv);
        std::uint32_t carrierPhase = s.osc[k], phase = s.osc[2];
        for (unsigned i = 0; i < kChunk; ++i) {
            const float t = static_cast<float>(static_cast<std::int32_t>(carrierPhase)) * kHalf;
            const float tri = 2.0f * std::fabs(t) - 1.0f;
            const float ra = depth * sinPhase(phase), rb = depth * sinPhase(phase + 0x55555555u);
            left[i] += g * (clampf((ra - tri) * slope, -1.0f, 1.0f) - ra);
            right[i] += g * (clampf((rb - tri) * slope, -1.0f, 1.0f) - rb);
            carrierPhase += cs;
            phase += fs;
        }
        s.osc[k] = carrierPhase;
        if (k + 1u == cars) s.osc[2] = phase;
    }
    s.coil.run(left, kChunk, [&](unsigned i, float lp, float bp) { c.l[i] += lp + 0.4f * bp; c.hitL[i] = 0.02f * lp; });
    s.jet.run(right, kChunk, [&](unsigned i, float lp, float bp) { c.r[i] += lp + 0.4f * bp; c.hitR[i] = 0.02f * lp; });
    whine(s, 3, s.toneHz * 0.62f * v * p(pWhRatio), 0.22f * p(pWhine) * v, p(pWhTone), c.l, 0.9f, c.r, 0.9f);
    // Wheels on steel.
    const float roll = 1.6f * p(pNoise) * v;
    s.air.set((160.0f + 420.0f * v) * c.doppler, 1.2f, c.inv);
    s.air.run(s.nz2, kChunk, [&](unsigned i, float lp, float) { c.l[i] += roll * lp; c.r[i] += roll * lp; });
    const float thump = p(pThump) * 0.6f * v;
    if (thump > 0.002f) whine(s, 4, std::min(field, 160.0f), thump, 0.3f, c.low, 1.0f, c.low, 0.0f);
    if (p(pHiss) > 0.002f) for (unsigned i = 0; i < kChunk; ++i) { const float x = 0.22f * p(pHiss) * s.soft[0].hp(s.nz2[i]); c.l[i] += x; c.r[i] -= x; }
}

// Steam engine: two double-acting cylinders at right angles, four beats a turn.
void RotorEngine::steam(Voice& s, Chunk& c) {
    const std::uint32_t step = inc(s.beatHz);
    const float gap = 1.0f / std::max(0.2f, s.beatHz);
    const float tail = clampf(gap * (0.95f - 0.62f * p(pChop)), 0.025f, 0.45f);
    const float fall = exp2Fast(-5.0f * c.inv / tail), rise = clampf(c.inv / (0.0025f + 0.012f * (1.0f - c.edge)), 0.0f, 1.0f);
    const float blast = 4.6f * p(pSlap) * (0.35f + 0.8f * c.load);
    const float hz = (330.0f + 420.0f * c.load + 420.0f * s.puff) * p(pColor) / p(pSize) * c.doppler;
    s.air.set(hz, 1.15f - 0.95f * p(pFocus), c.inv);
    s.air2.set(hz * 2.7f, 1.0f, c.inv);
    float env[kChunk];
    for (unsigned i = 0; i < kChunk; ++i) {
        const std::uint32_t before = s.cycle;
        s.cycle += step;
        if (s.cycle < before) {
            ++s.beats;
            s.step = (s.step + 1u) % std::max(1u, c.blades);
            // The valves are never set quite right: the same beat is always weak.
            s.size = (1.0f + 0.55f * c.wear * s.height[s.step]) * (1.0f + 0.12f * s.nz2[i]);
            s.burst = s.size;
            const float rod = (s.step == 0 ? 0.5f : 0.15f) * s.size;
            c.hitL[i] += rod;
            c.hitR[i] += rod * 0.7f;
            s.boom = s.size;
            s.boomPhase = 0;
        }
        s.burst *= fall;
        s.puff += (s.burst - s.puff) * rise;
        env[i] = s.puff;
    }
    float body[kChunk];
    s.air.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) {
        body[i] = blast * env[i] * (0.8f * lp + bp);
        c.l[i] += body[i];
        c.r[i] += body[i] * 0.85f;
        c.hitL[i] += 0.03f * body[i];
        c.hitR[i] += 0.03f * body[i];
    });
    const float spray = blast * 0.30f;
    s.air2.run(s.nz2, kChunk, [&](unsigned i, float, float bp) { c.l[i] += spray * env[i] * bp; c.r[i] += spray * env[i] * bp * 1.2f; });
    // The blast in the chimney.
    const float thump = 0.9f * p(pThump) * (0.4f + 0.6f * c.load), down = exp2Fast(-1.442695f * c.inv / 0.055f);
    const std::uint32_t slow = inc((58.0f + 45.0f * s.boom) * c.doppler);
    for (unsigned i = 0; i < kChunk; ++i) {
        s.boomPhase += slow;
        s.boom *= down;
        c.low[i] += thump * s.boom * sinPhase(s.boomPhase);
    }
    // Leaking glands and cylinder cocks.
    s.soft[0].a = clampf(kTwoPi * 2400.0f * c.inv, 0.0f, 1.0f);
    const float leak = 0.35f * p(pHiss) * (0.65f + 0.35f * s.hunt[2]) + 0.5f * p(pNoise) * p(pNoise) * 0.4f;
    for (unsigned i = 0; i < kChunk; ++i) { const float x = leak * s.soft[0].hp(s.nz2[i]); c.l[i] += x; c.r[i] += x * 0.6f; }
    // Chime whistle: three pipes on one blast of steam. In TUNE every key pulls
    // the cord; with KEYS = SPEED pressure or the wheel does.
    const bool tune = pi(pKeys) == 0;
    const float cord = (s.held ? 1.0f : 0.0f) * (tune ? 1.0f : clampf(1.5f * std::max(modWheel(), pressure()), 0.0f, 1.0f));
    s.breath += (cord - s.breath) * std::min(1.0f, c.dt * (cord > s.breath ? 22.0f : 9.0f));
    const float blow = p(pSecond) * s.breath;
    if (blow > 0.003f) {
        const float base = s.toneHz * semisToRatio(-0.9f * (1.0f - s.breath) + 0.25f * pressure()) * (1.0f + 0.0012f * s.hunt[1]);
        const float tremble = 1.0f + 0.14f * s.hunt[3];
        const float third = semisToRatio(3.86f + p(pSecTune)), fifth = 1.4983f;
        whine(s, 0, base, 0.34f * blow * tremble, 0.35f * p(pWhTone), c.l, 1.0f, c.r, 0.8f);
        whine(s, 1, base * third * 1.001f, 0.27f * blow, 0.35f * p(pWhTone), c.l, 0.75f, c.r, 1.0f);
        whine(s, 2, base * fifth * 0.9992f, 0.22f * blow * (2.0f - tremble), 0.35f * p(pWhTone), c.l, 0.9f, c.r, 0.9f);
        s.jet.set(clampf(base * 1.25f, 60.0f, 12000.0f), 0.35f, c.inv);
        const float breath = 0.55f * blow;
        s.jet.run(s.nz2, kChunk, [&](unsigned i, float, float bp) { c.l[i] += breath * bp; c.r[i] += breath * bp; });
    }
    if (p(pWhine) > 0.002f) whine(s, 3, s.toneHz * 2.0f * p(pWhRatio), 0.10f * p(pWhine), p(pWhTone), c.l, 0.6f, c.r, 1.0f);
}

// Train: every axle hits every rail joint, near bogies louder than far ones.
void RotorEngine::train(Voice& s, Chunk& c) {
    const std::uint32_t step = inc(s.beatHz);
    const unsigned axles = std::min(c.blades, 6u);
    for (unsigned k = 0; k < axles; ++k) {
        const std::uint32_t at = static_cast<std::uint32_t>((kAxles[axles - 1u][k] + 0.012f * c.wear * s.height[k]) * 4.2949e9f);
        const std::uint32_t to = at - s.cycle;
        if (step == 0u || to >= step * kChunk) continue;
        const unsigned i = std::min(kChunk - 1u, to / step);
        if (k == 0) ++s.beats;
        s.size = kAxleSize[k] * (1.0f + 0.35f * c.wear * s.height[k + 6u]) * (1.0f + 0.15f * s.nz2[i]) * (0.6f + 0.4f * c.load);
        s.side = k * 2u < axles ? -0.45f : 0.45f;
        s.click = s.size;
        s.boom = s.size;
        s.boomPhase = 0;
        c.hitL[i] += 0.9f * s.size * (1.0f - s.side);
        c.hitR[i] += 0.9f * s.size * (1.0f + s.side);
    }
    s.cycle += step * kChunk;
    const float v = clampf(0.35f + 0.65f * s.spin, 0.0f, 1.0f);
    // The joint: a dull blow on the sleeper bed and a scrape of steel.
    const float knock = 1.9f * p(pSlap), down = exp2Fast(-1.442695f * c.inv / 0.045f), scrape = exp2Fast(-1.442695f * c.inv / (0.004f + 0.02f * (1.0f - c.edge)));
    const float thump = 1.5f * p(pThump);
    const std::uint32_t slow = inc((52.0f + 60.0f * s.boom) / p(pSize) * c.doppler);
    s.air2.set(1500.0f * p(pColor) * c.doppler, 0.7f, c.inv);
    const float gl = 1.0f - s.side, gr = 1.0f + s.side;
    s.air2.run(s.nz2, kChunk, [&](unsigned i, float lp, float bp) {
        s.click *= scrape;
        s.boom *= down;
        s.boomPhase += slow;
        const float y = knock * s.click * (bp + 0.6f * lp);
        c.l[i] += gl * y;
        c.r[i] += gr * y;
        c.low[i] += thump * s.boom * sinPhase(s.boomPhase);
    });
    // Rolling: rough wheels, modulated once per wheel turn.
    const std::uint32_t wheel = inc(s.beatHz * 6.7f);
    s.osc[3] += wheel * kChunk;
    const float flat = 1.0f + p(pChop) * (0.6f * sinPhase(s.osc[3]) + 0.3f * sinPhase(s.osc[3] * 2u));
    const float roll = 1.9f * p(pNoise) * v * flat;
    s.air.set((260.0f + 330.0f * v) * p(pColor) / p(pSize) * c.doppler, 1.5f - 1.25f * p(pFocus), c.inv);
    s.jet.set((290.0f + 370.0f * v) * p(pColor) / p(pSize) * c.doppler, 1.5f - 1.25f * p(pFocus), c.inv);
    s.air.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) { c.l[i] += roll * (lp + 0.5f * bp); c.hitL[i] += 0.006f * roll * s.nz[i]; });
    s.jet.run(s.nz2, kChunk, [&](unsigned i, float lp, float bp) { c.r[i] += roll * (lp + 0.5f * bp); c.hitR[i] += 0.006f * roll * s.nz2[i]; });
    // Flange squeal comes and goes with the curve; the wheel (CC1) is the curve.
    const float curve = clampf(1.4f * s.hunt[2] - 0.35f + 1.3f * modWheel(), 0.0f, 1.0f);
    s.squeal += (curve - s.squeal) * std::min(1.0f, c.dt * 7.0f);
    const float cry = 0.30f * p(pSecond) * s.squeal;
    if (cry > 0.001f) {
        const float hz = s.toneHz * semisToRatio(12.0f + p(pSecTune)) * (1.0f + 0.006f * s.hunt[1] + 0.004f * s.nz[3]);
        whine(s, 0, hz, cry * (0.7f + 0.3f * s.nz[5]), 0.8f, c.l, 1.0f, c.r, 0.4f);
        whine(s, 1, hz * 1.3483f, cry * 0.6f, 0.4f, c.l, 0.4f, c.r, 1.0f);
    }
    if (p(pWhine) > 0.002f) whine(s, 2, s.toneHz * p(pWhRatio) * s.spin, 0.16f * p(pWhine), p(pWhTone), c.l, 0.8f, c.r, 0.8f);
    if (p(pHiss) > 0.002f) for (unsigned i = 0; i < kChunk; ++i) { const float x = 0.20f * p(pHiss) * v * s.soft[0].hp(s.nz2[i]); c.l[i] += x; c.r[i] -= 0.7f * x; }
}

// Press: a cam shaft with sixteen positions works a stamp, a return stroke, a
// ratchet feeder and an air valve.
void RotorEngine::press(Voice& s, Chunk& c) {
    const std::uint32_t step = inc(s.beatHz);
    const Cam& cam = kCams[(pi(pBlades) == 0 ? 0 : pi(pBlades) - 1) % 12];
    const std::uint32_t toStep = 0x10000000u - (s.cycle & 0x0FFFFFFFu);
    if (step != 0u && toStep <= step * kChunk) {
        const unsigned i = std::min(kChunk - 1u, (toStep - 1u) / step);
        s.step = (s.step + 1u) & 15u;
        if (s.step == 0) ++s.beats;
        const std::uint16_t bit = static_cast<std::uint16_t>(0x8000u >> s.step);
        const float vary = 1.0f + 0.35f * c.wear * s.nz2[i], force = 0.45f + 0.65f * c.load;
        if ((cam.stamp & bit) != 0u) {
            s.boom = 1.35f * vary * force;
            s.boomPhase = 0;
            s.click = 1.2f * vary * force * p(pSlap);
            c.hitL[i] += 2.2f * vary * force;
            c.hitR[i] += 2.2f * vary * force;
            s.side = 0.0f;
        }
        if ((cam.clank & bit) != 0u) {
            s.click += 0.45f * vary * p(pSlap);
            s.side = 0.5f;
            c.hitL[i] += 0.5f * vary;
            c.hitR[i] += 1.3f * vary;
        }
        if ((cam.ratchet & bit) != 0u) s.squeal = (0.55f + 0.35f * s.nz[i]) * p(pSecond); // pawl
        if ((cam.valve & bit) != 0u) s.burst = p(pHiss) * vary;
    }
    s.cycle += step * kChunk;
    const float down = exp2Fast(-1.442695f * c.inv / 0.075f), scrape = exp2Fast(-1.442695f * c.inv / (0.006f + 0.05f * (1.0f - c.edge)));
    const float tick = exp2Fast(-1.442695f * c.inv / 0.0035f), sigh = exp2Fast(-1.442695f * c.inv / (0.035f + 0.16f * (1.0f - p(pChop))));
    const float thump = 1.8f * p(pThump);
    const std::uint32_t slow = inc((44.0f + 95.0f * s.boom * s.boom) / p(pSize) * c.doppler);
    s.air2.set(1100.0f * p(pColor) * c.doppler, 1.3f - 1.0f * p(pFocus), c.inv);
    s.soft[0].a = clampf(kTwoPi * 3000.0f * c.inv, 0.0f, 1.0f);
    const float gl = 1.0f - 0.8f * s.side, gr = 1.0f + 0.8f * s.side;
    s.air2.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) {
        s.click *= scrape;
        s.boom *= down;
        s.squeal *= tick;
        s.burst *= sigh;
        s.boomPhase += slow;
        const float y = 1.7f * s.click * (bp + 0.7f * lp);
        const float hp = s.soft[0].hp(s.nz2[i]);
        c.l[i] += gl * y + 0.9f * s.squeal * hp + 0.42f * s.burst * hp;
        c.r[i] += gr * y + 0.5f * s.squeal * hp + 0.75f * s.burst * hp;
        c.hitL[i] += 0.22f * s.squeal * s.nz[i];
        c.low[i] += thump * s.boom * sinPhase(s.boomPhase);
    });
    // Conveyor and line motors.
    const float belt = 0.45f * p(pNoise) * p(pNoise);
    s.air.set(340.0f, 0.9f, c.inv);
    const std::uint32_t slat = inc(s.beatHz * 32.0f);
    s.osc[3] += slat * kChunk;
    const float slats = 1.0f + 0.6f * sinPhase(s.osc[3]);
    if (belt > 0.001f) s.air.run(s.nz2, kChunk, [&](unsigned i, float lp, float bp) { const float x = belt * slats * (lp + bp); c.l[i] += x; c.r[i] += x * 0.8f; });
    if (p(pWhine) > 0.002f) whine(s, 0, s.toneHz * 0.5f * p(pWhRatio), 0.20f * p(pWhine), p(pWhTone), c.l, 1.0f, c.r, 0.85f);
}

// Hand piece or servo: flutes, a bearing that is not round, a load that bites.
void RotorEngine::drill(Voice& s, Chunk& c) {
    const float bite = s.soft[1].lp(s.nz2[0]);
    s.soft[1].a = 0.25f;
    const float hz = s.toneHz * (1.0f + 0.012f * c.wear * s.hunt[1] + 0.05f * c.wear * c.load * bite);
    const float level = 0.95f * p(pSlap) * (0.6f + 0.4f * c.load);
    bladeTone(s, s.rotor[0], inc(hz), c.blades, 0.95f - 0.7f * c.edge * (0.5f + 0.5f * c.load), level, c.l, 1.0f, c.r, 0.7f);
    if (p(pSecond) > 0.002f)
        bladeTone(s, s.rotor[1], inc(hz * semisToRatio(12.0f + p(pSecTune)) * 1.0015f), c.blades, 0.8f, 0.6f * p(pSecond), c.l, 0.6f, c.r, 1.0f);
    whine(s, 0, hz * 2.02f * p(pWhRatio), 0.20f * p(pWhine), p(pWhTone), c.l, 0.7f, c.r, 1.0f);
    // Chips: noise only while a flute cuts.
    const float cut = 1.4f * p(pNoise) * c.load, chop = p(pChop), quiet = 1.0f - chop;
    s.air.set(3000.0f * p(pColor) * c.doppler, 1.4f - 1.2f * p(pFocus), c.inv);
    s.soft[0].a = clampf(kTwoPi * 4500.0f * c.inv, 0.0f, 1.0f);
    const float spray = 0.30f * p(pHiss);
    s.air.run(s.nz, kChunk, [&](unsigned i, float, float bp) {
        const float n = cut * bp * (quiet + 2.0f * chop * std::fabs(c.l[i]));
        const float w = spray * s.soft[0].hp(s.nz2[i]);
        c.hitL[i] = 0.06f * n + 0.01f * c.l[i];
        c.hitR[i] = 0.06f * n + 0.01f * c.r[i];
        c.l[i] += n + w;
        c.r[i] += n * 0.8f - w;
    });
    if (p(pThump) > 0.002f) whine(s, 1, hz / static_cast<float>(c.blades), 0.4f * p(pThump), 0.6f, c.low, 1.0f, c.low, 0.0f);
}

// Mechanical siren: a rotor chops air through two rings of ports.
void RotorEngine::siren(Voice& s, Chunk& c) {
    const float hz = s.toneHz * (1.0f + 0.0015f * s.hunt[1]);
    const float level = 1.05f * p(pSlap) * (0.45f + 0.55f * c.load), width = 0.95f - 0.72f * c.edge;
    float left[kChunk] = {}, right[kChunk] = {};
    bladeTone(s, s.rotor[0], inc(hz), c.blades, width, level, left, 1.0f, right, 0.6f);
    if (p(pSecond) > 0.002f) bladeTone(s, s.rotor[1], inc(hz * semisToRatio(3.16f + p(pSecTune))), c.blades, width, level * p(pSecond) * 1.4f, left, 0.6f, right, 1.0f);
    s.air.set(clampf(hz * 2.0f * p(pColor), 80.0f, 12000.0f), 1.5f - 1.35f * p(pFocus), c.inv);
    const float wash = 1.1f * p(pNoise) * (0.3f + 0.7f * c.load), chop = p(pChop), quiet = 1.0f - chop;
    s.soft[1].a = clampf(kTwoPi * 160.0f * c.inv, 0.0f, 1.0f);
    // The horn throat rounds the pulses off as it gets loud.
    s.air.run(s.nz, kChunk, [&](unsigned i, float lp, float bp) {
        const float n = wash * (0.5f * lp + bp);
        const float a = satCubic(1.25f * left[i]) + n * (quiet + 1.7f * chop * std::fabs(left[i]));
        const float b = satCubic(1.25f * right[i]) + n * (quiet + 1.7f * chop * std::fabs(right[i]));
        c.l[i] += a;
        c.r[i] += b;
        c.low[i] += 0.8f * p(pThump) * s.soft[1].lp(a + b);
        c.hitL[i] = 0.012f * a;
        c.hitR[i] = 0.012f * b;
    });
    whine(s, 0, s.toneHz * 0.25f * p(pWhRatio), 0.18f * p(pWhine), p(pWhTone), c.l, 0.9f, c.r, 0.9f);
    if (p(pHiss) > 0.002f) for (unsigned i = 0; i < kChunk; ++i) { const float x = 0.22f * p(pHiss) * s.soft[0].hp(s.nz2[i]); c.l[i] += x; c.r[i] -= x; }
}

// --- output -----------------------------------------------------------------------

void RotorEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    // Chunks have their own clock, so events inside them do not depend on how
    // the host slices the block.
    Voice& s = voices_[v];
    unsigned i = 0;
    while (i < n) {
        if (s.fifo == kChunk) {
            if (!s.alive) return;
            renderChunk(s);
            s.fifo = 0;
        }
        const unsigned run = std::min(n - i, kChunk - s.fifo);
        const float *a = s.outL + s.fifo, *b = s.outR + s.fifo;
        for (unsigned k = 0; k < run; ++k) { l[i + k] += a[k]; r[i + k] += b[k]; }
        i += run;
        s.fifo += run;
    }
}

void RotorEngine::onBus(float* l, float* r, unsigned n) {
    float mono[kTick];
    for (unsigned i = 0; i < n; ++i) {
        const float w = width_.next();
        const float m = 0.5f * (l[i] + r[i]), d = 0.5f * (l[i] - r[i]) * w;
        mono[i] = m;
        l[i] = toneL_.lp(m + d);
        r[i] = toneR_.lp(m - d);
    }
    low_.run(mono, n, [&](unsigned i, float, float bp) { const float x = rumble_.next() * bp; l[i] += x; r[i] += x; });
    glue_.process(l, r, n, p(pGlue));
    grit_[0].process(l, n);
    grit_[1].process(r, n);
    fly_.process(l, r, n);
}

} // namespace zero
