#include "engines/dubsiren_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
namespace dp = dub_param;

namespace {

struct HornModel {
    unsigned bells;        // how many sound with BELLS = AUTO
    float semis[5];        // intervals above the key
    float bright;          // corner of the bell, 1 = hand-held can
    float attack, release; // seconds of the valve
    float stagger;         // seconds between the first and the last bell
    float hz1, gain1, hz2, gain2; // resonances of the flare
};

// Locomotive chords as cast: 311 370 415 494 622 Hz for the five-chime (a B6
// chord) and 277 330 440 for the three-chime (A major, third in the bass), here
// as semitones above the lowest bell.
constexpr HornModel kHorns[] = {
    {1, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, 1.0f, 0.010f, 0.022f, 0.012f, 1450.0f, 0.9f, 3400.0f, 0.55f},
    {2, {0.0f, 4.0f, 7.0f, 12.0f, 16.0f}, 0.95f, 0.012f, 0.025f, 0.015f, 1200.0f, 0.7f, 2900.0f, 0.5f},
    {4, {0.0f, 0.0f, 0.0f, 0.0f, 7.0f}, 1.1f, 0.008f, 0.022f, 0.020f, 1250.0f, 1.1f, 2700.0f, 0.8f},
    {2, {0.0f, 3.0f, 7.0f, 12.0f, 15.0f}, 0.75f, 0.030f, 0.050f, 0.030f, 700.0f, 0.8f, 2100.0f, 0.4f},
    {3, {0.0f, 3.0f, 8.0f, 12.0f, 15.0f}, 0.8f, 0.045f, 0.070f, 0.060f, 850.0f, 0.7f, 2300.0f, 0.4f},
    {5, {0.0f, 3.0f, 5.0f, 8.0f, 12.0f}, 0.8f, 0.045f, 0.075f, 0.080f, 850.0f, 0.7f, 2300.0f, 0.4f},
    {2, {0.0f, 0.0f, 7.0f, 12.0f, 19.0f}, 0.6f, 0.110f, 0.180f, 0.120f, 260.0f, 0.9f, 900.0f, 0.45f},
    {1, {0.0f, 4.0f, 7.0f, 12.0f, 16.0f}, 1.0f, 0.007f, 0.018f, 0.004f, 1100.0f, 0.7f, 2600.0f, 0.5f},
};

// Trigger patterns, in beats. `hold`: the last blast lasts as long as the key.
// A tap plays the whole pattern; `brake`: a key that was held for more than the
// first blast stops the long ones when it is let go.
struct Step { float on, off, semis; };
struct Pattern { const Step* steps; unsigned count; bool hold, loop, brake; };

constexpr Step kShot[] = {{1.0f, 0.1f, 0}};
constexpr Step kDouble[] = {{0.42f, 0.2f, 0}, {1.4f, 0.1f, 0}};
constexpr Step kRude[] = {{0.26f, 0.24f, 0}, {0.26f, 0.24f, 0}, {0.26f, 0.24f, 0}, {2.0f, 0.1f, 0}};
constexpr Step kRoll[] = {{0.36f, 0.14f, 0}, {0.36f, 0.14f, 0}, {0.17f, 0.08f, 0}, {0.17f, 0.08f, 0}, {0.17f, 0.08f, 0},
                          {0.17f, 0.08f, 0}, {0.08f, 0.045f, 0}, {0.08f, 0.045f, 0}, {0.08f, 0.045f, 0}, {0.08f, 0.045f, 0},
                          {1.5f, 0.1f, 0}};
constexpr Step kCrossing[] = {{2.4f, 0.7f, 0}, {2.4f, 0.7f, 0}, {0.7f, 0.7f, 0}, {3.5f, 0.2f, 0}}; // long long short long
// A traditional tune in 3/4 that every musical car horn knows, key = tonic.
constexpr Step kFiesta[] = {{0.4f, 0.1f, -5}, {0.4f, 0.1f, -5}, {0.4f, 0.1f, -5}, {1.3f, 0.2f, 0}, {0.8f, 0.2f, 4},
                            {0.4f, 0.1f, -5}, {0.4f, 0.1f, -5}, {0.4f, 0.1f, -5}, {1.3f, 0.2f, 0}, {1.3f, 0.7f, 4},
                            {0.8f, 0.2f, 0},  {0.4f, 0.1f, 0},  {0.4f, 0.1f, -1}, {0.4f, 0.1f, -1}, {0.4f, 0.1f, -3},
                            {0.4f, 0.1f, -3}, {1.6f, 0.2f, -5}};
constexpr Step kPulse[] = {{0.25f, 0.25f, 0}};
constexpr Step kSkank[] = {{0.0f, 0.5f, 0}, {0.2f, 0.3f, 0}};
constexpr Step kGallop[] = {{0.18f, 0.07f, 0}, {0.18f, 0.07f, 0}, {0.36f, 0.14f, 0}};
constexpr Step kAnswer[] = {{0.4f, 0.1f, 0}, {0.2f, 0.05f, 0}, {0.2f, 0.05f, 3}, {0.6f, 0.4f, 5},
                            {0.4f, 0.1f, 3}, {0.2f, 0.05f, 0}, {0.2f, 0.05f, -2}, {0.6f, 0.4f, 0}};

template <unsigned N>
constexpr Pattern pattern(const Step (&steps)[N], bool hold, bool loop, bool brake = false) { return {steps, N, hold, loop, brake}; }

constexpr Pattern kPatterns[] = {
    {nullptr, 0, true, false, false}, pattern(kShot, false, false),  pattern(kDouble, true, false), pattern(kRude, true, false),
    pattern(kRoll, true, false),    pattern(kCrossing, true, false, true), pattern(kFiesta, false, false, true), pattern(kPulse, false, true),
    pattern(kSkank, false, true),   pattern(kGallop, false, true), pattern(kAnswer, false, true),
};

constexpr float kHornLevel = 0.40f, kSirenLevel = 0.20f, kSubLevel = 0.30f;
constexpr float kSplitNote = 60.0f;

} // namespace

