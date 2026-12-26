#include "engines/motor_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
namespace mp = motor_param;

namespace {
constexpr float kTurn = 4294967296.0f;
constexpr float kInvTurn = 1.0f / 4294967296.0f;
constexpr float kHotGas = 480.0f;   // speed of sound in the exhaust, m/s
constexpr float kInvChunk = 1.0f / 16.0f;
constexpr int kIdleKey = 36;        // REVS and DRIVE: this key idles, one semitone per key above
constexpr float kGearStep = 1.42f;  // ratio between neighbouring gears

// What makes each engine sound like itself. Angles in fractions of a working
// cycle (720 degrees, 360 for a two-stroke), counted at exhaust opening.
struct Spec {
    const char* name;
    unsigned cylinders;
    bool twoStroke;
    float fire[12];
    std::uint8_t bank[12];
    float runner[12];     // extra length up to the junction, metres
    float cross;          // 1 = all cylinders share one pipe, 0 = one per bank
    float idle, redline;  // rpm
    float pipe;           // metres
    float blowdown;       // time constant of the cylinder emptying, ms
    float ramp, open;     // valve opening ramp and duration
    float knock, mech;
    float mode[4];        // block and covers, Hz
    float airbox;         // Hz
    float reflect;
    float gain;
};

constexpr Spec kSpecs[static_cast<unsigned>(MotorType::Count)] = {
    {"SINGLE", 1, false, {0}, {0}, {0}, 1.0f, 1050, 8200, 1.25f, 1.5f, 0.055f, 0.33f, 0.25f, 0.8f, {170, 940, 2150, 4300}, 210, 0.8f, 1.0f},
    // 45 degree V on one crank pin: 315 degrees, then 405.
    {"V-TWIN", 2, false, {0, 0.4375f}, {0, 1}, {0, 0.12f}, 0.35f, 820, 6000, 1.05f, 2.0f, 0.055f, 0.34f, 0.3f, 0.9f, {130, 760, 1750, 3600}, 160, 0.8f, 0.95f},
    {"TRIPLE", 3, false, {0, 1 / 3.0f, 2 / 3.0f}, {0, 0, 0}, {0, 0.05f, 0.1f}, 1.0f, 1000, 9500, 1.3f, 1.1f, 0.055f, 0.33f, 0.15f, 0.6f, {210, 1150, 2500, 4800}, 260, 0.75f, 0.98f},
    {"INLINE 4", 4, false, {0, 0.25f, 0.5f, 0.75f}, {0, 0, 0, 0}, {0.05f, 0, 0, 0.05f}, 1.0f, 850, 7600, 1.55f, 1.1f, 0.05f, 0.33f, 0.15f, 0.6f, {190, 1050, 2350, 4700}, 230, 0.75f, 0.95f},
    // Boxer with one short and one long header pair: the pulses arrive unevenly.
    {"FLAT 4", 4, false, {0, 0.25f, 0.5f, 0.75f}, {0, 0, 0, 0}, {0, 0.75f, 0.12f, 0.9f}, 1.0f, 780, 7000, 1.9f, 1.5f, 0.05f, 0.34f, 0.2f, 0.6f, {150, 880, 2000, 4100}, 190, 0.75f, 0.85f},
    // Cross-plane crank: even as a whole, L R R L R L L R per bank.
    {"V8", 8, false, {0, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f}, {0, 1, 1, 0, 1, 0, 0, 1}, {0, 0.1f, 0.05f, 0.12f, 0, 0.06f, 0.1f, 0.03f}, 0.2f, 680, 6800, 1.9f, 1.6f, 0.05f, 0.35f, 0.15f, 0.5f, {120, 820, 1900, 3900}, 170, 0.75f, 1.3f},
    {"V10", 10, false, {0, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f}, {0, 1, 0, 1, 0, 1, 0, 1, 0, 1}, {0, 0, 0.03f, 0.03f, 0.05f, 0.05f, 0.02f, 0.02f, 0.04f, 0.04f}, 0.2f, 1300, 14500, 0.95f, 0.7f, 0.055f, 0.34f, 0.1f, 0.5f, {240, 1400, 3000, 5400}, 380, 0.7f, 1.15f},
    {"V12", 12, false, {0, 1 / 12.0f, 2 / 12.0f, 3 / 12.0f, 4 / 12.0f, 5 / 12.0f, 6 / 12.0f, 7 / 12.0f, 8 / 12.0f, 9 / 12.0f, 10 / 12.0f, 11 / 12.0f}, {0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1}, {0, 0, 0.04f, 0.04f, 0.02f, 0.02f, 0.05f, 0.05f, 0.01f, 0.01f, 0.03f, 0.03f}, 0.25f, 900, 9200, 1.2f, 0.9f, 0.05f, 0.34f, 0.1f, 0.4f, {180, 1250, 2700, 5000}, 330, 0.7f, 1.12f},
    {"DIESEL 6", 6, false, {0, 1 / 6.0f, 2 / 6.0f, 3 / 6.0f, 4 / 6.0f, 5 / 6.0f}, {0, 0, 0, 0, 0, 0}, {0, 0.1f, 0.2f, 0.2f, 0.1f, 0}, 1.0f, 560, 2500, 2.9f, 2.6f, 0.05f, 0.34f, 1.0f, 1.0f, {95, 1180, 2250, 3450}, 110, 0.65f, 1.0f},
    // Two-strokes: ports open fast and the expansion chamber answers hard.
    {"MOPED", 1, true, {0}, {0}, {0}, 1.0f, 1700, 10500, 0.7f, 0.65f, 0.05f, 0.42f, 0.15f, 0.7f, {380, 1900, 3600, 5600}, 420, 0.95f, 1.0f},
    {"CHAINSAW", 1, true, {0}, {0}, {0}, 1.0f, 2700, 13500, 0.22f, 0.45f, 0.035f, 0.42f, 0.2f, 1.2f, {520, 2300, 3900, 6100}, 700, 0.6f, 1.0f},
    // Two rotors with peripheral ports: open at once and overlapping at idle.
    {"ROTARY", 2, true, {0, 0.5f}, {0, 0}, {0, 0.03f}, 1.0f, 950, 9800, 1.5f, 1.0f, 0.025f, 0.46f, 0.05f, 0.35f, {230, 1200, 2700, 5100}, 300, 0.85f, 0.95f},
    // Farm engine: open stack, fires only when the governor asks for it.
    {"HIT+MISS", 1, false, {0}, {0}, {0}, 1.0f, 380, 1400, 0.55f, 2.4f, 0.03f, 0.36f, 0.3f, 2.2f, {105, 620, 1480, 3100}, 120, 0.7f, 1.0f},
};

const Spec& specOf(int type) { return kSpecs[type]; }
float snapGain(float snap) { return exp2Fast(1.4f * snap - 0.7f); }
// Control rate only.
float log2f(float x) { return std::log2(x); }
} // namespace

unsigned MotorEngine::cylinders(MotorType t) { return kSpecs[static_cast<unsigned>(t)].cylinders; }
bool MotorEngine::twoStroke(MotorType t) { return kSpecs[static_cast<unsigned>(t)].twoStroke; }
float MotorEngine::idleRpm(MotorType t) { return kSpecs[static_cast<unsigned>(t)].idle; }
float MotorEngine::redlineRpm(MotorType t) { return kSpecs[static_cast<unsigned>(t)].redline; }

MotorEngine::MotorEngine() : VaEngineBase("motor", "MOTOR", EngineCategory::Simulation, kEngines) {
    info_.tagline = "COMBUSTION SIMULATOR";
    std::vector<std::string> types;
    for (const Spec& s : kSpecs) types.push_back(s.name);
    // Order must match enum Param.
    section("ENGINE");
    addEnum(mp::kType, "TYPE", types, static_cast<unsigned>(MotorType::V8));
    addExp(mp::kSize, "SIZE", 0.4f, 2.5f, 1.0f, "x");
    add(mp::kUneven, "UNEVEN", 0.0f, 1.0f, 1.0f);
    add(mp::kChaos, "CHAOS", 0.0f, 1.0f, 0.4f);
    add(mp::kLump, "LUMP", 0.0f, 1.0f, 0.3f);
    add(mp::kSnap, "SNAP", 0.0f, 1.0f, 0.6f);
    add(mp::kTurbulence, "TURBULENC", 0.0f, 1.0f, 0.45f);
    section("PLAY");
    addEnum(mp::kPlay, "KEYS", {"TUNED", "REVS", "DRIVE"}, 1);
    addEnum(mp::kOctave, "OCTAVE", {"-2", "-1", "0", "+1", "+2"}, 2);
    addEnum(mp::kVoices, "VOICES", {"MONO", "LEGATO", "POLY"}, 1);
    addExp(mp::kGlide, "GLIDE", 0.003f, 3.0f, 0.03f, "s");
    add(mp::kSwoop, "SWOOP", -36.0f, 36.0f, 0.0f, "st");
    addExp(mp::kDecay, "DECAY", 0.03f, 10.0f, 10.0f, "s"); // fully up = holds
    addEnum(mp::kNoteOff, "NOTE OFF", {"GATE", "STOP", "IDLE"}, 2);
    addExp(mp::kRelease, "RELEASE", 0.01f, 4.0f, 0.12f, "s");
    section("THROTTLE");
    add(mp::kLoad, "LOAD", 0.0f, 1.0f, 0.55f);
    add(mp::kSurge, "SURGE", 0.0f, 1.0f, 0.3f);
    add(mp::kVelocity, "VELOCITY", 0.0f, 1.0f, 0.7f);
    addExp(mp::kInertia, "INERTIA", 0.08f, 8.0f, 0.7f, "s");
    addExp(mp::kIdle, "IDLE", 0.5f, 2.0f, 1.0f, "x");
    addExp(mp::kRedline, "REDLINE", 0.5f, 2.0f, 1.0f, "x");
    addExp(mp::kIdleTime, "IDLE TIME", 0.1f, 30.0f, 1.5f, "s");
    add(mp::kStarter, "STARTER", 0.0f, 3.0f, 0.0f, "s");
    section("GEARS");
    addEnum(mp::kGears, "GEARS", {"1", "2", "3", "4", "5", "6", "7", "8"}, 4);
    addExp(mp::kShift, "SHIFT", 0.03f, 0.6f, 0.13f, "s");
    addExp(mp::kLimRate, "LIM RATE", 3.0f, 30.0f, 13.0f, "Hz");
    addExp(mp::kBlipRate, "BLIP RATE", 0.1f, 20.0f, 1.0f, "Hz");
    add(mp::kBlipDepth, "BLIP", 0.0f, 1.0f, 0.0f);
    addEnum(mp::kWheel, "WHEEL", {"THROTTLE", "LOAD", "LIMITER", "MUFFLER"}, 0);
    section("EXHAUST");
    addExp(mp::kPipe, "PIPE", 0.25f, 4.0f, 1.0f, "x");
    add(mp::kReflect, "REFLECT", 0.0f, 1.0f, 0.6f);
    add(mp::kRasp, "RASP", 0.0f, 1.0f, 0.35f);
    add(mp::kMuffler, "MUFFLER", 0.0f, 1.0f, 0.3f);
    add(mp::kPops, "POPS", 0.0f, 1.0f, 0.35f);
    add(mp::kPipeTrack, "PIPE TRK", 0.0f, 1.0f, 0.3f);
    add(mp::kSplit, "SPLIT", 0.0f, 1.0f, 0.4f);
    section("INDUCTION");
    add(mp::kIntake, "INTAKE", 0.0f, 1.0f, 0.4f);
    addExp(mp::kIntTone, "INT TONE", 0.3f, 4.0f, 1.0f, "x");
    add(mp::kTurbo, "TURBO", 0.0f, 1.0f, 0.0f);
    addExp(mp::kSpool, "SPOOL", 0.1f, 4.0f, 0.7f, "s");
    add(mp::kBlowOff, "BLOW OFF", 0.0f, 1.0f, 0.5f);
    add(mp::kWhine, "WHINE", 0.0f, 1.0f, 0.0f);
    addExp(mp::kWhRatio, "WH RATIO", 1.0f, 40.0f, 11.0f, "x");
    section("BLOCK");
    add(mp::kMech, "VALVES", 0.0f, 1.0f, 0.35f);
    add(mp::kKnock, "KNOCK", 0.0f, 1.0f, 0.4f);
    add(mp::kBlock, "BLOCK", 0.0f, 1.0f, 0.5f);
    addExp(mp::kBlockTune, "BLK TUNE", 0.4f, 2.5f, 1.0f, "x");
    section("SCENE");
    addEnum(mp::kMove, "MOVE", {"OFF", "PASS", "LAPS", "ORBIT"}, 0);
    addExp(mp::kMvSpeed, "KM/H", 20.0f, 600.0f, 160.0f, "km/h");
    addExp(mp::kMvDist, "DISTANCE", 1.5f, 100.0f, 8.0f, "m");
    addExp(mp::kMvLead, "APPROACH", 0.2f, 8.0f, 1.5f, "s");
    addEnum(mp::kPack, "PACK", {"1", "2", "3"}, 0);
    add(mp::kSpread, "SPREAD", 0.0f, 1.0f, 0.35f);
    section("MASTER");
    add(mp::kRumble, "RUMBLE", 0.0f, 1.0f, 0.5f);
    addExp(mp::kTone, "TONE", 400.0f, 18000.0f, 15000.0f, "Hz");
    add(mp::kGrit, "GRIT", 0.0f, 1.0f, 0.35f);
    add(mp::kGlue, "GLUE", 0.0f, 1.0f, 0.5f);
    add(mp::kWidth, "WIDTH", 0.0f, 1.5f, 0.9f);
    add(mp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "LOAD", mp::kLoad);
    aliasMacro(22, "MUFFLER", mp::kMuffler);
    aliasMacro(23, "RASP", mp::kRasp);
    aliasMacro(24, "BLIP", mp::kBlipDepth);
    setVoiceMode(VoiceMode::Legato);
}