float DubsirenEngine::bellInterval(Horn horn, unsigned b) {
    return kHorns[static_cast<unsigned>(horn)].semis[b < kMaxBells ? b : kMaxBells - 1u];
}

float DubsirenEngine::shapeValue(Shape shape, float t, float held) {
    switch (shape) {
    case Shape::Square: return t < 0.5f ? 1.0f : 0.0f;
    case Shape::Triangle: return t < 0.5f ? 2.0f * t : 2.0f - 2.0f * t;
    case Shape::RampUp: return t;
    case Shape::RampDown: return 1.0f - t;
    case Shape::Wail: // a capacitor charged slowly and discharged faster
        return t < 0.62f ? (1.0f - exp2Fast(-6.0f * t)) * 1.0823f : 1.0f - (1.0f - exp2Fast(-11.0f * (t - 0.62f))) * 1.0585f;
    case Shape::Zap: return exp2Fast(-8.0f * t);
    case Shape::Rise: return t * t * t;
    case Shape::Stairs: return static_cast<float>(static_cast<int>(t * 4.0f)) * (1.0f / 3.0f);
    case Shape::Random: return held;
    case Shape::Alarm: { // three high-low bursts, then a gap (see gating in controlSiren)
        const float x = t * 8.0f;
        return (static_cast<int>(x) & 1) == 0 ? 1.0f : 0.0f;
    }
    case Shape::Chase: { // fast yelps riding a slow wail
        const float slow = t < 0.5f ? 2.0f * t : 2.0f - 2.0f * t;
        float f = t * 9.0f;
        f -= static_cast<float>(static_cast<int>(f));
        return 0.6f * slow + 0.4f * (f < 0.5f ? 2.0f * f : 2.0f - 2.0f * f);
    }
    }
    return 0.0f;
}