bool MotorEngine::onInitialize() {
    unsigned ring = 1024;
    while (static_cast<float>(ring) < 0.036f * sampleRate()) ring <<= 1u; // the longest pipe, there and back
    ring = std::min(ring, kMaxRing);
    ringMask_ = ring - 1u;
    pipes_.assign(static_cast<std::size_t>(ring) * kEngines * 6u, 0.0f);
    float* at = pipes_.data();
    for (unsigned v = 0; v < kEngines; ++v) {
        Voice& s = voices_[v];
        s.env.setSampleRate(sampleRate() * kInvChunk);
        for (Pipe& p : s.pipe) {
            p.fwd = at; at += ring;
            p.back = at; at += ring;
            p.join = at; at += ring;
            p.chamber.prepare(static_cast<unsigned>(0.012f * sampleRate()));
        }
    }
    fly_.prepare(sampleRate());
    glue_.prepare(sampleRate());
    return true;
}

void MotorEngine::onReset() {
    fly_.reset();
    glue_.reset();
    for (auto& g : grit_) g.reset();
    toneL_.reset();
    toneR_.reset();
    width_.snap(p(pWidth));
}

void MotorEngine::onParameter(unsigned index) {
    if (index == pVoices) {
        static constexpr VoiceMode kModes[3] = {VoiceMode::Mono, VoiceMode::Legato, VoiceMode::Poly};
        for (unsigned v = 0; v < kEngines; ++v) if (voices_[v].alive) releaseEngine(v); // also the pack
        setVoiceMode(kModes[pi(pVoices)]);
    }
}

void MotorEngine::onControl() {
    // Crank angles: UNEVEN morphs from an ideal engine to the real one.
    const Spec& spec = specOf(pi(pType));
    cylinders_ = spec.cylinders;
    const float uneven = p(pUneven), even = 1.0f / static_cast<float>(cylinders_);
    const float intake = spec.twoStroke ? 0.12f : 0.29f, ignite = spec.twoStroke ? 0.28f : 0.195f;
    for (unsigned c = 0; c < cylinders_; ++c) {
        const float ideal = even * static_cast<float>(c);
        const std::uint32_t at = static_cast<std::uint32_t>((ideal + (spec.fire[c] - ideal) * uneven) * kTurn);
        fireAt_[c] = at;
        intakeAt_[c] = at + static_cast<std::uint32_t>(intake * kTurn);
        igniteAt_[c] = at - static_cast<std::uint32_t>(ignite * kTurn);
    }
    fly_.control(static_cast<Motion>(pi(pMove)), p(pMvSpeed) * (1.0f / 3.6f), p(pMvDist), 1.1f, p(pMvLead), tickSeconds(), kInvTick);
    for (auto& g : grit_) g.set(ShaperCurve::Soft, 0.8f * p(pGrit), invSampleRate(), kInvTick);
    toneL_.setHz(p(pTone), invSampleRate());
    toneR_.a = toneL_.a;
    width_.to(p(pWidth), kInvTick);
    setOutputGain(p(pVolume) * 1.25f);
}

// --- keys ------------------------------------------------------------------------

float MotorEngine::tunedHz(const Voice& s) const {
    return noteToHz(static_cast<float>(s.note + 12 * (pi(pOctave) - 2)));
}

// In the mono modes slot 0 drives the whole pack; the other slots stay unused.
bool MotorEngine::voiceActive(unsigned v) const {
    if (poly()) return voices_[v].alive;
    if (v != 0) return false;
    for (const Voice& s : voices_) if (s.alive) return true;
    return false;
}

void MotorEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    const unsigned pack = poly() ? 1u : static_cast<unsigned>(pi(pPack)) + 1u;
    static constexpr float kDetune[3][3] = {{0.0f, 0.0f, 0.0f}, {-1.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 1.0f}};
    for (unsigned k = 0; k < pack; ++k) {
        Voice& s = voices_[v + k];
        const float place = kDetune[pack - 1u][k];
        s.detune = place;
        s.panL = 1.0f - 0.8f * std::max(0.0f, place);
        s.panR = 1.0f + 0.8f * std::min(0.0f, place);
        startEngine(v + k, note, velocity, legato);
    }
}

void MotorEngine::voiceRelease(unsigned v) {
    if (poly()) { releaseEngine(v); return; }
    if (v != 0) return;
    for (unsigned k = 0; k < kEngines; ++k) if (voices_[k].alive) releaseEngine(k);
}

// What a note latches comes from target(): p() is still on its way when a preset
// change and a note arrive together.
void MotorEngine::startEngine(unsigned v, int note, float velocity, bool legato) {
    Voice& s = voices_[v];
    const bool fresh = !s.alive;
    s.note = note;
    s.velocity = velocity;
    s.held = true;
    if (fresh) {
        const std::uint32_t entropy = s.rng.nextU32();
        s.alive = true;
        s.crank = pi(pPlay) == 0 ? 0u : entropy; // tuned notes start on the same beat
        s.fifo = kChunk;
        s.wobble = s.meanGas = s.throttle = s.load = s.spool = s.bov = s.popCluster = 0.0f;
        s.tick = s.knock = 0.0f;
        s.idling = s.cutClock = s.shift = 0.0f;
        s.gear = 0;
        s.coast = 0;
        s.limiter = s.cut = false;
        s.duck = 1.0f;
        s.lifted = true;
        for (Cylinder& c : s.cyl) {
            c.p = 0.0f;
            c.trim = 1.0f + 0.10f * s.rng.next();
            c.misfired = false;
        }
        const Spec& spec = specOf(pi(pType));
        s.timer = target(pStarter);
        s.phase = s.timer > 0.03f ? Phase::Cranking : Phase::Running;
        s.rpm = s.phase == Phase::Cranking ? 60.0f : spec.idle * target(pIdle);
        s.speed = s.rpm;
        s.glide = log2f(tunedHz(s)) + target(pSwoop) * (1.0f / 12.0f);
        if (s.phase == Phase::Cranking) s.knock += 0.6f; // the solenoid throws the pinion in
        s.amp.snap(0.0f);
    } else if (s.phase != Phase::Cranking) {
        // The engine is still turning: it only gets another command.
        if (s.phase == Phase::Dying) s.phase = Phase::Running;
        if (!legato && std::fabs(target(pSwoop)) > 0.01f) s.glide = log2f(tunedHz(s)) + target(pSwoop) * (1.0f / 12.0f);
    }
    if (!legato) {
        s.surge = 1.0f;
        s.blipClock = 0.0f;
        const Motion m = static_cast<Motion>(pi(pMove));
        if (v == 0 && (m == Motion::Pass || (fresh && m != Motion::Still && started_ == 0))) fly_.start();
    }
    ++started_;
    setEnvelope(s, target(pRelease));
    s.env.noteOn();
}

void MotorEngine::setEnvelope(Voice& s, float release) {
    const float decay = target(pDecay);
    s.env.setAdsr(0.002f, decay, decay > 9.5f ? 1.0f : 0.0f, release);
}

void MotorEngine::releaseEngine(unsigned v) {
    Voice& s = voices_[v];
    s.held = false;
    s.idling = 0.0f;
    const NoteOff off = static_cast<NoteOff>(pi(pNoteOff));
    if (off == NoteOff::Gate || s.phase == Phase::Cranking) {
        setEnvelope(s, std::max(0.03f, target(pRelease)));
        s.env.noteOff();
    } else if (off == NoteOff::Stop) {
        s.phase = Phase::Dying;
    }
}

void MotorEngine::voiceKill(unsigned v) {
    // Only a panic or initialize() gets here (one engine keeps its rings warm
    // between notes), so this is also where the random sequence restarts.
    Voice& s = voices_[v];
    s.alive = s.held = false;
    s.phase = Phase::Off;
    s.env.reset();
    s.amp.snap(0.0f);
    s.rpm = 0.0f;
    s.fired = s.popped = 0;
    s.rng.seed(77u + 13u * v);
    s.wander = s.wanderTo = 0.0f;
    s.ring = 0;
    for (Pipe& p : s.pipe) {
        if (!p.fwd) continue;
        std::fill(p.fwd, p.fwd + 3u * (ringMask_ + 1u), 0.0f); // the three rings are neighbours
        p.openLp = p.end = p.lead = p.chamberLp = p.popEnv = p.popLp = p.dc = 0.0f;
        p.muffler.reset();
        p.chamber.clear();
        p.primed = false;
    }
    s.airbox.reset();
    s.sub.reset();
    s.hiss.reset();
    s.block.reset();
    s.turbLp = 0.0f;
    s.fifo = kChunk;
    started_ = 0;
}

// --- the machine ------------------------------------------------------------------

void MotorEngine::pop(Voice& s, unsigned bank, float size) {
    s.pipe[bank & 1u].popEnv += size;
    ++s.popped;
}

// Exhaust valve of cylinder c opens: how much gas is behind it?
void MotorEngine::fire(Voice& s, unsigned c, unsigned bank) {
    const Spec& spec = specOf(pi(pType));
    Cylinder& cyl = s.cyl[c];
    const float a = s.rng.next(), b = 0.5f * (s.rng.next() + 1.0f);
    const float idle = spec.idle * p(pIdle);
    const float idleness = pi(pPlay) == 0 && s.held ? 0.5f : clampf(1.7f - 0.7f * s.rpm / idle, 0.0f, 1.0f);
    const float lump = p(pLump) * idleness;
    ++s.fired;
    const float vacuum = -0.05f - 0.13f * clampf(s.rpm / (spec.redline * p(pRedline)), 0.0f, 1.0f);
    const bool burning = s.phase == Phase::Running && !s.cut;
    bool hit = burning;
    if (hit && pi(pType) == static_cast<int>(MotorType::HitMiss)) {
        if (s.coast > 0) { --s.coast; hit = false; }
        else s.coast = static_cast<unsigned>((1.0f - s.load) * (2.0f + 6.0f * p(pLump)) + 0.8f * b); // the governor latches the valve
    }
    if (hit && b < 0.20f * lump) { hit = false; cyl.misfired = true; }
    if (hit) {
        const float charge = 0.12f + 1.05f * s.load * (1.0f + 0.5f * p(pTurbo) * s.spool);
        float gas = charge * (1.0f + 0.45f * p(pChaos) * a * (1.1f - 0.75f * s.load) + 0.65f * lump * a); // steadier under load
        if (cyl.misfired) { gas *= 1.45f; cyl.misfired = false; } // two charges burn at once
        cyl.p = (vacuum + gas) * (1.0f + (cyl.trim - 1.0f) * (0.4f + 1.6f * p(pUneven)));
    } else {
        cyl.p = vacuum * (0.8f + 0.4f * b);
        if (s.phase == Phase::Cranking) { // a cold cylinder coughs before it catches
            const float left = s.timer / std::max(0.05f, p(pStarter));
            if (b > 0.55f + 0.45f * left) cyl.p = 0.35f + 0.4f * (0.5f + 0.5f * a);
        }
    }
    // Every pulse pushes the crank, less at speed (same energy on a faster
    // flywheel). Only the deviation counts: the average is the engine speed.
    s.meanGas += (cyl.p - s.meanGas) * 0.12f;
    s.wobble += (cyl.p - s.meanGas) * 0.03f * (0.35f + 1.8f * lump) * std::min(1.0f, idle / std::max(1.0f, s.rpm));
    // Unburnt fuel lights up in the hot pipe: overrun, limiter, gear change.
    const float pops = p(pPops) + (1.0f - p(pPops)) * 0.6f * pressure() * (p(pPops) > 0.0f ? 1.0f : 0.0f);
    if (pops > 0.0f && (s.load < 0.16f || s.cut) && s.rpm > 1.35f * idle && s.phase != Phase::Cranking) {
        // Same rate per second whatever the number of cylinders, in bursts.
        const float rate = s.rpm * static_cast<float>(cylinders_) * (spec.twoStroke ? 1.0f / 60.0f : 1.0f / 120.0f);
        const float chance = 9.0f * pops * std::sqrt(pops) * (0.6f + 2.4f * s.popCluster) / rate;
        const float dice = 0.5f * (s.rng.next() + 1.0f);
        if (dice < chance) {
            pop(s, bank, (0.8f + 2.4f * b * b) * (0.6f + 0.8f * pops));
            s.popCluster = 1.0f;
        }
    }
}