DubsirenEngine::DubsirenEngine() : VaEngineBase("dubsiren", "DUB SIREN", EngineCategory::Simulation, kVoices) {
    info_.tagline = "AIR HORNS AND SIRENS";
    // Order must match enum Param.
    section("SOURCE");
    addEnum(dp::kSource, "SOURCE", {"HORN", "SIREN", "LAYER", "SPLIT"}, 0);
    add(dp::kBalance, "BALANCE", 0.0f, 1.0f, 0.5f);
    addEnum(dp::kPlay, "PLAY", {"POLY", "MONO", "LEGATO"}, 0);
    addExp(dp::kGlide, "GLIDE", 0.001f, 2.0f, 0.001f, "s");
    addEnum(dp::kPattern, "PATTERN",
            {"HOLD", "SHOT", "DOUBLE", "RUDE", "ROLL", "CROSSING", "FIESTA", "PULSE", "SKANK", "GALLOP", "ANSWER"}, 0);
    add(dp::kTempo, "TEMPO", 60.0f, 220.0f, 140.0f, "bpm");
    add(dp::kVelocity, "VELOCITY", 0.0f, 1.0f, 0.6f);
    add(dp::kSub, "SUB", 0.0f, 1.0f, 0.0f);
    section("HORN");
    addEnum(dp::kHorn, "HORN", {"AIR CAN", "TWIN", "DANCEHALL", "TRUCK", "LOCO 3", "LOCO 5", "SHIP", "FANFARE"}, 2);
    addEnum(dp::kBells, "BELLS", {"AUTO", "1", "2", "3", "4"}, 0);
    add(dp::kDetune, "DETUNE", 0.0f, 1.0f, 0.4f);
    add(dp::kPressure, "PRESSURE", 0.0f, 1.0f, 0.55f);
    add(dp::kScoop, "SCOOP", 0.0f, 12.0f, 3.5f, "st");
    add(dp::kBuzz, "BUZZ", 0.0f, 1.0f, 0.35f);
    add(dp::kAir, "AIR", 0.0f, 1.0f, 0.3f);
    add(dp::kBottle, "BOTTLE", 0.0f, 1.0f, 0.25f);
    section("SIREN");
    addEnum(dp::kWave, "WAVE", {"TIMER", "SAW", "CAP", "SINE", "TWIN", "CLASH"}, 0);
    add(dp::kChip, "CHIP", 0.0f, 1.0f, 1.0f);
    add(dp::kInterval, "INTERVAL", 0.0f, 24.0f, 0.15f, "st");
    addEnum(dp::kShape, "SHAPE",
            {"SQUARE", "TRIANGLE", "RAMP UP", "RAMP DOWN", "WAIL", "ZAP", "RISE", "STAIRS", "RANDOM", "ALARM", "CHASE"}, 0);
    addExp(dp::kRate, "RATE", 0.05f, 40.0f, 5.0f, "Hz");
    add(dp::kDepth, "DEPTH", 0.0f, 48.0f, 0.0f, "st");
    add(dp::kCap, "CAP", 0.0f, 1.0f, 0.15f);
    add(dp::kRush, "RUSH", -1.0f, 1.0f, 0.0f);
    section("SIREN OUT");
    addExp(dp::kTone, "TONE", 300.0f, 16000.0f, 6500.0f, "Hz");
    addExp(dp::kDecay, "DECAY", 0.01f, 8.0f, 0.25f, "s");
    add(dp::kDrop, "DROP", -36.0f, 36.0f, 0.0f, "st");
    add(dp::kDrift, "DRIFT", 0.0f, 1.0f, 0.2f);
    section("ECHO");
    add(dp::kSend, "SEND", 0.0f, 1.0f, 0.45f);
    addEnum(dp::kThrow, "THROW", {"ALWAYS", "ON OFF"}, 0);
    addExp(dp::kTime, "TIME", DubEcho::kMinSeconds, DubEcho::kMaxSeconds, 0.32f, "s");
    add(dp::kFeedback, "FEEDBACK", 0.0f, 1.2f, 0.55f);
    addExp(dp::kEchoTone, "ECHO TONE", 500.0f, 10000.0f, 3200.0f, "Hz");
    addExp(dp::kLowCut, "LOW CUT", 30.0f, 1200.0f, 180.0f, "Hz");
    add(dp::kWow, "WOW", 0.0f, 1.0f, 0.3f);
    addEnum(dp::kHeads, "HEADS", {"SINGLE", "DOTTED", "TRIPLET", "FOUR"}, 0);
    section("SPRING");
    add(dp::kSpring, "SPRING", 0.0f, 1.0f, 0.2f);
    add(dp::kSpringSize, "SPR SIZE", 0.0f, 1.0f, 0.5f);
    add(dp::kDrip, "DRIP", 0.0f, 1.0f, 0.6f);
    add(dp::kSpringDecay, "SPR DECAY", 0.0f, 1.0f, 0.5f);
    add(dp::kKick, "KICK", 0.0f, 1.0f, 0.0f);
    section("SYSTEM");
    addExp(dp::kHighPass, "HIGH PASS", 20.0f, 8000.0f, 20.0f, "Hz");
    add(dp::kHpReso, "HP RESO", 0.0f, 1.0f, 0.35f);
    add(dp::kWeight, "WEIGHT", 0.0f, 1.0f, 0.25f);
    add(dp::kDrive, "DRIVE", 0.0f, 1.0f, 0.15f);
    add(dp::kWidth, "WIDTH", 0.0f, 1.0f, 0.6f);
    addEnum(dp::kWheel, "WHEEL", {"ECHO", "RATE", "HIGH PASS", "PITCH", "MAYHEM"}, 0);
    add(dp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "RATE", dp::kRate);
    aliasMacro(22, "ECHO TIME", dp::kTime);
    aliasMacro(23, "FEEDBACK", dp::kFeedback);
    aliasMacro(24, "HIGH PASS", dp::kHighPass);
}

bool DubsirenEngine::onInitialize() {
    for (Voice& v : voices_)
        for (Bell& b : v.bells) b.horn.prepare(sampleRate(), 30.0f);
    echo_.prepare(sampleRate());
    spring_.prepare(sampleRate());
    for (OnePole& f : low_) f.setHz(85.0f, invSampleRate());
    return true;
}

void DubsirenEngine::onReset() {
    if (panic_) { // reset(): the next render repeats exactly. After a mere silence the dice keep rolling.
        rng_.seed(2024);
        chipDrift_ = 0.0f;
        panic_ = false;
    }
    echo_.reset();
    spring_.reset();
    for (float* bus : {hornL_, hornR_, dry_, sendBus_, springIn_, springL_, springR_}) std::fill(bus, bus + kTick, 0.0f);
    for (Ringer& f : flare_) f.reset();
    for (SvfFilter& f : hp_) f.reset();
    for (OnePole& f : low_) f.reset();
    busPos_ = turn_ = 0;
    tail_ = false;
    springOn_ = springFed_ = false;
    springMix_.snap(p(pSpring));
    weight_.snap(p(pWeight));
    drive_.snap(1.0f);
    driveComp_.snap(1.0f);
    width_.snap(p(pWidth));
}

void DubsirenEngine::onParameter(unsigned index) {
    if (index == pPlay) setVoiceMode(static_cast<VoiceMode>(pi(pPlay)));
    if (index == pSource || index == pHorn || index == pBells) setVoiceLimit(limitVoices());
}

unsigned DubsirenEngine::limitVoices() const {
    if (pi(pSource) == 1) return kVoices;
    const unsigned bells = pi(pBells) == 0 ? kHorns[pi(pHorn)].bells : static_cast<unsigned>(pi(pBells));
    return std::min(kVoices, kBellBudget / bells);
}