void MotorEngine::runMachine(Voice& s, float dt) {
    const Spec& spec = specOf(pi(pType));
    const float idle = spec.idle * p(pIdle), red = std::max(1.2f * idle, spec.redline * p(pRedline));
    const Play play = static_cast<Play>(pi(pPlay));
    const int wheel = pi(pWheel);
    const float effort = 1.0f - p(pVelocity) * (1.0f - s.velocity);
    const float toRpm = (spec.twoStroke ? 60.0f : 120.0f) / static_cast<float>(cylinders_); // firing Hz -> rpm

    // Nothing mechanical ever holds a speed exactly.
    if ((s.rng.nextU32() >> 22) == 0u) s.wanderTo = s.rng.next();
    s.wander += (s.wanderTo - s.wander) * dt * 5.0f;
    s.wobble -= s.wobble * std::min(0.5f, dt * 14.0f);
    s.surge -= s.surge * dt * 6.0f;
    s.popCluster -= s.popCluster * dt * 11.0f;

    const float wheelLoad = wheel <= 1 ? modWheel() : 0.0f;
    float hold = p(pLoad) * (0.45f + 0.55f * effort);
    hold += (1.0f - hold) * clampf(wheelLoad + 0.8f * pressure(), 0.0f, 1.0f);
    const float full = 0.3f + 0.7f * clampf(effort + wheelLoad, 0.0f, 1.0f);

    // Throttle hand: phase 0 = open.
    s.blipClock += p(pBlipRate) * dt;
    if (s.blipClock >= 1.0f) s.blipClock -= 1.0f;
    const float blip = p(pBlipDepth);

    // Limiter clock: half a period without spark, half with.
    const bool stutter = wheel == 2 && modWheel() > 0.03f && s.held;
    if (s.limiter || stutter) {
        const bool before = s.cut;
        s.cutClock += p(pLimRate) * dt;
        if (s.cutClock >= 1.0f) s.cutClock -= 1.0f;
        s.cut = s.cutClock < (stutter ? 0.2f + 0.45f * modWheel() : 0.5f);
        if (before && !s.cut && p(pPops) > 0.0f && s.rng.next() < 1.6f * p(pPops) - 0.6f) pop(s, s.fired, 0.5f + 0.7f * p(pPops));
    } else {
        s.cut = false;
        s.cutClock = 0.0f;
    }

    float u = 0.0f, duck = s.cut ? 0.45f : 1.0f; // throttle position, level of a shut one
    if (s.phase == Phase::Cranking) {
        // The starter drags the engine over every compression stroke.
        s.timer -= dt;
        s.speed += (230.0f - s.speed) * std::min(1.0f, dt * 12.0f);
        const float c = sinPhase(s.crank * cylinders_);
        s.compression = c * c;
        const float drag = 0.75f / (1.0f + 0.35f * static_cast<float>(cylinders_ - 1u));
        s.rpm = std::max(40.0f, s.speed * (1.0f - drag * s.compression));
        if (s.timer <= 0.0f) {
            s.phase = Phase::Running;
            s.speed = s.rpm = 230.0f;
            s.glide = log2f(s.rpm / toRpm);
            s.surge = 1.0f;
        }
        u = 0.2f;
    } else if (s.phase == Phase::Dying) {
        // Ignition off: friction and compression stop it, quicker near the end.
        s.speed -= dt * (idle * 0.85f + s.speed * std::min(6.0f, 1.6f / p(pInertia)));
        const float c = sinPhase(s.crank * cylinders_);
        s.rpm = std::max(1.0f, s.speed * (1.0f - 0.35f * c * c * clampf(1.6f - s.speed / idle, 0.0f, 1.0f)));
        if (s.speed < 0.16f * idle) { s.phase = Phase::Off; s.speed = 0.0f; }
    } else if (play == Play::Tuned && (s.held || s.env.releasing())) {
        const float closed = 0.5f - 0.5f * sinPhase(static_cast<std::uint32_t>(s.blipClock * 4294967000.0f) + 0x40000000u);
        u = hold + (1.0f - hold) * p(pSurge) * s.surge;
        u *= 1.0f - blip * closed;
        duck *= 1.0f - 0.55f * blip * closed;
        if (!s.held) u *= 0.3f;
        const float aim = log2f(tunedHz(s)) + (bend() + 0.45f * p(pSpread) * p(pSpread) * s.detune) * (1.0f / 12.0f);
        s.glide += (aim - s.glide) * std::min(1.0f, dt * 4.0f / target(pGlide));
        s.rpm = exp2Fast(s.glide) * toRpm;
        s.speed = s.rpm;
        s.gear = 0;
    } else {
        // REVS and DRIVE, and every engine that was left to idle.
        float aim = idle, quick = full * (1.0f - 0.18f * p(pSpread) * (1.0f + s.detune) * (s.detune != 0.0f ? 1.0f : 0.0f));
        if (s.held) {
            float semis = static_cast<float>(s.note - kIdleKey + 12 * (pi(pOctave) - 2)) + bend();
            if (wheel == 0) semis += 12.0f * modWheel();
            semis += (0.12f + (s.detune != 0.0f ? 1.2f * p(pSpread) : 0.0f)) * s.wander + 1.6f * p(pSpread) * s.detune;
            aim = std::max(0.6f * idle, idle * semisToRatio(semis));
            if (blip > 0.0f && s.blipClock > 0.42f) aim = std::max(idle, aim * exp2Fast(-2.4f * blip));
        } else {
            hold = 0.2f;
            aim = idle * (1.0f + 0.035f * p(pLump) * s.wander);
            s.idling += dt;
            if (s.idling > p(pIdleTime)) s.phase = Phase::Dying;
        }
        const unsigned gears = play == Play::Drive ? static_cast<unsigned>(pi(pGears)) + 1u : 1u;
        if (s.gear >= gears) s.gear = gears - 1u;
        // speed = what the engine would turn in first gear.
        const float ratio = exp2Fast(-0.5058909f * static_cast<float>(s.gear)); // 1 / kGearStep^gear
        const float invRatio = 1.0f / ratio;
        const float mass = 1.0f / (p(pInertia) * (1.0f + 0.6f * static_cast<float>(s.gear)));
        const float err = (aim - s.speed) / std::max(aim, s.speed);
        float geared = s.speed * ratio;
        const bool shifting = s.shift > 0.0f;
        if (s.limiter && (aim * ratio < 0.985f * red || shifting)) s.limiter = false;
        if (shifting) {
            // Clutch down: the engine runs free towards the next ratio.
            s.shift -= dt;
            u = s.shiftTo > 0 ? 0.0f : 0.75f;
            const float next = s.speed * exp2Fast(-0.5058909f * static_cast<float>(static_cast<int>(s.gear) + s.shiftTo));
            s.rpm += (next - s.rpm) * std::min(1.0f, dt * 3.2f / p(pShift));
            if (s.shift <= 0.0f) {
                s.gear = static_cast<unsigned>(static_cast<int>(s.gear) + s.shiftTo);
                if (s.shiftTo > 0 && s.rng.next() < 2.4f * p(pPops) - 0.6f) pop(s, s.fired, 0.7f + 0.9f * p(pPops));
            }
        } else {
            if (s.cut && !stutter) {
                s.speed -= red * 0.55f * dt * invRatio;
            } else if (err > 0.0f) {
                s.speed += std::min(red * mass * quick * invRatio * dt, (aim - s.speed) * std::min(1.0f, dt * 30.0f));
                u = hold + (full - hold) * clampf(err * 22.0f, 0.0f, 1.0f);
            } else {
                const float brake = red * (s.held ? 0.75f : 0.6f) / p(pInertia) * (0.25f + 0.75f * geared / red) * invRatio;
                s.speed += std::max(-brake * dt, (aim - s.speed) * std::min(1.0f, dt * 30.0f));
                u = hold * (1.0f - clampf(-err * 22.0f, 0.0f, 1.0f));
            }
            geared = s.speed * ratio;
            if (geared >= red) {
                if (s.gear + 1u < gears && aim > s.speed) { s.shiftTo = 1; s.shift = p(pShift); }
                else { s.speed = red * invRatio; geared = red; s.limiter = true; }
            } else if (s.gear > 0 && geared < std::max(1.15f * idle, 0.42f * red) && aim < s.speed * 0.99f) {
                s.shiftTo = -1;
                s.shift = 0.8f * p(pShift);
            }
            s.rpm += (geared - s.rpm) * std::min(1.0f, dt * 160.0f);
        }
        if (s.limiter && s.cut) u = 0.0f;
        // Keep the tuned pitch where the engine is, for the next note.
        s.glide = log2f(std::max(1.0f, s.rpm / toRpm));
    }
    if (s.cut) u = 0.0f;
    s.duck += (duck - s.duck) * std::min(1.0f, dt * 220.0f);
    // A lifted throttle dumps the boost through the relief valve.
    if (p(pTurbo) > 0.0f) {
        const float gas = s.phase == Phase::Running ? u * (play == Play::Tuned ? 1.0f : clampf(1.6f * s.rpm / red, 0.0f, 1.0f)) : 0.0f;
        s.spool += (gas - s.spool) * std::min(1.0f, dt / (gas > s.spool ? p(pSpool) : 0.8f));
        if (u > 0.4f) s.lifted = false;
        else if (!s.lifted && u < 0.2f) {
            s.lifted = true;
            if (s.spool > 0.25f) { s.bov = 1.0f; s.bovSize = s.spool; s.bovClock = 0.0f; s.spool *= 0.55f; }
        }
        s.bov -= s.bov * dt * 5.5f;
        s.bovClock += dt * (17.0f + 16.0f * s.bov);
        if (s.bovClock >= 1.0f) s.bovClock -= 1.0f;
    }
    s.throttle = u;
    s.load += (u - s.load) * std::min(1.0f, dt * (u > s.load ? 60.0f : 35.0f)); // manifold filling
}