// --- notes ---------------------------------------------------------------------

void DubsirenEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& voice = voices_[v];
    voice.note = static_cast<float>(note);
    voice.velocity = velocity;
    voice.held = true;
    if (legato && voice.active) return; // same blast, new pitch
    const bool mono = pi(pPlay) != 0;
    if (!voice.active || !mono || p(pGlide) < 0.003f) voice.glided = voice.note;
    if (!voice.active) {
        voice.oscPhase = 0;
        voice.osc2Phase = 0x30000000u;
        voice.subPhase = 0;
        voice.env = voice.subEnv = voice.supply = 0.0f;
        voice.cap = 0.0f;
        voice.lp1 = voice.lp2 = 0.0f;
        voice.started = false;
    }
    voice.active = true;
    voice.thrown = false;
    voice.throwTime = 0.0f;
    voice.done = voice.braked = false;
    voice.step = 0;
    voice.stepTime = 0.0f;
    voice.stepSemis = 0.0f;
    voice.bottle = 1.0f;

    const int source = pi(pSource);
    voice.horn = source == 0 || source == 2 || (source == 3 && voice.note < kSplitNote);
    voice.siren = !voice.horn || source == 2;
    const HornModel& model = kHorns[pi(pHorn)];
    const int asked = pi(pBells);
    voice.bellCount = asked == 0 ? model.bells : static_cast<unsigned>(asked);
    for (unsigned b = 0; b < kMaxBells; ++b) {
        voice.bells[b].luck = rng_.next();
        tuneBell(voice, b);
    }
    voice.chance = rng_.next();

    // Sub: the pitch of the note folded below 80 Hz.
    float hz = noteToHz(voice.note);
    voice.subScale = 1.0f;
    while (hz > 80.0f) { hz *= 0.5f; voice.subScale *= 0.5f; }

    const Pattern& pat = kPatterns[pi(pPattern)];
    voice.gate = false;
    if (pat.steps) {
        voice.stepSemis = pat.steps[0].semis;
        if (pat.steps[0].on > 0.0f) openGate(voice);
    } else {
        openGate(voice);
    }
}

void DubsirenEngine::openGate(Voice& voice) {
    voice.gate = true;
    voice.time = 0.0f;
    voice.phase = 0.0f;
    voice.random = 0.5f + 0.5f * rng_.next();
    if (voice.horn) {
        const float stagger = kHorns[pi(pHorn)].stagger;
        for (unsigned b = 0; b < voice.bellCount; ++b) {
            Bell& bell = voice.bells[b];
            bell.delay = b == 0 ? 0.0f : stagger * (0.5f + 0.5f * rng_.next());
            if (!bell.running) {
                bell.horn.reset();
                bell.horn.seed(rng_.nextU32());
                bell.running = true;
            }
            if (b == 0) bell.horn.strike(blowing(voice)); // the others when the air gets there
        }
    }
    const float kick = p(pKick);
    if (kick > 0.003f) spring_.kick(kick * (0.35f + 0.65f * voice.velocity));
}

void DubsirenEngine::voiceRelease(unsigned v) {
    Voice& voice = voices_[v];
    if (!voice.active || !voice.held) return;
    voice.held = false;
    voice.braked = voice.step > 0;
    if (pi(pThrow) == 1 && !voice.thrown) {
        // The engineer opens the send on the last word: from here on the sound
        // goes to the tape only, long enough to fill a good part of a repeat.
        voice.thrown = true;
        voice.throwTime = clampf(0.45f * p(pTime), 0.09f, 0.4f);
    }
}

void DubsirenEngine::voiceKill(unsigned v) {
    Voice& voice = voices_[v];
    voice.active = voice.held = voice.gate = voice.started = false;
    voice.env = voice.subEnv = voice.supply = voice.wobble = 0.0f;
    for (Bell& b : voice.bells) { b.running = false; b.horn.reset(); }
    voice.amp.snap(0.0f);
    voice.sub.snap(0.0f);
    voice.dry.snap(0.0f);
    voice.send.snap(0.0f);
    panic_ = true; // only reset() kills voices
}

// --- control ---------------------------------------------------------------------

void DubsirenEngine::onControl() {
    const float wheel = modWheel();
    wheelEcho_ = wheelPitch_ = 0.0f;
    wheelRate_ = 1.0f;
    float highPass = p(pHighPass);
    switch (static_cast<Wheel>(pi(pWheel))) {
    case Wheel::Echo: wheelEcho_ = wheel; break;
    case Wheel::Rate: wheelRate_ = exp2Fast(3.0f * wheel); break;
    case Wheel::HighPass: highPass *= exp2Fast(7.0f * wheel); break;
    case Wheel::Pitch: wheelPitch_ = 12.0f * wheel; break;
    case Wheel::Mayhem:
        wheelEcho_ = wheel;
        wheelRate_ = exp2Fast(2.5f * wheel);
        highPass *= exp2Fast(3.0f * wheel);
        break;
    }
    chipDrift_ += (rng_.next() - chipDrift_) * 0.0015f;
    turn_ = (turn_ + 1u) & 31u;
    if (p(pTone) != tonedHz_) {
        tonedHz_ = p(pTone);
        toneCoef_ = 1.0f - exp2Fast(-9.0647203f * std::min(tonedHz_ * invSampleRate(), 0.45f));
    }
    decayCoef_ = exp2Fast(-9.965784f * tickSeconds() / p(pDecay)); // -60 dB

    const float feedback = p(pFeedback);
    echoSet_.feedback = feedback + wheelEcho_ * std::max(0.0f, 1.13f - feedback);
    echoSet_.seconds = p(pTime);
    echoSet_.toneHz = p(pEchoTone);
    echoSet_.lowCutHz = p(pLowCut);
    echoSet_.wow = p(pWow);
    echoSet_.width = p(pWidth);
    echoSet_.heads = static_cast<DubEcho::Heads>(pi(pHeads));
    echo_.control(echoSet_, kTick);

    springFed_ = p(pSpring) > 0.003f; // a closed return is not worth its CPU
    springOn_ = springFed_ || !spring_.silent();
    if (springOn_) spring_.set(p(pSpringSize), p(pDrip), p(pSpringDecay));
    springMix_.to(springFed_ ? 1.1f * p(pSpring) : 0.0f, kInvTick);
    tail_ = !echo_.silent() || (springOn_ && !spring_.silent());

    if (pi(pHorn) != flareModel_) {
        flareModel_ = pi(pHorn);
        const HornModel& model = kHorns[flareModel_];
        flare_[0].setBand(model.hz1, 0.55f * model.hz1, model.gain1, invSampleRate());
        flare_[1].setBand(model.hz2, 0.45f * model.hz2, model.gain2, invSampleRate());
    }

    const bool sweep = highPass > 21.0f;
    if (!sweep && highPassMix_.value <= 0.0f) for (SvfFilter& f : hp_) f.reset();
    if (sweep || highPassMix_.value > 0.0f)
        for (SvfFilter& f : hp_) f.set(clampf(highPass, 20.0f, 9000.0f), 0.85f * p(pHpReso), invSampleRate(), kInvTick);
    highPassMix_.to(sweep ? 1.0f : 0.0f, kInvTick);
    weight_.to(2.2f * p(pWeight), kInvTick);
    const float d = p(pDrive);
    drive_.to(1.0f + 7.0f * d * d + 1.5f * d, kInvTick);
    driveComp_.to(1.0f / (1.0f + 1.7f * d), kInvTick);
    width_.to(p(pWidth), kInvTick);
    setOutputGain(1.25f * p(pVolume));
}

void DubsirenEngine::runPattern(Voice& voice, float dt) {
    const Pattern& pat = kPatterns[pi(pPattern)];
    const bool alive = voice.held || voice.throwTime > 0.0f;
    if (voice.throwTime > 0.0f) voice.throwTime -= dt;
    if (!pat.steps) {
        if (!alive) voice.gate = false;
        return;
    }
    if (voice.done) { voice.gate = false; return; }
    if (voice.step >= pat.count) voice.step = pat.count - 1u; // the pattern was changed under a held key
    voice.stepTime += dt * p(pTempo) * (1.0f / 60.0f);
    const Step& s = pat.steps[voice.step];
    const bool last = voice.step + 1u == pat.count;
    if (voice.stepTime < s.on) return;
    if (last && pat.hold && alive) return;
    voice.gate = false;
    if (voice.stepTime < s.on + s.off) return;
    voice.stepTime = std::min(voice.stepTime - s.on - s.off, 0.05f);
    if (pat.brake && voice.braked) { voice.done = true; return; }
    if (!last) ++voice.step;
    else if (pat.loop && alive) voice.step = 0;
    else { voice.done = true; return; }
    voice.stepSemis = pat.steps[voice.step].semis;
    if (pat.steps[voice.step].on > 0.0f) openGate(voice);
}

float DubsirenEngine::controlSiren(Voice& voice, float dt) {
    voice.time += dt;
    const float rush = clampf(1.2f * p(pRush) * voice.time, -3.0f, 3.0f);
    voice.phase += p(pRate) * wheelRate_ * dt * (rush != 0.0f ? exp2Fast(rush) : 1.0f);
    if (voice.phase >= 1.0f) {
        voice.phase -= static_cast<float>(static_cast<int>(voice.phase));
        voice.random = 0.5f + 0.5f * rng_.next();
    }
    const Shape shape = static_cast<Shape>(pi(pShape));
    const float m = shapeValue(shape, voice.phase, voice.random);
    // The control voltage charges a capacitor: square steps become swoops.
    const float c = p(pCap);
    const float tau = 0.22f * c * c;
    if (voice.time <= dt) voice.cap = m; // charged before the note starts
    voice.cap += (m - voice.cap) * (tau > dt ? dt / tau : 1.0f);

    const bool speak = voice.gate && !(shape == Shape::Alarm && voice.phase > 0.72f);
    if (speak) voice.env += (1.0f - voice.env) * clampf(dt * (1.0f / 0.0012f), 0.0f, 1.0f);
    else voice.env *= voice.gate ? 0.9f : decayCoef_;
    return voice.cap * (p(pDepth) + 12.0f * pressure() * (p(pDepth) > 0.01f ? 1.0f : 0.0f));
}