// --- one chunk of sound --------------------------------------------------------------

void MotorEngine::renderChunk(Voice& s) {
    const float inv = invSampleRate(), sr = sampleRate();
    const float dt = static_cast<float>(kChunk) * inv;
    const Spec& spec = specOf(pi(pType));
    runMachine(s, dt);

    const float idle = spec.idle * p(pIdle);
    float level = s.env.next() * (0.6f + 0.4f * (1.0f - p(pVelocity) * (1.0f - s.velocity)));
    if (s.phase == Phase::Dying) level *= clampf((s.speed / idle - 0.16f) * 4.0f, 0.0f, 1.0f);
    if (s.phase == Phase::Off || !s.env.active()) level = 0.0f;
    level *= s.duck;
    if (fly_.gone()) level = 0.0f;
    if (level <= 0.0f && s.amp.value <= 1.0e-5f) { // rang out in the previous chunk
        s.alive = false;
        s.phase = Phase::Off;
        s.env.reset();
        std::fill(s.outL, s.outL + kChunk, 0.0f);
        std::fill(s.outR, s.outR + kChunk, 0.0f);
        started_ = 0;
        for (const Voice& o : voices_) started_ += o.alive ? 1u : 0u;
        return;
    }
    s.amp.to(level, kInvChunk);

    const float doppler = fly_.ratio();
    const float shaft = s.rpm * (1.0f + clampf(s.wobble, -0.12f, 0.12f)) * (1.0f / 60.0f) * doppler; // rev/s
    const float cps = spec.twoStroke ? shaft : 0.5f * shaft;
    const float firingHz = cps * static_cast<float>(cylinders_);
    const std::uint32_t inc = static_cast<std::uint32_t>(clampf(cps * inv, 1.0e-7f, 0.2f) * kTurn);
    const float size = p(pSize);

    float turb[kChunk], exc[kChunk] = {}, suck[kChunk] = {}, sum[kChunk], mid[kChunk] = {};
    float returned[2][kChunk];
    {
        const float a = clampf(kTwoPi * 5200.0f * inv, 0.0f, 0.9f), g = 6.0f * p(pTurbulence) * p(pTurbulence);
        float z = s.turbLp;
        for (unsigned i = 0; i < kChunk; ++i) {
            s.nz[i] = s.rng.next();
            z += (s.nz[i] - z) * a;
            turb[i] = g * z;
        }
        s.turbLp = z;
    }

    // Pipe lengths, following the key as far as PIPE TRK says.
    float metres = spec.pipe * p(pPipe);
    if (pi(pPlay) == 0) metres *= exp2Fast(p(pPipeTrack) * (6.7813597f - s.glide)); // reference 110 Hz
    const float maxLength = 0.42f * static_cast<float>(ringMask_);
    const float base = metres * sr / (kHotGas * doppler);
    const float split = 1.0f + 0.35f * p(pSplit);
    for (unsigned b = 0; b < 2; ++b) {
        Pipe& pipe = s.pipe[b];
        const float want = clampf(b == 0 ? base : base * split, 18.0f, maxLength);
        if (pipe.primed) pipe.length.to(want, kInvChunk);
        else { pipe.length.snap(want); pipe.primed = true; }
        // The wave coming back now left at least 18 samples ago: it is known
        // for the whole chunk and pushes against the gas leaving the valves.
        Ramp d = pipe.length;
        for (unsigned i = 0; i < kChunk; ++i) {
            const float x = d.next();
            const unsigned k = static_cast<unsigned>(x);
            const float f = x - static_cast<float>(k);
            const float a0 = pipe.back[(s.ring + i - k) & ringMask_], a1 = pipe.back[(s.ring + i - k - 1u) & ringMask_];
            returned[b][i] = a0 + (a1 - a0) * f;
        }
    }

    // Exhaust strokes.
    const float tuned = pi(pPlay) == 0 ? 1.0f : 0.0f;
    const std::uint32_t open = static_cast<std::uint32_t>(spec.open * kTurn);
    const float snap = exp2Fast(2.0f - 4.0f * p(pSnap));
    const float rampTurns = std::max(0.4f * spec.ramp * snap, 3.0f * static_cast<float>(inc) * kInvTurn);
    const float openInv = kInvTurn / rampTurns, closeInv = kInvTurn / 0.10f;
    const std::uint32_t shutFrom = open - static_cast<std::uint32_t>(0.10f * kTurn);
    const std::uint32_t rampEnd = std::min(shutFrom, static_cast<std::uint32_t>(rampTurns * kTurn));
    // Blowdown is choked flow: a fixed time, except that tuned notes scale it
    // above 110 Hz so that the pulses stay pulses.
    float empty = 1000.0f * inv / (spec.blowdown * size) * snapGain(p(pSnap));
    if (tuned > 0.0f) empty *= std::max(1.0f, firingHz * (1.0f / 130.0f));
    empty = clampf(empty, 0.0f, 0.6f);
    const float push = 0.55f * static_cast<float>(inc) * kInvTurn / spec.open; // the rising piston clears the rest
    const float runnerScale = sr / (kHotGas * doppler);
    const float breath = 3.2f / (2.0f + static_cast<float>(cylinders_)); // many small inlets add up to a steady flow
    const float busy = tuned > 0.0f ? std::min(1.0f, 130.0f / firingHz) : 1.0f; // at audio rate the ticks fuse into the note
    const float mech = p(pMech) * spec.mech * busy, knock = p(pKnock) * spec.knock * busy;
    const bool shared = spec.cross >= 1.0f;
    for (unsigned c = 0; c < cylinders_; ++c) {
        Cylinder& cyl = s.cyl[c];
        const unsigned bank = spec.bank[c];
        const float* wave = returned[bank];
        float* join = s.pipe[bank].join;
        const unsigned runner = s.ring + static_cast<unsigned>(clampf(spec.runner[c] * p(pUneven) * runnerScale, 0.0f, 400.0f));
        std::uint32_t th = s.crank - fireAt_[c];
        unsigned i = 0;
        while (i < kChunk) {
            if (th >= open) {
                const std::uint32_t wait = (0u - th + inc - 1u) / inc;
                if (wait > kChunk - i) break;
                i += wait; // kChunk = opens with the first sample of the next chunk
                th += wait * inc;
                fire(s, c, bank);
                exc[std::min(i, kChunk - 1u)] += mech * 0.10f * (1.0f + 0.6f * s.nz[c]);
            }
            // Opening, fully open, closing: integer bounds keep float compares
            // (slow on the VFP11) out of the sample loop.
            float gas = cyl.p;
            const auto run = [&](std::uint32_t until, auto lift) {
                for (; i < kChunk && th < until; ++i, th += inc) {
                    const float q = lift(th) * (gas - 0.35f * wave[i]);
                    gas += push - q * empty;
                    join[(runner + i) & ringMask_] += q + turb[i] * q * std::fabs(q);
                }
            };
            run(rampEnd, [&](std::uint32_t t) { const float x = static_cast<float>(t) * openInv; return x * (2.0f - x); });
            run(shutFrom, [](std::uint32_t) { return 1.0f; });
            run(open, [&](std::uint32_t t) { const float x = static_cast<float>(open - t) * closeInv; return x * (2.0f - x); });
            if (th >= open) exc[std::min(i, kChunk - 1u)] += mech * 0.16f * (1.0f + 0.6f * s.nz[c]); // valve back on its seat
            cyl.p = gas;
        }
        // Ignition: the pressure rise hits the block.
        const std::uint32_t toSpark = igniteAt_[c] - s.crank;
        if (toSpark < inc * kChunk && s.phase == Phase::Running && !s.cut) {
            const unsigned k = std::min(kChunk - 1u, toSpark / inc);
            exc[k] += knock * (0.35f + 0.65f * s.load) * (0.75f + 0.55f * s.nz[k]);
        }
        // Suction stroke.
        const std::uint32_t inlet = 1503238553u; // 0.35 of a cycle
        const float scale = 1.0f / 1503238553.0f;
        th = s.crank - intakeAt_[c];
        if (p(pIntake) <= 0.002f || (th >= inlet && 0u - th > inc * kChunk)) continue;
        for (i = 0; i < kChunk; ++i, th += inc)
            if (th < inlet) { const float x = static_cast<float>(th) * scale, w = x * (1.0f - x); suck[i] += w * (0.35f + 5.0f * w); }
    }
    s.crank += inc * kChunk;

    // Pipes, open ends and mufflers.
    const float muffled = clampf(p(pMuffler) - (pi(pWheel) == 3 ? modWheel() : 0.0f), 0.0f, 1.0f);
    const float reflect = 0.97f * p(pReflect) * spec.reflect + 0.03f;
    const float openHz = 1500.0f / (0.6f + 0.4f * size), openCoef = clampf(kTwoPi * openHz * inv, 0.0f, 0.9f);
    const float steep = 1.5f * p(pRasp);
    const float popDecay = exp2Fast(-1.442695f * inv / 0.0028f), dcCoef = kTwoPi * 14.0f * inv;
    const float mufflerHz = 15000.0f * exp2Fast(-5.4f * muffled);
    const float chamberMix = 0.75f * muffled, makeup = 1.0f + 1.3f * muffled;
    float ex[2][kChunk];
    for (unsigned b = 0; b < 2; ++b) {
        Pipe& pipe = s.pipe[b];
        float* own = pipe.join;
        const float* other = s.pipe[b ^ 1u].join;
        const float mix = shared ? (b == 0 ? 0.0f : 1.0f) : spec.cross;
        const float keep = shared && b == 1 ? 0.0f : 1.0f;
        pipe.muffler.set(mufflerHz * (b == 0 ? 1.0f : 1.12f), 1.57f, inv);
        Ramp d = pipe.length;
        float lp = pipe.openLp, end = pipe.end, lead = pipe.lead, pop = pipe.popEnv, plp = pipe.popLp, dc = pipe.dc;
        const float* wave = returned[b];
        for (unsigned i = 0; i < kChunk; ++i) {
            const unsigned at = (s.ring + i) & ringMask_;
            float x = own[at] * keep + other[at] * mix;
            if (b == 0) sum[i] = own[at] + other[at];
            plp += (s.nz[(i * 7u + b) & 15u] - plp) * 0.55f;
            x += pop * (1.0f + 4.6f * plp);
            pop *= popDecay;
            pipe.fwd[at] = x + 0.93f * wave[i]; // closed valves reflect in phase
            // Compression travels faster than rarefaction: strong pulses arrive
            // with a steep front, which is the rasp of an engine under load.
            const float length = d.next();
            lead += (clampf(end * steep, -0.5f, 0.75f) - lead) * 0.25f;
            const float y = length - lead * length;
            const unsigned k = static_cast<unsigned>(y);
            const float f = y - static_cast<float>(k);
            const float a0 = pipe.fwd[(at - k) & ringMask_], a1 = pipe.fwd[(at - k - 1u) & ringMask_];
            end = a0 + (a1 - a0) * f;
            // Long waves turn back at the open end, short ones leave.
            lp += (end - lp) * openCoef;
            pipe.back[at] = -reflect * lp;
            const float out = end - reflect * lp;
            dc += (out - dc) * dcCoef;
            ex[b][i] = out - dc;
        }
        d.value = pipe.length.value + pipe.length.inc * static_cast<float>(kChunk);
        pipe.length = d;
        pipe.openLp = lp; pipe.end = end; pipe.lead = lead; pipe.popEnv = pop < 1.0e-6f ? 0.0f : pop; pipe.popLp = plp; pipe.dc = dc;
        if (muffled > 0.002f) {
            const float cd = (b == 0 ? 0.0021f : 0.0027f) * sr * (0.5f + 0.5f * size);
            float clp = pipe.chamberLp;
            float* y = ex[b];
            pipe.muffler.run(y, kChunk, [&](unsigned i, float m, float) {
                const float c = pipe.chamber.read(cd);
                clp += (c - clp) * 0.35f;
                pipe.chamber.write(m - 0.5f * clp);
                y[i] = (m + chamberMix * c) * makeup;
            });
            pipe.chamberLp = clp;
        }
    }
    for (unsigned i = 0; i < kChunk; ++i) {
        const unsigned at = (s.ring + i) & ringMask_;
        s.pipe[0].join[at] = s.pipe[1].join[at] = 0.0f;
    }
    s.ring = (s.ring + kChunk) & ringMask_;

    // Low end: what the microphone gets from the whole flow, not from the tip.
    if (p(pRumble) > 0.002f) {
        s.sub.set(clampf(firingHz, 34.0f, tuned > 0.0f ? 130.0f : 85.0f), 0.92f, inv);
        const float g = 1.5f * p(pRumble);
        s.sub.run(sum, kChunk, [&](unsigned i, float, float bp) { mid[i] += g * bp; });
    }
    // Airbox: suction pulses and the hiss of the air rushing in.
    if (p(pIntake) > 0.002f) {
        const float hz = spec.airbox * p(pIntTone) / size * (1.0f + 0.35f * s.rpm / (spec.redline * p(pRedline)));
        s.airbox.set(clampf(hz, 40.0f, 6000.0f), 0.59f, inv);
        const float g = p(pIntake) * (0.15f + 1.35f * s.load), h = 1.2f * p(pIntake) * s.load * breath, k = 1.8f * breath;
        float in[kChunk];
        for (unsigned i = 0; i < kChunk; ++i) in[i] = suck[i] * (k * turb[i] - 6.0f);
        s.airbox.run(in, kChunk, [&](unsigned i, float, float bp) { mid[i] += g * bp + h * suck[i] * suck[i] * turb[(i + 5u) & 15u]; });
    }
    // Block, covers and valve gear.
    const float ring = p(pBlock);
    {
        static constexpr float kT60[4] = {0.060f, 0.020f, 0.012f, 0.008f};
        static constexpr float kGain[4] = {1.0f, 0.75f, 0.65f, 0.55f};
        float tune = p(pBlockTune) * doppler / (0.4f + 0.6f * size);
        if (tuned > 0.0f) tune *= exp2Fast(p(pPipeTrack) * (s.glide - 6.7813597f));
        for (unsigned m = 0; m < 4; ++m) s.block.set(m, clampf(spec.mode[m] * tune, 40.0f, 9000.0f), kT60[m] * (0.3f + 1.7f * ring), kGain[m] * (0.25f + ring), inv);
        float k = s.knock;
        for (unsigned i = 0; i < kChunk; ++i) {
            k = k * 0.9f + exc[i];
            exc[i] = k * (0.35f + 1.1f * s.nz[i]);
        }
        s.knock = k < 1.0e-6f ? 0.0f : k;
        s.block.add(exc, mid, kChunk);
        for (unsigned i = 0; i < kChunk; ++i) mid[i] += 0.12f * exc[i];
    }
    // Turbine whistle, relief valve and the hiss of both.
    float side[kChunk] = {};
    bool wide = false;
    if (p(pTurbo) > 0.002f && (s.spool > 0.004f || s.bov > 0.002f)) {
        wide = true;
        const float hz = (1700.0f + 8200.0f * s.spool) / (0.4f + 0.6f * size) * doppler * (1.0f + 0.004f * s.wander); // a big wheel turns slower
        const std::uint32_t w = static_cast<std::uint32_t>(clampf(hz * inv, 0.0f, 0.4f) * kTurn);
        const float a = 0.16f * p(pTurbo) * s.spool * s.spool;
        const float chatter = clampf(2.0f * p(pBlowOff) - 0.6f, 0.0f, 1.0f);
        const float gate = 1.0f - chatter * (s.bovClock > 0.5f ? 1.0f : 0.0f);
        const float b = 1.7f * p(pBlowOff) * p(pTurbo) * s.bov * s.bovSize * gate + 0.25f * a;
        s.hiss.set((900.0f + 4200.0f * s.bov) * doppler, 0.92f, inv);
        s.hiss.run(s.nz, kChunk, [&](unsigned i, float, float bp) {
            s.whistle += w;
            side[i] = a * (sinPhase(s.whistle) + 0.25f * sinPhase(s.whistle * 2u)) + b * bp;
        });
    }
    if (p(pWhine) > 0.002f) { // straight-cut gears or a belt-driven blower
        const std::uint32_t w = static_cast<std::uint32_t>(clampf(shaft * p(pWhRatio) * inv, 0.0f, 0.24f) * kTurn);
        const float a = 0.22f * p(pWhine) * (0.25f + 0.75f * s.load) * clampf(s.rpm / (0.35f * spec.redline), 0.2f, 1.0f);
        for (unsigned i = 0; i < kChunk; ++i) {
            s.whine += w;
            const float x = sinPhase(s.whine);
            mid[i] += a * (x + 0.45f * sinPhase(s.whine * 2u) + 0.25f * x * x * x);
        }
    }
    if (s.phase == Phase::Cranking) {
        const std::uint32_t w = static_cast<std::uint32_t>(clampf(shaft * 118.0f * inv, 0.0f, 0.2f) * kTurn);
        const float a = 0.10f + 0.10f * s.compression;
        for (unsigned i = 0; i < kChunk; ++i) {
            s.starter += w;
            mid[i] += a * (sinPhase(s.starter) + 0.6f * sinPhase(s.starter * 2u) + 0.35f * sinPhase(s.starter * 5u) + 0.35f * s.nz[i]);
        }
    }
    const float gain = 0.5f * spec.gain * (poly() || pi(pPack) == 0 ? 1.0f : (pi(pPack) == 1 ? 0.78f : 0.65f));
    for (unsigned i = 0; i < kChunk; ++i) {
        const float a = s.amp.next() * gain;
        const float m = mid[i], w = wide ? side[i] : 0.0f;
        s.outL[i] = s.panL * a * (3.2f * ex[0][i] + m + 0.7f * w);
        s.outR[i] = s.panR * a * (2.95f * ex[1][i] + m + 1.1f * w);
    }
}

void MotorEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    if (poly()) { renderEngine(voices_[v], l, r, n); return; }
    for (Voice& s : voices_) if (s.alive) renderEngine(s, l, r, n);
}

void MotorEngine::renderEngine(Voice& s, float* l, float* r, unsigned n) {
    // Chunks have their own clock, so events inside them do not depend on how
    // the host slices the block.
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

void MotorEngine::onBus(float* l, float* r, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        const float w = width_.next();
        const float m = 0.5f * (l[i] + r[i]), d = 0.5f * (l[i] - r[i]) * w;
        l[i] = toneL_.lp(m + d);
        r[i] = toneR_.lp(m - d);
    }
    glue_.process(l, r, n, p(pGlue));
    grit_[0].process(l, n);
    grit_[1].process(r, n);
    fly_.process(l, r, n);
}

} // namespace zero