void DubsirenEngine::tuneBell(Voice& voice, unsigned b) {
    // Bells are never tuned alike: a fixed pattern plus a little luck. The
    // first one keeps the key's pitch.
    static constexpr float kOff[kMaxBells] = {0.0f, 0.23f, -0.27f, 0.41f, -0.13f};
    Bell& bell = voice.bells[b];
    const float semis = kHorns[pi(pHorn)].semis[b] + (b == 0 ? 0.0f : p(pDetune) * (kOff[b] + 0.08f * bell.luck));
    bell.ratio = semisToRatio(semis);
    bell.gain = exp2Fast(-0.028f * (std::min(voice.note + semis, 76.0f) - 64.0f)); // small bells radiate better: level them
}

// Pressure at the hose for this note.
float DubsirenEngine::blowing(const Voice& voice) const {
    const float effort = 1.0f - p(pVelocity) * (1.0f - voice.velocity);
    return 0.68f + 0.95f * p(pPressure) * (0.2f + 0.8f * effort);
}

void DubsirenEngine::controlHorn(Voice& voice, float semis) {
    const float dt = tickSeconds();
    const HornModel& model = kHorns[pi(pHorn)];
    const float nominal = blowing(voice);
    if (nominal != voice.nominal || turn_ == 0) {
        voice.nominal = nominal;
        const float mix = pi(pSource) == 2 ? 0.85f * std::min(1.0f, 2.0f - 2.0f * p(pBalance)) : 1.0f;
        voice.hornGain = kHornLevel * mix * (1.0f - 0.45f * p(pVelocity) * (1.0f - voice.velocity)) /
                         (nominal * std::sqrt(static_cast<float>(voice.bellCount)));
    }

    // The bottle cools and empties; the last third comes in gasps.
    const float drain = p(pBottle);
    if (voice.gate && drain > 0.0f) {
        const float floor = 1.0f - 0.6f * drain;
        voice.bottle += (floor - voice.bottle) * dt / (0.7f + 5.0f * (1.0f - drain));
    }
    voice.wobble += (rng_.next() - voice.wobble) * 0.02f;
    const float gasp = 1.0f + voice.wobble * (0.25f + 9.0f * drain * (1.0f - voice.bottle));
    const float want = voice.gate ? (nominal + 0.35f * pressure()) * voice.bottle * clampf(gasp, 0.3f, 1.4f) : 0.0f;
    voice.supply += (want - voice.supply) * clampf(dt / (voice.gate ? model.attack : model.release), 0.0f, 1.0f);

    HornTone tone;
    tone.bright = model.bright;
    tone.buzz = 0.9f * p(pBuzz) * p(pBuzz) + 0.03f * p(pBuzz);
    tone.air = 0.01f + 0.7f * p(pAir) * p(pAir);
    tone.scoop = p(pScoop);
    const float hz = noteToHz(semis);
    if (turn_ < kMaxBells) tuneBell(voice, turn_);
    for (unsigned b = 0; b < kMaxBells; ++b) {
        Bell& bell = voice.bells[b];
        if (!bell.running) continue;
        if (voice.gate && bell.delay > 0.0f && bell.delay <= dt) bell.horn.strike(nominal);
        bell.delay -= dt;
        const float supply = bell.delay > 0.0f ? 0.0f : voice.supply;
        bell.horn.control(hz * bell.ratio, supply, nominal, tone, kInvTick);
        if (!voice.gate && voice.supply < 0.02f && bell.horn.silent()) bell.running = false;
    }
}

void DubsirenEngine::voiceControl(unsigned v) {
    Voice& voice = voices_[v];
    if (!voice.active) return; // the slot that stands for the echo tail
    const float dt = tickSeconds();
    runPattern(voice, dt);

    const float glide = p(pGlide);
    if (glide > 0.003f && voice.glided != voice.note) voice.glided += (voice.note - voice.glided) * clampf(dt * 3.0f / glide, 0.0f, 1.0f);
    else voice.glided = voice.note;

    const float wander = p(pDrift) * (0.35f * voice.chance + 1.5f * chipDrift_);
    float semis = voice.glided + voice.stepSemis + bend() + wheelPitch_ + 0.12f * wander;
    const float mod = controlSiren(voice, dt);
    const float depth = p(pDepth);
    if (voice.horn) controlHorn(voice, semis + mod);

    voice.subEnv += ((voice.gate ? 1.0f : 0.0f) - voice.subEnv) * clampf(dt / (voice.gate ? 0.006f : 0.05f), 0.0f, 1.0f);
    const bool subOn = p(pSub) > 0.003f;
    const float level = 1.0f - p(pVelocity) * 0.75f * (1.0f - voice.velocity);
    float amp = 0.0f, low = 0.5f; // low = share of the cycle, which is what blepPulse() wants
    if (voice.siren || subOn) {
        semis += mod + 0.6f * wander;
        if (!voice.gate) semis += p(pDrop) * (1.0f - voice.env);
        const float hz = clampf(noteToHz(semis), 6.0f, std::min(9000.0f, 0.22f * sampleRate()));
        const std::uint32_t inc = hzToInc(hz, invSampleRate());
        const int wave = pi(pWave);
        const std::uint32_t inc2 = wave >= 4 ? hzToInc(hz * semisToRatio(p(pInterval)), invSampleRate()) : inc;
        const std::uint32_t subInc = static_cast<std::uint32_t>(static_cast<float>(inc) * voice.subScale);
        if (!voice.started) { voice.inc = inc; voice.inc2 = inc2; voice.subInc = subInc; }
        auto slope = [](std::uint32_t to, std::uint32_t from) { return static_cast<std::int32_t>(to - from) / static_cast<std::int32_t>(kTick); };
        voice.dInc = slope(inc, voice.inc);
        voice.dInc2 = slope(inc2, voice.inc2);
        voice.dSubInc = slope(subInc, voice.subInc);
        voice.rinc = 1.0f / static_cast<float>(inc);
        voice.rinc2 = wave >= 4 ? 1.0f / static_cast<float>(inc2) : voice.rinc;
        // Timer chip: the control voltage stretches only the high part of the
        // cycle, the low part is a fixed discharge: a share of ratio / 2, thin at
        // the bottom of a sweep and fat at the top.
        const float chip = p(pChip);
        if (wave != 1 && wave != 2 && wave != 3 && chip > 0.0f)
            low = clampf(lerp(0.5f, 0.5f * semisToRatio(mod - 0.5f * depth), chip), 0.05f, 0.95f);
        const float mix = pi(pSource) == 2 ? 0.85f * std::min(1.0f, 2.0f * p(pBalance)) : 1.0f;
        if (voice.siren) amp = voice.env * level * mix * kSirenLevel;
    }
    const float sub = subOn ? p(pSub) * level * kSubLevel * (voice.siren && !voice.horn ? voice.env : voice.subEnv) : 0.0f;

    const bool always = pi(pThrow) == 0;
    const float dry = voice.thrown ? 0.0f : 1.0f;
    const float send = always || voice.thrown ? 1.0f : wheelEcho_;
    if (!voice.started) {
        voice.width = pulseWidth(low);
        voice.tone.snap(toneCoef_);
        voice.dry.snap(dry);
        voice.send.snap(send);
        voice.amp.snap(0.0f);
        voice.sub.snap(0.0f);
        voice.started = true;
    }
    voice.dWidth = static_cast<std::int32_t>(pulseWidth(low) - voice.width) / static_cast<std::int32_t>(kTick);
    voice.tone.to(toneCoef_, kInvTick);
    voice.amp.to(amp > 2.0e-5f ? amp : 0.0f, kInvTick);
    voice.sub.to(sub > 2.0e-5f ? sub : 0.0f, kInvTick);
    // About 6 ms between the two channels of the mixer.
    voice.dry.to(voice.dry.value + (dry - voice.dry.value) * 0.08f, kInvTick);
    voice.send.to(voice.send.value + (send - voice.send.value) * 0.08f, kInvTick);

    if (!voice.gate && !voice.held && voice.throwTime <= 0.0f && (!kPatterns[pi(pPattern)].steps || voice.done)) {
        bool sounding = voice.amp.value > 1.0e-5f || voice.sub.value > 1.0e-5f;
        if (voice.horn)
            for (const Bell& b : voice.bells) sounding = sounding || b.running;
        if (!sounding) voice.active = false;
    }
}

// --- audio -------------------------------------------------------------------------

void DubsirenEngine::voiceRender(unsigned v, float* /*l*/, float* /*r*/, unsigned n) {
    Voice& voice = voices_[v];
    if (!voice.active) return;
    float mono[kTick] = {};

    if (voice.horn) {
        const float spread = 0.8f * p(pWidth);
        float side[kTick] = {};
        for (unsigned b = 0; b < kMaxBells; ++b) {
            Bell& bell = voice.bells[b];
            if (!bell.running) continue;
            float x[kTick] = {};
            bell.horn.render(x, n, voice.hornGain * bell.gain);
            static constexpr float kPan[kMaxBells] = {0.0f, 0.9f, -0.9f, -0.45f, 0.45f};
            const float pan = voice.bellCount == 1 ? 0.0f : (voice.bellCount == 2 && b == 0 ? -0.9f : kPan[b]) * spread;
            for (unsigned i = 0; i < n; ++i) {
                mono[i] += x[i];
                side[i] += pan * x[i];
            }
        }
        const Ramp dry = voice.dry;
        float d = dry.value;
        for (unsigned i = 0; i < n; ++i) {
            d += dry.inc;
            hornL_[i] += mono[i] * d;
            hornR_[i] += side[i] * d;
        }
        Ramp send = voice.send;
        for (unsigned i = 0; i < n; ++i) { sendBus_[i] += mono[i] * send.next(); mono[i] = 0.0f; }
    }

    if (voice.siren && (voice.amp.value > 0.0f || voice.amp.inc != 0.0f)) {
        PhaseInc f, g;
        f.rinc = voice.rinc;
        g.rinc = voice.rinc2;
        std::uint32_t a = voice.oscPhase, b = voice.osc2Phase;
        f.inc = voice.inc;
        g.inc = voice.inc2;
        const int wave = pi(pWave);
        std::uint32_t w = voice.width;
        const std::uint32_t dw = static_cast<std::uint32_t>(voice.dWidth);
        float lp1 = voice.lp1, lp2 = voice.lp2, c = voice.tone.value, amp = voice.amp.value;
        for (unsigned i = 0; i < n; ++i) {
            f.inc += static_cast<std::uint32_t>(voice.dInc);
            g.inc += static_cast<std::uint32_t>(voice.dInc2);
            w += dw;
            c += voice.tone.inc;
            amp += voice.amp.inc;
            float x;
            switch (wave) {
            case 0: x = blepPulse(a, w, f); break;
            case 1: x = 1.3f * blepSaw(a, f); break;
            case 2: { // the capacitor itself: a triangle of charging curves
                const float t = triangle(a);
                x = 1.6f * t * (1.3f - 0.3f * (t < 0.0f ? -t : t));
                break;
            }
            case 3: x = 1.35f * sinPhase(a); break;
            case 4: x = 0.62f * (blepPulse(a, w, f) + blepPulse(b, 0x80000000u, g)); break;
            default: x = blepPulse(a, w, f) * blepPulse(b, 0x80000000u, g); break; // exclusive-or gate
            }
            a += f.inc;
            b += g.inc;
            lp1 += (x - lp1) * c;
            lp2 += (lp1 - lp2) * c;
            mono[i] += lp2 * amp;
        }
        voice.oscPhase = a;
        voice.osc2Phase = b;
        voice.inc = f.inc;
        voice.inc2 = g.inc;
        voice.width = w;
        voice.tone.value = c;
        voice.amp.value = amp;
        voice.lp1 = lp1;
        voice.lp2 = lp2;
    } else {
        voice.inc += static_cast<std::uint32_t>(voice.dInc * static_cast<std::int32_t>(n));
        voice.inc2 += static_cast<std::uint32_t>(voice.dInc2 * static_cast<std::int32_t>(n));
        voice.width += static_cast<std::uint32_t>(voice.dWidth * static_cast<std::int32_t>(n));
        voice.tone.value += voice.tone.inc * static_cast<float>(n);
    }
    if (voice.sub.value > 0.0f || voice.sub.inc != 0.0f) {
        for (unsigned i = 0; i < n; ++i) {
            voice.subInc += static_cast<std::uint32_t>(voice.dSubInc);
            mono[i] += voice.sub.next() * sinPhase(voice.subPhase);
            voice.subPhase += voice.subInc;
        }
    } else {
        voice.subInc += static_cast<std::uint32_t>(voice.dSubInc * static_cast<std::int32_t>(n));
    }
    float d = voice.dry.value, s = voice.send.value;
    for (unsigned i = 0; i < n; ++i) {
        d += voice.dry.inc;
        s += voice.send.inc;
        dry_[i] += mono[i] * d;
        sendBus_[i] += mono[i] * s;
    }
    voice.dry.value = d;
    voice.send.value = s;
}

void DubsirenEngine::onBus(float* l, float* r, unsigned n) {
    float send[kTick] = {}, echoL[kTick] = {}, echoR[kTick] = {};
    const float amount = 1.6f * (p(pSend) + wheelEcho_ * (1.0f - p(pSend)));
    for (unsigned i = 0; i < n; ++i) {
        // Flare of the bells, then the diaphragm clips against the air.
        const float h = hornL_[i];
        const float horn = satCubic(h + flare_[0].process(h) + flare_[1].process(h));
        const float centre = horn + dry_[i];
        l[i] = centre + hornR_[i];
        r[i] = centre - hornR_[i];
        send[i] = amount * sendBus_[i];
        springIn_[busPos_ + i] = springFed_ ? sendBus_[i] : 0.0f;
        hornL_[i] = hornR_[i] = dry_[i] = sendBus_[i] = 0.0f;
    }
    if (amount > 0.002f || !echo_.silent()) {
        echo_.process(send, echoL, echoR, n);
        for (unsigned i = 0; i < n; ++i) {
            l[i] += echoL[i];
            r[i] += echoR[i];
            if (springFed_) springIn_[busPos_ + i] += 0.4f * (echoL[i] + echoR[i]);
        }
    }
    if (springOn_)
        for (unsigned i = 0; i < n; ++i) {
            const float m = springMix_.next();
            l[i] += springL_[busPos_ + i] * m;
            r[i] += springR_[busPos_ + i] * m;
        }
    busPos_ += n;
    if (busPos_ >= kTick) { // the tank works on whole blocks, one block late
        busPos_ = 0;
        if (springOn_) spring_.process(springIn_, springL_, springR_);
    }
    // Sound system: high-pass sweep, bass bins, amplifier.
    const bool sweep = highPassMix_.value > 0.0f || highPassMix_.inc > 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        const float w = weight_.next(), g = drive_.next(), c = driveComp_.next();
        float x = l[i], y = r[i];
        if (sweep) {
            const float m = highPassMix_.next();
            x += (hp_[0].process(x, SvfMode::Hp) - x) * m;
            y += (hp_[1].process(y, SvfMode::Hp) - y) * m;
        }
        x += w * low_[0].lp(x);
        y += w * low_[1].lp(y);
        l[i] = satCubic(x * g) * c;
        r[i] = satCubic(y * g) * c;
    }
}

} // namespace zero
