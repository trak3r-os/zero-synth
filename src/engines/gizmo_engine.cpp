#include "engines/gizmo_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
namespace gp = gizmo_param;

namespace {

constexpr float kToneLevel = 0.30f;
constexpr int kKitBase = 36; // C2 = first gadget of the kit

constexpr const char* kNames[] = {
    "KIT",   "ROBOT", "DROID", "COIN",  "JUMP",      "LASER", "EXPLODE",  "POWER UP", "GAME OVER", "KEYPAD", "DIAL TONE",
    "OLD PHONE", "RINGER", "BUSY", "NO SERVICE", "MODEM", "FAX", "WAIL", "YELP", "HI-LO", "GEIGER", "SONAR",
    "SHORTWAVE", "MORSE", "THEREMIN", "SAUCER", "STEPPER", "PRINTER", "BENT", "ALARM", "COMPUTER", "HEART"};
static_assert(sizeof(kNames) / sizeof(kNames[0]) == static_cast<unsigned>(GizmoEngine::Gadget::Count), "one name per gadget");

// Brings all gadgets to about the same loudness, same order as kNames.
constexpr float kTrim[] = {
    1.0f,  0.9f, 0.9f, 1.5f, 1.4f, 1.7f, 0.8f,  1.15f, 1.1f, 0.85f, 0.85f, // KIT .. DIAL TONE
    0.35f, 1.1f, 0.85f, 0.75f, 0.8f, 0.7f, 0.9f, 0.9f, 1.15f, 0.85f, 0.6f, // OLD PHONE .. SONAR
    0.9f,  0.9f, 0.9f, 0.9f, 0.9f, 0.9f, 1.0f,  1.5f, 1.4f, 0.9f};         // SHORTWAVE .. HEART
static_assert(sizeof(kTrim) / sizeof(kTrim[0]) == static_cast<unsigned>(GizmoEngine::Gadget::Count), "one level per gadget");

// Dual-tone telephone keypad: 1 2 3 4 5 6 7 8 9 * 0 # on C C# D ... B.
constexpr float kRow[12] = {697, 697, 697, 770, 770, 770, 852, 852, 852, 941, 941, 941};
constexpr float kColumn[12] = {1209, 1336, 1477, 1209, 1336, 1477, 1209, 1336, 1477, 1209, 1336, 1477};

constexpr std::int8_t kScales[][8] = { // last entry = number of degrees
    {0, 2, 3, 5, 7, 10, 0, 6},  // blues-ish minor hexatonic: the default, nothing clashes
    {0, 2, 4, 5, 7, 9, 11, 7},  // major
    {0, 2, 3, 5, 7, 8, 10, 7},  // minor
    {0, 3, 5, 7, 10, 0, 0, 5},  // minor pentatonic
    {0, 4, 7, 0, 0, 0, 0, 3},   // major chord
    {0, 2, 4, 6, 8, 10, 0, 6},  // whole tone: old science fiction
};

// Morse, one byte per sign: a leading 1, then 0 = dot, 1 = dash.
constexpr std::uint8_t kLetters[26] = {0x05, 0x18, 0x1A, 0x0C, 0x02, 0x12, 0x0E, 0x10, 0x04, 0x17, 0x0D, 0x14, 0x07,
                                       0x06, 0x0F, 0x16, 0x1D, 0x0A, 0x08, 0x03, 0x09, 0x11, 0x0B, 0x19, 0x1B, 0x1C};
constexpr std::uint8_t kDigits[10] = {0x3F, 0x2F, 0x27, 0x23, 0x21, 0x20, 0x30, 0x38, 0x3C, 0x3E};
constexpr const char* kMessages[] = {"SOS ", "CQ CQ CQ DE Z3R0 K ", "HELLO WORLD ", "THE QUICK BROWN FOX "};

float smooth(float u) { return u * u * (3.0f - 2.0f * u); }
float hump(float u, float in, float out) { // trapezoid envelope, edges as fractions
    return std::min(1.0f, std::min(u / in, (1.0f - u) / out));
}
float sine(float turns) { // any positive phase
    turns -= static_cast<float>(static_cast<int>(turns));
    return sinTurnsBipolar(turns > 0.5f ? turns - 1.0f : turns);
}
float fall(float x) { return exp2Fast(-1.4427f * x); } // e^-x

} // namespace

const char* const* GizmoEngine::gadgetNames() { return kNames; }

GizmoEngine::GizmoEngine() : VaEngineBase("gizmo", "GIZMO", EngineCategory::Simulation, kVoices) {
    info_.tagline = "EVERYTHING THAT BEEPS";
    // Order must match enum Param.
    section("GADGET");
    addEnum(gp::kGadget, "GADGET", std::vector<std::string>(kNames, kNames + static_cast<unsigned>(Gadget::Count)), 1);
    addEnum(gp::kPlay, "PLAY", {"HOLD", "ONCE", "SHOT"}, 0);
    std::vector<std::string> phrases{"NEW"};
    for (int i = 1; i <= 32; ++i) phrases.push_back(std::to_string(i));
    addEnum(gp::kPhrase, "PHRASE", std::move(phrases), 0);
    addExp(gp::kSpeed, "SPEED", 0.2f, 5.0f, 1.0f, "x");
    add(gp::kComplex, "COMPLEX", 0.0f, 1.0f, 0.5f);
    add(gp::kChaos, "CHAOS", 0.0f, 1.0f, 0.25f);
    addExp(gp::kLength, "LENGTH", 0.05f, 10.0f, 1.0f, "s");
    addEnum(gp::kTuning, "TUNING", {"KEY", "REAL"}, 0);
    section("PITCH");
    add(gp::kTune, "TUNE", -24.0f, 24.0f, 0.0f, "st");
    addExp(gp::kGlide, "GLIDE", 0.001f, 2.0f, 0.001f, "s");
    add(gp::kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);
    addExp(gp::kVibRate, "VIB RATE", 0.5f, 30.0f, 6.0f, "Hz");
    addEnum(gp::kScale, "SCALE", {"HEXA", "MAJOR", "MINOR", "PENTA", "CHORD", "WHOLE"}, 0);
    add(gp::kDouble, "DOUBLE", 0.0f, 1.0f, 0.0f);
    add(gp::kInterval, "INTERVAL", -24.0f, 24.0f, 12.0f, "st");
    add(gp::kRange, "RANGE", 0.0f, 2.0f, 1.0f, "x");
    section("TONE");
    addEnum(gp::kWave, "WAVE", {"AUTO", "SINE", "TRIANGLE", "SQUARE", "PULSE", "SAW"}, 0);
    addExp(gp::kColor, "COLOR", 300.0f, 18000.0f, 14000.0f, "Hz");
    addExp(gp::kAttack, "ATTACK", 0.001f, 3.0f, 0.001f, "s");
    addExp(gp::kRelease, "RELEASE", 0.005f, 5.0f, 0.03f, "s");
    add(gp::kVelocity, "VELOCITY", 0.0f, 1.0f, 0.5f);
    add(gp::kNoise, "NOISE", 0.0f, 2.0f, 1.0f, "x");
    section("CIRCUIT");
    add(gp::kGlitch, "GLITCH", 0.0f, 1.0f, 0.0f);
    add(gp::kBattery, "BATTERY", 0.0f, 1.0f, 1.0f);
    add(gp::kRing, "RING", 0.0f, 1.0f, 0.0f);
    addExp(gp::kRingHz, "RING HZ", 5.0f, 5000.0f, 90.0f, "Hz");
    add(gp::kBits, "BITS", 1.0f, 12.0f, 12.0f, "bit");
    addExp(gp::kCrush, "CRUSH", 500.0f, 44000.0f, 44000.0f, "Hz");
    section("SPEAKER");
    add(gp::kSpeaker, "SPEAKER", 0.0f, 1.0f, 0.75f);
    add(gp::kHonk, "HONK", 0.0f, 1.0f, 0.25f);
    add(gp::kDrive, "DRIVE", 0.0f, 1.0f, 0.1f);
    add(gp::kWidth, "WIDTH", 0.0f, 1.0f, 0.4f);
    addEnum(gp::kWheel, "WHEEL", {"EXCITE", "PITCH", "GLITCH", "SPEAKER"}, 0);
    add(gp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "SPEED", gp::kSpeed);
    aliasMacro(22, "COMPLEX", gp::kComplex);
    aliasMacro(23, "CHAOS", gp::kChaos);
    aliasMacro(24, "SPEAKER", gp::kSpeaker);
}

bool GizmoEngine::onInitialize() { return true; }

void GizmoEngine::onReset() {
    if (panic_) {
        rng_.seed(4711);
        lastPitch_ = 60.0f;
        panic_ = false;
    }
    lfoPhase_ = 0.0f;
    brownOut_ = brownTarget_ = 1.0f;
    ringPhase_ = crushPhase_ = 0;
    heldL_ = heldR_ = 0.0f;
    for (unsigned c = 0; c < 2; ++c) { boxHp_[c].reset(); boxLp_[c].reset(); boxPeak_[c].reset(); }
    ringMix_.snap(p(pRing));
    drive_.snap(1.0f);
    honk_.snap(0.0f);
}

// --- voices ------------------------------------------------------------------------

void GizmoEngine::voiceStart(unsigned v, int note, float velocity, bool /*legato*/) {
    Voice& voice = voices_[v];
    const bool wasActive = voice.active;
    voice.active = voice.held = true;
    voice.finished = false;
    voice.fresh = true;
    voice.velocity = velocity;
    voice.note = static_cast<float>(note);
    voice.gadget = static_cast<Gadget>(pi(pGadget));
    voice.keyed = pi(pTuning) == 0;
    if (voice.gadget == Gadget::Kit) {
        const int count = static_cast<int>(Gadget::Count) - 1;
        voice.gadget = static_cast<Gadget>(1 + (((note - kKitBase) % count) + count) % count);
        if (voice.gadget != Gadget::Keypad) voice.note = 60.0f;
    }
    voice.glided = p(pGlide) > 0.003f ? lastPitch_ : voice.note;
    lastPitch_ = voice.note;
    const int phrase = pi(pPhrase);
    voice.rng.seed(phrase == 0 ? rng_.nextU32() : static_cast<std::uint32_t>(phrase * 131 + note));
    for (int i = 0; i < 3; ++i) voice.rng.nextU32();
    voice.air.seed(voice.rng.nextU32());
    voice.pan = p(pWidth) * rng_.next();
    voice.clock = 0.0f;
    voice.release = -1.0f;
    voice.left = 0.0f;
    voice.len = 1.0f;
    voice.step = voice.count = voice.kind = voice.aux = 0;
    voice.bits = 0;
    voice.a = voice.b = voice.c = voice.d = voice.e = 0.0f;
    voice.glitch = 0.0f;
    voice.glitchKind = 0;
    if (!wasActive) {
        voice.envLevel = 0.0f;
        voice.env.snap(0.0f);
        voice.noise.snap(0.0f);
        voice.ring.snap(0.0f);
        voice.hiss.snap(0.0f);
        voice.noiseLp = voice.held01 = voice.tone = 0.0f;
        voice.noisePhase = 0;
        for (Tone* t : {&voice.toneA, &voice.toneB, &voice.toneC}) { *t = Tone{}; }
    }
    for (Ringer& r : voice.res) { if (!wasActive) r.reset(); r.g = 0.0f; }
}

void GizmoEngine::voiceRelease(unsigned v) {
    voices_[v].held = false;
}

void GizmoEngine::voiceKill(unsigned v) {
    Voice& voice = voices_[v];
    voice.active = voice.held = false;
    voice.envLevel = 0.0f;
    voice.env.snap(0.0f);
    panic_ = true;
}

// --- control -----------------------------------------------------------------------

void GizmoEngine::onControl() {
    const float dt = tickSeconds();
    const float wheel = modWheel();
    speed_ = p(pSpeed);
    chaos_ = p(pChaos);
    bendSemis_ = bend() + p(pTune);
    float speaker = p(pSpeaker), glitch = p(pGlitch);
    switch (pi(pWheel)) {
    case 0: speed_ *= exp2Fast(1.6f * wheel); chaos_ = std::min(1.0f, chaos_ + 0.6f * wheel); break;
    case 1: bendSemis_ += 12.0f * wheel; break;
    case 2: glitch = std::min(1.0f, glitch + wheel); break;
    default: speaker *= 1.0f - wheel; break;
    }
    glitch_ = glitch;

    lfoPhase_ += p(pVibRate) * dt;
    lfoPhase_ -= static_cast<float>(static_cast<int>(lfoPhase_));
    vibrato_ = sine(lfoPhase_) * (1.5f * p(pVibrato) * p(pVibrato) + 0.6f * pressure());

    // A tired battery: slower, lower, and the supply collapses now and then.
    const float tired = 1.0f - p(pBattery);
    sag_ = 0.0f;
    if (tired > 0.003f) {
        if (rng_.nextU32() < static_cast<std::uint32_t>(tired * dt * 7.0f * 4294967040.0f))
            brownTarget_ = brownTarget_ < 0.9f ? 1.0f : 1.0f - tired * (0.4f + 0.6f * (0.5f + 0.5f * rng_.next()));
        brownOut_ += (brownTarget_ - brownOut_) * dt * 12.0f;
        speed_ *= (1.0f - 0.6f * tired) * (0.4f + 0.6f * brownOut_);
        sag_ = 5.0f * tired * tired + 12.0f * (1.0f - brownOut_);
    } else {
        brownOut_ = brownTarget_ = 1.0f;
    }

    // Speaker: 0 = piezo disc in a wrist watch, 1 = full range.
    const float inv = invSampleRate();
    const float s = clampf(speaker, 0.0f, 1.0f);
    const float low = 25.0f * exp2Fast(5.3f * (1.0f - s)), high = 3800.0f * exp2Fast(2.25f * s);
    const float peak = 700.0f * exp2Fast(2.1f * (1.0f - s));
    for (unsigned c = 0; c < 2; ++c) {
        boxHp_[c].set(low, 0.3f, inv, kInvTick);
        boxLp_[c].set(high, 0.3f, inv, kInvTick);
        boxPeak_[c].set(peak, 0.75f, inv, kInvTick);
    }
    honk_.to(1.6f * p(pHonk) * (1.0f - 0.5f * s), kInvTick);
    const float d = p(pDrive);
    drive_.to(1.0f + 10.0f * d * d + 2.0f * d, kInvTick);
    driveComp_ = 1.0f / (1.0f + 2.2f * d);
    ringMix_.to(p(pRing), kInvTick);
    ringInc_ = hzToInc(p(pRingHz), inv);
    const float bits = p(pBits);
    steps_ = exp2Fast(bits - 1.0f);
    invSteps_ = 1.0f / steps_;
    const float rate = p(pCrush);
    crushInc_ = rate > 0.95f * sampleRate() || rate > 43000.0f ? 0u : static_cast<std::uint32_t>(std::min(0.999f, rate * inv) * 4294967040.0f);
    crushOn_ = bits < 11.9f || crushInc_ != 0u;
    setOutputGain(1.25f * p(pVolume));
}

float GizmoEngine::inScale(int degree) const {
    const std::int8_t* scale = kScales[pi(pScale)];
    const int n = scale[7];
    int octave = 0;
    while (degree < 0) { degree += n; --octave; }
    while (degree >= n) { degree -= n; ++octave; }
    return static_cast<float>(scale[degree] + 12 * octave);
}

float GizmoEngine::real(const Voice& v, const Now& now, float hz, float lowest) const {
    return v.keyed ? hz * now.hz / lowest : hz * now.ratio;
}

bool GizmoEngine::sounding(const Voice& v) const {
    switch (static_cast<Play>(pi(pPlay))) {
    case Play::Hold: return v.held;
    case Play::Once: return v.held && v.clock < p(pLength);
    case Play::Shot: return v.clock < p(pLength);
    }
    return false;
}

// A gesture came to its end: play another one or stop.
bool GizmoEngine::repeat(Voice& v) {
    if (static_cast<Play>(pi(pPlay)) == Play::Hold && v.held) return true;
    v.finished = true;
    return false;
}

void GizmoEngine::voiceControl(unsigned index) {
    Voice& v = voices_[index];
    const float dt = tickSeconds();
    Now now;
    now.cx = p(pComplex);
    now.chaos = chaos_;
    now.dt = dt * speed_;

    // Broken contacts, on any gadget.
    if (glitch_ > 0.003f) {
        v.glitch -= dt;
        if (v.glitch <= 0.0f) {
            v.glitchKind = 0;
            v.glitchSemis = 0.0f;
            if (rnd(v) < glitch_ * glitch_ * 22.0f * dt + 0.0005f * glitch_) {
                v.glitchKind = 1 + dice(v, 4);
                v.glitch = 0.02f + 0.16f * rnd(v);
                static constexpr float kJump[6] = {12.0f, -12.0f, 7.0f, 24.0f, -5.0f, 19.0f};
                if (v.glitchKind == 2) v.glitchSemis = kJump[dice(v, 6)];
            }
        }
        if (v.glitchKind == 1) now.dt = 0.0f;       // the clock hangs
        else if (v.glitchKind == 3) now.dt *= 5.0f; // or races
    } else {
        v.glitchKind = 0;
        v.glitchSemis = 0.0f;
    }

    const float glide = p(pGlide);
    if (glide > 0.003f) v.glided += (v.note - v.glided) * clampf(dt * 3.0f / glide, 0.0f, 1.0f);
    else v.glided = v.note;
    const float common = bendSemis_ + vibrato_ - sag_ + v.glitchSemis;
    now.ratio = semisToRatio(common);
    now.hz = noteToHz(v.glided) * now.ratio;

    v.f = Frame{};
    if (!v.finished) program(v, now);
    v.clock += now.dt;
    if (v.release >= 0.0f) v.release += now.dt;

    // Turn the frame into ramps.
    const Frame& f = v.f;
    const float inv = invSampleRate();
    const int wave = pi(pWave);
    const float soft = f.hard ? 1.0f : 0.4f;
    const float mute = v.glitchKind == 4 || v.finished ? 0.0f : 1.0f;
    auto setTone = [&](Tone& t, float hz, float amp, Wave w) {
        t.wave = w != Wave::Click && wave != 0 ? static_cast<Wave>(wave - 1) : w;
        const std::uint32_t inc = hzToInc(clampf(hz, 4.0f, 0.4f * sampleRate()), inv);
        if (v.fresh || t.inc == 0) t.inc = inc;
        t.dInc = static_cast<std::int32_t>(inc - t.inc) / static_cast<std::int32_t>(kTick);
        t.rinc = 1.0f / static_cast<float>(inc);
        const float target = t.amp.value + (amp * mute - t.amp.value) * soft;
        t.amp.to(std::fabs(target) > 1.0e-5f ? target : 0.0f, kInvTick);
    };
    setTone(v.toneA, f.hzA, f.ampA, f.waveA);
    setTone(v.toneB, f.hzB, f.ampB, f.waveB);
    const float twin = p(pDouble);
    setTone(v.toneC, f.hzA * semisToRatio(p(pInterval)), twin > 0.003f && f.waveA != Wave::Click ? 0.8f * twin * f.ampA : 0.0f, f.waveA);
    const float noisy = p(pNoise);
    const float noise = v.noise.value + (f.noise * noisy * mute - v.noise.value) * soft;
    v.noise.to(noise > 1.0e-5f ? noise : 0.0f, kInvTick);
    v.noiseInc = static_cast<std::uint32_t>(clampf(f.noiseHz * inv, 0.0001f, 0.999f) * 4294967040.0f);
    v.noiseCoef = 1.0f - exp2Fast(-9.0647203f * std::min(f.noiseCut * inv, 0.45f));
    v.ring.to(f.ring * mute, kInvTick);
    const float hiss = v.hiss.value + (f.hiss * noisy * mute - v.hiss.value) * soft;
    v.hiss.to(hiss > 1.0e-5f ? hiss : 0.0f, kInvTick);
    v.hit += f.hit * noisy * mute;
    // COLOR: soft keys are duller.
    const float color = 1.0f - exp2Fast(-9.0647203f * std::min(0.45f, p(pColor) * (1.0f - 0.7f * p(pVelocity) * (1.0f - v.velocity)) * inv));
    if (v.fresh) v.color.snap(color);
    v.color.to(color, kInvTick);
    v.fresh = false;

    // Overall envelope.
    if (v.finished) v.envLevel *= exp2Fast(-9.965784f * dt / p(pRelease));
    else v.envLevel += (1.0f - v.envLevel) * clampf(3.0f * dt / p(pAttack), 0.0f, 1.0f);
    float level = kToneLevel * v.envLevel * (1.0f - p(pVelocity) * 0.8f * (1.0f - v.velocity));
    level *= (0.35f + 0.65f * brownOut_) * kTrim[static_cast<unsigned>(v.gadget)];
    v.env.to(level, kInvTick);
    if (v.finished && v.envLevel < 1.0e-3f) v.active = false;
}

void GizmoEngine::program(Voice& v, const Now& now) {
    // The moment of the release, in program time.
    if (v.release < 0.0f && !sounding(v)) v.release = 0.0f;
    switch (v.gadget) {
    case Gadget::Kit:
    case Gadget::Count: v.finished = true; break;
    case Gadget::Robot: robot(v, now); break;
    case Gadget::Droid: droid(v, now); break;
    case Gadget::Coin: case Gadget::Jump: case Gadget::Laser: case Gadget::Explode: case Gadget::PowerUp: case Gadget::GameOver:
        arcade(v, now); break;
    case Gadget::Keypad: case Gadget::DialTone: case Gadget::OldPhone: case Gadget::Ringer: case Gadget::Busy: case Gadget::NoService:
        telephone(v, now); break;
    case Gadget::Modem: case Gadget::Fax: modem(v, now); break;
    case Gadget::Wail: case Gadget::Yelp: case Gadget::HiLo: siren(v, now); break;
    case Gadget::Geiger: case Gadget::Sonar: case Gadget::Heart: case Gadget::Alarm: instruments(v, now); break;
    case Gadget::Shortwave: shortwave(v, now); break;
    case Gadget::Morse: morse(v, now); break;
    case Gadget::Stepper: case Gadget::Printer: motors(v, now); break;
    case Gadget::Theremin: case Gadget::Saucer: case Gadget::Bent: case Gadget::Computer: circuits(v, now); break;
    }
}

// --- robots ------------------------------------------------------------------------

// Phrases of whistles, warbles, trills, raspberries, questions, giggles and
// squeals around the key; the last word of a phrase comes to rest on the octave
// of the key. Between phrases the robot waits for an answer.
void GizmoEngine::robot(Voice& v, const Now& now) {
    enum { kPause, kWhistle, kWarble, kTrill, kRasp, kAsk, kGiggle, kSqueal };
    v.left -= now.dt;
    if (v.left <= 0.0f) {
        const bool released = v.release >= 0.0f;
        if (v.kind != kPause && v.count > 0) { // short breath between two words
            v.kind = kPause;
            begin(v, 0.02f + 0.07f * rnd(v));
        } else {
            if (v.count <= 0 || (released && v.step > 0 && static_cast<Play>(pi(pPlay)) != Play::Shot)) { // end of the phrase
                if (v.step > 0) {
                    if (!repeat(v)) return;
                    if (v.kind != kPause) {
                        v.kind = kPause;
                        begin(v, 0.25f + 0.7f * rnd(v));
                        v.step = 0;
                        return;
                    }
                }
                v.count = 2 + static_cast<int>(5.0f * now.cx + 2.5f * now.chaos * rnd(v));
                v.a = 5.0f + 7.0f * rnd(v); // where the phrase starts
                v.e = v.rng.next();         // its mood: the melody climbs or falls
            }
            ++v.step;
            --v.count;
            static constexpr std::uint8_t kWords[12] = {kWhistle, kWhistle, kAsk, kWarble, kWhistle, kTrill,
                                                        kWarble,  kGiggle,  kRasp, kTrill, kSqueal, kAsk};
            v.kind = kWords[dice(v, 4 + static_cast<int>(8.0f * now.cx))];
            v.a = v.b != 0.0f ? v.b : v.a;
            const int jump = dice(v, 7) - 3 + static_cast<int>(2.0f * v.e);
            v.b = v.count == 0 ? 12.0f : inScale(clampi(static_cast<int>(v.a * 0.5f) + jump, 1, 13));
            v.b += v.count == 0 ? 0.0f : now.chaos * 1.5f * v.rng.next();
            v.c = rnd(v);
            float seconds = 0.07f + 0.2f * rnd(v);
            if (v.kind == kGiggle || v.kind == kSqueal || v.kind == kWarble) seconds += 0.15f;
            if (v.count == 0) seconds += 0.08f;
            begin(v, seconds);
        }
    }
    const float u = clampf(1.0f - v.left / v.len, 0.0f, 1.0f), t = u * v.len, range = p(pRange);
    float semis = lerp(v.a, v.b, smooth(std::min(1.0f, 1.6f * u))), amp = hump(u, 0.08f, 0.12f);
    v.f.waveA = Wave::Triangle;
    v.f.waveB = Wave::Sine;
    switch (v.kind) {
    case kPause: amp = 0.0f; break;
    case kWhistle: v.f.waveA = Wave::Sine; semis += 3.0f * range * (1.0f - std::min(1.0f, 5.0f * u)) * (v.c - 0.5f); break;
    case kWarble: semis += (2.0f + 7.0f * v.c) * range * (1.0f - u) * sine(t * (18.0f + 26.0f * v.c)); break;
    case kTrill: {
        const float x = t * (11.0f + 9.0f * v.c);
        const int k = static_cast<int>(x);
        semis = (k & 1) != 0 ? v.b : v.a;
        amp *= x - static_cast<float>(k) < 0.62f ? 1.0f : 0.0f;
        break;
    }
    case kRasp:
        semis -= 24.0f;
        v.f.waveA = Wave::Pulse;
        amp *= 0.55f + 0.45f * sine(t * (24.0f + 30.0f * v.c));
        break;
    case kAsk: semis = v.a - 2.0f + (v.b - v.a + 2.0f) * u + 9.0f * range * u * u * u * (v.count == 0 ? 0.0f : 1.0f); break;
    case kGiggle: {
        const float x = u * (4.0f + 3.0f * v.c);
        const int k = static_cast<int>(x);
        const float w = x - static_cast<float>(k);
        semis = v.b + 7.0f - 2.0f * static_cast<float>(k) + 6.0f * range * (1.0f - w) * (1.0f - w);
        amp *= w < 0.6f ? 1.0f : 0.0f;
        break;
    }
    case kSqueal: semis = v.b + 12.0f + 2.5f * range * u * sine(t * 21.0f); amp *= 0.7f; break;
    }
    v.f.hzA = now.hz * semisToRatio(semis);
    v.f.hzB = v.f.hzA * 2.0f;
    v.f.ampA = amp;
    v.f.ampB = 0.22f * amp;
    v.f.noise = 0.02f * amp;
}

// A droid that sings: the key, in tune, dressed up with scoops, flips and turns.
void GizmoEngine::droid(Voice& v, const Now& now) {
    const float range = p(pRange);
    float semis = 0.0f, amp = 1.0f;
    if (v.release >= 0.0f) { // a cheerful goodbye, unless it has been told to behave
        if (now.cx < 0.02f) { v.finished = true; return; }
        const float u = v.release * 7.0f;
        if (u >= 1.0f) { v.finished = true; return; }
        semis = u < 0.4f ? 17.0f * u : 6.8f - 24.0f * (u - 0.4f);
        amp = hump(u, 0.05f, 0.4f);
    } else {
        if (v.step == 0) { // the way into the note
            v.step = 1;
            v.kind = dice(v, 4);
            begin(v, 0.07f + 0.06f * rnd(v));
        }
        v.left -= now.dt;
        if (v.left <= 0.0f) {
            if (v.kind < 0) { // next ornament
                v.kind = 4 + dice(v, 5);
                begin(v, 0.09f + 0.09f * rnd(v));
            } else {
                v.kind = -1;
                begin(v, 0.15f + (1.3f - 1.1f * now.cx) * (0.4f + rnd(v)));
                if (now.cx < 0.02f) v.left = 1.0e6f;
            }
        }
        const float u = clampf(1.0f - v.left / v.len, 0.0f, 1.0f), back = (1.0f - u) * (1.0f - u);
        switch (v.kind) {
        case 0: semis = -5.0f * range * back; break;
        case 1: semis = 12.0f * range * back; break;
        case 2: semis = u < 0.5f ? 7.0f : (u < 0.75f ? 12.0f : 0.0f); break;
        case 3: semis = 4.0f * range * sine(u * 3.0f) * (1.0f - u); break;
        case 4: semis = u < 0.7f ? 12.0f : 0.0f; break;                                              // flip
        case 5: semis = u < 0.25f ? 2.0f : (u < 0.5f ? 0.0f : (u < 0.75f ? -1.0f : 0.0f)); break;    // turn
        case 6: semis = -12.0f * range * sine(0.5f * u); break;                                      // dive
        case 7: semis = 5.0f * range * sine(u * 4.0f) * (1.0f - u); break;                           // warble
        case 8: amp = (static_cast<int>(u * 6.0f) & 1) != 0 ? 0.0f : 1.0f; semis = u < 0.6f ? 7.0f : 0.0f; break;
        default: break;
        }
        const float ease = clampf((v.clock - 0.25f) * 3.0f, 0.0f, 1.0f);
        if (v.kind < 0) semis += ease * 0.22f * sine(v.clock * 6.4f);
        amp *= std::min(1.0f, v.clock * 60.0f + 0.2f);
    }
    v.f.waveA = Wave::Triangle;
    v.f.hzA = now.hz * semisToRatio(semis);
    v.f.hzB = v.f.hzA * 2.0f;
    v.f.ampA = amp;
    v.f.ampB = 0.3f * amp;
}

// --- arcade ------------------------------------------------------------------------

void GizmoEngine::arcade(Voice& v, const Now& now) {
    const float range = p(pRange);
    v.left -= now.dt;
    v.f.waveA = Wave::Square;
    v.f.hard = true;
    switch (v.gadget) {
    case Gadget::Coin: {
        // Two quick notes a fourth apart, the second one rings; COMPLEX adds steps.
        const int notes = 2 + static_cast<int>(2.99f * now.cx * now.cx);
        static constexpr float kStep[3][4] = {{0, 5, 5, 5}, {0, 5, 12, 12}, {0, 4, 7, 12}};
        if (v.left <= 0.0f) {
            if (v.step >= notes && v.kind == 0) { v.kind = 1; begin(v, 0.18f); } // >= : COMPLEX may shrink under the note
            else if (v.kind == 1) { if (!repeat(v)) return; v.step = 0; v.kind = 0; }
            if (v.kind == 0) { ++v.step; begin(v, v.step >= notes ? 0.55f : 0.075f); }
        }
        const float t = v.len - v.left;
        v.f.hzA = now.hz * semisToRatio(range * kStep[std::min(notes, 4) - 2][v.step - 1]);
        v.f.ampA = v.kind != 0 ? 0.0f : (v.step >= notes ? fall(t * 6.5f) * std::min(1.0f, 12.0f * v.left) : 0.85f);
        break;
    }
    case Gadget::Jump: {
        if (v.left <= 0.0f) {
            if (v.step > 0 && v.kind == 0) { v.kind = 1; begin(v, 0.2f); }
            else { if (v.step > 0 && !repeat(v)) return; ++v.step; v.kind = 0; v.c = rnd(v); begin(v, 0.26f); }
        }
        const float u = 1.0f - v.left / v.len;
        v.f.waveA = Wave::Pulse;
        const float bounce = now.cx > 0.5f ? 3.0f * std::fabs(sine(u * 2.0f)) : 0.0f;
        v.f.hzA = now.hz * semisToRatio(range * (12.0f + 12.0f * now.cx + 5.0f * now.chaos * (v.c - 0.5f)) * u * (0.35f + 0.65f * u) + bounce);
        v.f.ampA = v.kind != 0 ? 0.0f : 0.9f * hump(u, 0.01f, 0.35f);
        break;
    }
    case Gadget::Laser: {
        // An exponential dive that lands on the key.
        const int shots = 1 + static_cast<int>(4.99f * now.cx * now.cx);
        if (v.left <= 0.0f) {
            if (v.step >= shots) { v.step = 0; v.kind = 1; begin(v, 0.25f); }
            else {
                if (v.kind == 1 && !repeat(v)) return;
                v.kind = 0;
                ++v.step;
                v.c = 30.0f + 14.0f * now.chaos * v.rng.next();
                begin(v, v.step == shots ? 0.34f : 0.13f);
            }
        }
        const float u = 1.0f - v.left / v.len;
        v.f.waveA = Wave::Saw;
        v.f.hzA = now.hz * semisToRatio(range * v.c * fall(6.0f * u));
        v.f.ampA = v.kind != 0 ? 0.0f : (1.0f - u) * (1.0f - 0.3f * u) + 0.0f;
        v.f.hzB = v.f.hzA * 1.5f;
        v.f.waveB = Wave::Square;
        v.f.ring = 0.35f * now.chaos * v.f.ampA;
        v.f.ampB = v.f.ring > 0.0f ? 0.001f : 0.0f;
        break;
    }
    case Gadget::Explode: {
        // Clocked chip noise running down, a thump, and debris.
        if (v.left <= 0.0f) {
            if (v.step > 0 && !repeat(v)) return;
            ++v.step;
            v.d = 1.0f;
            v.e = 0.0f;
            begin(v, 1.5f);
        }
        const float t = v.len - v.left, size = now.hz * (1.0f / 261.6f);
        if (rnd(v) < now.dt * 9.0f * now.cx * (1.0f - t / v.len)) v.d = std::min(1.0f, v.d + 0.5f * rnd(v)); // debris
        v.d *= 1.0f - std::min(0.5f, now.dt * 3.4f);
        v.e += now.dt;
        v.f.noise = 1.5f * v.d * std::min(1.0f, 8.0f * v.left);
        v.f.noiseHz = size * (350.0f + 9500.0f * range * v.d * v.d);
        v.f.noiseCut = size * (900.0f + 9000.0f * v.d);
        v.f.waveA = Wave::Sine;
        v.f.hzA = now.hz * semisToRatio(-24.0f + 30.0f * fall(14.0f * t));
        v.f.ampA = 1.7f * fall(5.0f * t);
        break;
    }
    case Gadget::PowerUp: {
        // Rising chord steps; the last note is the key again, two octaves up.
        const int notes = 8 + 4 * static_cast<int>(2.99f * now.cx);
        if (v.left <= 0.0f) {
            if (v.kind == 1) { if (!repeat(v)) return; v.kind = 0; v.step = 0; }
            if (v.step >= notes) { v.kind = 1; begin(v, 0.25f); }
            else { ++v.step; begin(v, v.step == notes ? 0.42f : 0.055f); }
        }
        const int k = v.step - 1;
        static constexpr float kChord[4] = {0.0f, 4.0f, 7.0f, 12.0f};
        static constexpr float kLift[5] = {0.0f, 2.0f, 3.0f, 5.0f, 7.0f};
        const bool last = v.step >= notes;
        const float t = v.len - v.left;
        v.f.hzA = now.hz * semisToRatio(last ? 24.0f + 0.35f * sine(t * 9.0f) : kChord[k & 3] + kLift[(k >> 2) % 5]);
        v.f.ampA = v.kind == 1 ? 0.0f : (last ? 0.9f * fall(3.5f * t) : 0.75f);
        break;
    }
    default: { // GameOver: falls down the stairs, slower and slower, and hits the key with a groan.
        static constexpr float kTune[8] = {12.0f, 11.0f, 10.0f, 9.0f, 7.0f, 4.0f, 3.0f, 0.0f};
        if (v.left <= 0.0f) {
            if (v.kind == 1) { if (!repeat(v)) return; v.kind = 0; v.step = 0; }
            if (v.step == 8) { v.kind = 1; begin(v, 0.5f); }
            else { ++v.step; begin(v, v.step == 8 ? 1.1f : 0.09f + 0.018f * static_cast<float>(v.step)); }
        }
        const float t = v.len - v.left, u = t / v.len;
        const bool last = v.step == 8;
        v.f.hzA = now.hz * semisToRatio(kTune[v.step - 1] + (last ? 0.8f * sine(t * 7.0f) * u - 7.0f * range * u * u * u : 0.0f));
        v.f.ampA = v.kind == 1 ? 0.0f : 0.85f * hump(u, 0.02f, last ? 0.5f : 0.25f);
        break;
    }
    }
}

// --- telephone ----------------------------------------------------------------------

void GizmoEngine::telephone(Voice& v, const Now& now) {
    const bool on = v.release < 0.0f;
    Frame& f = v.f;
    switch (v.gadget) {
    case Gadget::Keypad: {
        // Key = digit. COMPLEX > 0 dials on by itself: 100 ms digits, 60 ms gaps.
        const int digits = static_cast<int>(11.99f * now.cx * now.cx);
        if (v.clock == 0.0f) { v.kind = static_cast<int>(v.note) % 12; v.step = 0; }
        float amp = 1.0f;
        if (digits > 0) {
            v.left -= now.dt;
            if (v.left <= 0.0f) {
                if (v.aux == 1) { v.aux = 0; begin(v, 0.06f); }
                else {
                    if (v.step > digits) { if (!repeat(v)) return; v.step = 0; }
                    v.kind = v.step == 0 ? static_cast<int>(v.note) % 12 : dice(v, 12);
                    ++v.step;
                    v.aux = 1;
                    begin(v, 0.1f);
                }
            }
            amp = v.aux == 1 ? 1.0f : 0.0f;
        } else if (!on && v.clock >= 0.07f) { // a real keypad never sends less than this
            v.finished = true;
            return;
        }
        // Octaves of the keyboard transpose in KEY tuning; C4..B4 is the real pad.
        const float r = v.keyed ? now.hz / noteToHz(static_cast<float>(60 + static_cast<int>(v.note) % 12)) : now.ratio;
        f.hzA = kRow[v.kind] * r;
        f.hzB = kColumn[v.kind] * r;
        f.ampA = 0.62f * amp;
        f.ampB = 0.78f * amp; // the high group is sent 2 dB hotter
        break;
    }
    case Gadget::DialTone:
        if (!on) { v.finished = true; return; }
        f.hzA = real(v, now, 350.0f, 350.0f);
        f.hzB = real(v, now, 440.0f, 350.0f);
        f.ampA = f.ampB = 0.7f;
        break;
    case Gadget::Busy: {
        float x = v.clock; // half a second on, half a second off
        x -= static_cast<float>(static_cast<int>(x));
        if (!on) { v.finished = true; return; }
        f.hzA = real(v, now, 480.0f, 480.0f);
        f.hzB = real(v, now, 620.0f, 480.0f);
        f.ampA = f.ampB = x < 0.5f ? 0.7f : 0.0f;
        break;
    }
    case Gadget::NoService: {
        // Special information tones: three rising steps, then the silence where the announcement would be.
        static constexpr float kSit[3] = {950.0f, 1400.0f, 1800.0f};
        v.left -= now.dt;
        if (v.left <= 0.0f) {
            if (v.step == 4) { if (!repeat(v)) return; v.step = 0; }
            ++v.step;
            begin(v, v.step == 4 ? 1.0f : 0.33f);
        }
        f.hzA = real(v, now, kSit[std::min(v.step, 3) - 1], 950.0f);
        f.ampA = v.step == 4 ? 0.0f : 1.0f;
        break;
    }
    case Gadget::Ringer: {
        // Tone-ringer chip: two square tones a major third apart, alternating.
        float x = v.clock * 0.25f; // 1 s of ringing, 3 s of silence... unless the caller insists
        x -= static_cast<float>(static_cast<int>(x));
        if (!on) { v.finished = true; return; }
        const bool ringing = x < 0.25f + 0.75f * now.cx * now.cx;
        const float w = v.clock * 12.5f;
        const bool high = (static_cast<int>(2.0f * w) & 1) != 0;
        f.waveA = Wave::Square;
        f.hzA = real(v, now, high ? 1000.0f : 800.0f, 800.0f);
        f.ampA = ringing ? 0.8f : 0.0f;
        f.hard = true;
        break;
    }
    default: { // OldPhone: a clapper between two brass gongs, 20 strokes a second, 2 s on / 4 s off.
        const float inv = invSampleRate();
        if (v.fresh) {
            const float hz = real(v, now, 1040.0f, 1040.0f);
            v.res[0].set(hz, 1.6f, 0.42f, inv);
            v.res[1].set(hz * 2.71f, 0.9f, 0.34f, inv);
            v.res[2].set(hz * 1.19f, 1.4f, 0.0f, inv);
            v.res[3].set(hz * 1.19f * 2.66f, 0.8f, 0.0f, inv);
            v.step = 0;
            v.left = 0.0f;
        }
        float x = v.clock * (1.0f / 6.0f);
        x -= static_cast<float>(static_cast<int>(x));
        if (!on) { // the bells ring out
            if (v.release > 1.2f * speed_) v.finished = true;
        } else if (x < 1.0f / 3.0f || now.cx > 0.95f) {
            v.left -= now.dt;
            if (v.left <= 0.0f) {
                v.left += 1.0f / 20.0f;
                ++v.step;
                const bool other = (v.step & 1) != 0; // the clapper swings to the other gong
                const float hz = real(v, now, 1040.0f, 1040.0f);
                v.res[0].set(hz, 1.6f, other ? 0.0f : 0.42f, inv);
                v.res[1].set(hz * 2.71f, 0.9f, other ? 0.0f : 0.34f, inv);
                v.res[2].set(hz * 1.19f, 1.4f, other ? 0.42f : 0.0f, inv);
                v.res[3].set(hz * 1.19f * 2.66f, 0.8f, other ? 0.34f : 0.0f, inv);
                f.hit = 0.85f + 0.3f * rnd(v);
            }
        }
        f.body = true;
        break;
    }
    }
}

// --- modem and fax --------------------------------------------------------------------

// The stages of a dial-up handshake as heard through the speaker; the fax adds
// its calling tone and the pages.
void GizmoEngine::modem(Voice& v, const Now& now) {
    enum { kDial, kDigits, kRingback, kAnswer, kCalling, kFsk, kTones, kProbe, kTrain, kGap, kData, kPage, kDrop, kEnd };
    struct Stage { std::uint8_t kind; float seconds; };
    static constexpr Stage kModem[] = {{kDial, 0.5f},   {kDigits, 0.95f}, {kRingback, 1.0f}, {kGap, 0.3f},  {kAnswer, 1.7f}, {kGap, 0.08f},
                                       {kFsk, 0.9f},    {kGap, 0.07f},    {kTones, 0.7f},    {kProbe, 0.35f}, {kGap, 0.05f}, {kProbe, 0.25f},
                                       {kTrain, 0.55f}, {kGap, 0.06f},    {kFsk, 0.25f},     {kTrain, 0.8f}, {kData, 1.6f}};
    static constexpr Stage kFaxCall[] = {{kCalling, 0.5f}, {kGap, 0.9f}, {kAnswer, 1.5f}, {kGap, 0.08f}, {kFsk, 0.75f}, {kGap, 0.07f},
                                         {kTrain, 0.6f},   {kGap, 0.07f}, {kFsk, 0.2f},   {kGap, 0.07f}, {kPage, 2.6f}};
    const bool fax = v.gadget == Gadget::Fax;
    const Stage* stages = fax ? kFaxCall : kModem;
    const int count = fax ? static_cast<int>(sizeof(kFaxCall) / sizeof(Stage)) : static_cast<int>(sizeof(kModem) / sizeof(Stage));
    if (v.step == 0) { // COMPLEX decides how much of the call we listen to
        v.step = 1 + (fax ? (now.cx < 0.4f ? 2 : 0) : (now.cx > 0.66f ? 0 : 4));
        v.left = stages[v.step - 1].seconds;
        v.len = v.left;
        v.kind = stages[v.step - 1].kind;
    }
    const float r = v.keyed ? now.hz * (1.0f / 261.6256f) : now.ratio; // C4 = the real thing
    v.left -= now.dt;
    if (v.release >= 0.0f && v.kind != kDrop && static_cast<Play>(pi(pPlay)) != Play::Shot) { // somebody picked up the other phone
        v.kind = kDrop;
        v.left = v.len = 0.35f;
    }
    if (v.left <= 0.0f) {
        if (v.kind == kDrop) { v.finished = true; return; }
        if (v.step < count) {
            ++v.step;
            v.kind = stages[v.step - 1].kind;
            begin(v, stages[v.step - 1].seconds);
            v.bits = v.rng.nextU32();
        } else if (static_cast<Play>(pi(pPlay)) == Play::Hold && v.held) {
            begin(v, stages[count - 1].seconds);
        } else {
            v.kind = kDrop;
            begin(v, 0.35f);
        }
    }
    const float t = v.len - v.left;
    Frame& f = v.f;
    switch (v.kind) {
    case kDial: f.hzA = 350.0f; f.hzB = 440.0f; f.ampA = f.ampB = 0.6f; break;
    case kDigits: {
        const float x = t * (1.0f / 0.135f);
        const int k = static_cast<int>(x);
        const unsigned digit = ((v.bits >> (4 * (k & 7))) & 15u) % 12u;
        f.hzA = kRow[digit];
        f.hzB = kColumn[digit];
        f.ampA = f.ampB = x - static_cast<float>(k) < 0.6f ? 0.65f : 0.0f;
        break;
    }
    case kRingback: f.hzA = 440.0f; f.hzB = 480.0f; f.ampA = f.ampB = 0.5f; break;
    case kCalling: f.hzA = 1100.0f; f.ampA = 0.9f; break;
    case kAnswer: // 2100 Hz, amplitude modulated at 15 Hz, phase reversed every 450 ms
        f.hzA = 2100.0f;
        f.ampA = 0.8f * (1.0f + (fax ? 0.0f : 0.2f) * sine(t * 15.0f)) * ((static_cast<int>(t * (1.0f / 0.45f)) & 1) != 0 && !fax ? -1.0f : 1.0f);
        break;
    case kFsk: // both directions of a 300 baud link: 980/1180 and 1650/1850 Hz
        v.d += now.dt * 300.0f;
        if (v.d >= 1.0f) { v.d -= static_cast<float>(static_cast<int>(v.d)); v.bits = v.rng.nextU32(); }
        f.hzA = (v.bits & 0x10000000u) != 0 ? 980.0f : 1180.0f;
        f.hzB = (v.bits & 0x20000000u) != 0 ? 1650.0f : 1850.0f;
        f.ampA = fax ? 0.0f : 0.6f;
        f.ampB = 0.6f;
        break;
    case kTones: f.hzA = 1200.0f; f.hzB = 2400.0f; f.ampA = 0.6f; f.ampB = t > 0.25f ? 0.6f : 0.0f; break;
    case kProbe: // line probing: all multiples of 150 Hz at once
        f.waveA = Wave::Saw; f.hzA = 150.0f; f.ampA = 1.1f; f.waveB = Wave::Click; f.hzB = 150.0f; f.ampB = 1.4f; break;
    case kTrain: // scrambled carrier: noise clocked at the symbol rate, multiplied up
    case kData:
    case kPage: {
        f.hzB = 1800.0f;
        f.ampB = v.kind == kTrain && t < 0.12f ? 0.6f : 0.0f;
        f.noiseHz = v.kind == kTrain ? 2400.0f * r : 6800.0f * r;
        f.noiseCut = 3000.0f * r;
        f.noise = v.kind == kTrain ? 1.0f : 0.8f;
        if (v.kind == kPage) { // scan lines: white paper whistles, ink hisses
            const float x = t * 7.5f;
            const int line = static_cast<int>(x);
            const float w = x - static_cast<float>(line);
            const bool ink = ((v.bits >> (static_cast<int>(w * 6.0f) + 5 * (line & 3))) & 1u) != 0;
            f.noise = ink ? 0.95f : 0.35f;
            f.hzA = 1700.0f;
            f.ampA = ink ? 0.0f : 0.45f;
        }
        break;
    }
    case kDrop: f.hzA = 1650.0f; f.ampA = t < 0.12f ? 0.7f : 0.0f; break;
    default: break;
    }
    f.hzA *= r;
    f.hzB *= r;
}

// --- emergency vehicles ------------------------------------------------------------------

void GizmoEngine::siren(Voice& v, const Now& now) {
    const float range = p(pRange);
    float semis = 0.0f, amp = 1.0f, lowest = 600.0f;
    if (v.gadget == Gadget::HiLo) {
        // European two-tone horn: a fourth, 0.75 s per tone.
        lowest = 440.0f;
        const float x = v.clock * (1.0f / 0.75f);
        semis = (static_cast<int>(x) & 1) != 0 ? 4.98f * range : 0.0f;
        if (v.release >= 0.0f) { v.finished = true; return; }
        v.f.hzB = 2.0f; // set below
        v.f.waveB = Wave::Saw;
        v.f.ampB = 0.5f * now.cx;
    } else {
        // Wail 12 cycles a minute, yelp 180; both sweep a good octave.
        v.a += now.dt * (v.gadget == Gadget::Wail ? 0.2f : 3.0f) * (v.release < 0.0f ? 1.0f : 0.0f);
        v.a -= static_cast<float>(static_cast<int>(v.a));
        const float rise = v.gadget == Gadget::Wail ? 0.36f : 0.45f;
        const float up = v.a < rise ? 1.0f - fall(3.2f * v.a / rise) : 0.0f;
        const float down = v.a >= rise ? fall(3.2f * (v.a - rise) / (1.0f - rise)) : 0.0f;
        semis = 14.6f * range * (v.a < rise ? up * 1.0425f : clampf((down - 0.0408f) * 1.0425f, 0.0f, 1.0f));
        if (v.release >= 0.0f) { // the driver lets go: it winds down
            const float u = v.release * 1.1f;
            if (u >= 1.0f) { v.finished = true; return; }
            v.b = v.release == 0.0f ? semis : v.b;
            semis = semis * (1.0f - u) - 9.0f * u * u;
            amp = (1.0f - u) * (1.0f - u);
        }
        v.f.hzB = 1.0f;
        v.f.waveB = Wave::Square;
        v.f.ampB = 0.45f * now.cx;
    }
    const float hz = real(v, now, lowest, lowest) * semisToRatio(semis);
    v.f.waveA = v.gadget == Gadget::HiLo ? Wave::Saw : Wave::Square;
    v.f.hzA = hz;
    v.f.hzB = hz * (1.0f + 0.012f * now.cx) * (v.gadget == Gadget::HiLo ? 2.0f : 1.0f); // second horn on the roof
    v.f.ampA = 0.9f * amp;
    v.f.ampB *= amp;
}

// --- measuring instruments ------------------------------------------------------------------

void GizmoEngine::instruments(Voice& v, const Now& now) {
    const bool on = v.release < 0.0f;
    const float inv = invSampleRate();
    Frame& f = v.f;
    switch (v.gadget) {
    case Gadget::Geiger: {
        // Decays are independent: a Poisson process. Key and wheel = activity,
        // 3 counts per second on C3, twice as many every four semitones.
        if (v.fresh) {
            v.res[0].set(3100.0f, 0.012f, 1.5f, inv);
            v.res[1].set(1150.0f, 0.02f, 0.8f, inv);
            v.res[2].set(5200.0f, 0.006f, 0.8f, inv);
        }
        if (!on) { v.finished = v.release > 0.05f; return; }
        const float rate = std::min(3.0f * exp2Fast((v.glided + bendSemis_ - 48.0f) * 0.25f), 700.0f);
        if (rnd(v) < 1.0f - fall(rate * now.dt)) {
            f.hit = (0.8f + 0.5f * rnd(v)) / (1.0f + 0.006f * rate); // a crowd of clicks adds up
            v.a += 0.05f;
        }
        f.body = true;
        // COMPLEX: the alarm that follows the count rate.
        v.a *= 1.0f - std::min(0.5f, now.dt * 2.0f);
        f.waveA = Wave::Square;
        f.hzA = 500.0f + 700.0f * std::min(2.0f, v.a);
        f.ampA = now.cx > 0.5f ? (now.cx - 0.5f) * std::min(0.8f, v.a * v.a) : 0.0f;
        break;
    }
    case Gadget::Sonar: {
        // The ping, the reverberation of the water (noise ringing at the same
        // pitch) and the echoes of whatever is out there, a little detuned by its speed.
        const float hz = real(v, now, 1200.0f, 1200.0f);
        const float period = 3.4f;
        if (v.fresh || v.clock - v.a >= period) {
            if (!v.fresh && !repeat(v)) { v.finished = false; v.release = std::max(v.release, 0.0f); }
            else {
                v.a = v.clock;
                v.b = v.b == 0.0f ? 0.9f + 1.3f * rnd(v) : clampf(v.b + 0.35f * now.chaos * v.rng.next(), 0.5f, 2.6f);
                v.c = 1.0f + 0.012f * now.chaos * v.rng.next();
                v.d = 1.0f;
            }
        }
        v.res[0].set(hz, 0.5f, 0.035f, inv);
        v.res[1].set(hz * 1.004f, 0.35f, 0.03f, inv);
        const float t = v.clock - v.a;
        const float ping = t < 0.09f ? std::min(1.0f, t * 200.0f) : fall((t - 0.09f) * 14.0f);
        float back = 0.0f;
        const int echoes = 1 + static_cast<int>(2.99f * now.cx);
        for (int k = 1; k <= echoes; ++k) {
            const float e = t - v.b * (0.55f + 0.45f * static_cast<float>(k));
            if (e > 0.0f && e < 0.5f) back = std::max(back, (0.42f / static_cast<float>(k)) * (e < 0.08f ? std::min(1.0f, e * 60.0f) : fall((e - 0.08f) * 14.0f)));
        }
        f.hzA = hz;
        f.ampA = 1.1f * ping;
        f.hzB = hz * v.c;
        f.ampB = back;
        f.noiseHz = 40000.0f;
        f.hiss = 1.2f * fall(t * 2.4f) * std::min(1.0f, t * 30.0f) + 0.5f * back;
        f.body = true;
        if (!on && t > std::min(2.6f, v.b + 0.8f)) v.finished = true;
        break;
    }
    case Gadget::Alarm: {
        // Quartz watch: 32768 Hz / 16, four chirps of 1/16 s, once a second.
        const float x = v.clock * 16.0f;
        const int k = static_cast<int>(x) & 15;
        const int beeps = now.cx < 0.25f ? 1 : (now.cx < 0.6f ? 2 : (now.cx < 0.85f ? 4 : 8));
        if (!on && ((k & 1) != 0 || k >= 2 * beeps)) { v.finished = true; return; }
        f.waveA = Wave::Square;
        f.hzA = real(v, now, 2048.0f, 512.0f);
        f.ampA = (k & 1) == 0 && k < 2 * beeps ? 0.9f : 0.0f;
        f.hard = true;
        break;
    }
    default: { // Heart: pips at 75 a minute while the key is down, and the flat line after it.
        f.hzA = real(v, now, 960.0f, 960.0f);
        f.hzB = 2.0f * f.hzA;
        if (!on) {
            const float hold = p(pLength);
            f.ampA = 0.9f;
            if (v.release > hold * speed_) v.finished = true;
        } else {
            v.left -= now.dt;
            if (v.left <= 0.0f) begin(v, 0.8f * (1.0f + 0.5f * now.chaos * now.chaos * v.rng.next()));
            f.ampA = v.len - v.left < 0.11f ? 0.9f : 0.0f;
        }
        f.ampB = 0.15f * f.ampA;
        break;
    }
    }
}

// --- radio ------------------------------------------------------------------------------------

// A receiver with its beat oscillator on: every carrier becomes a whistle that
// falls through zero as the dial passes it. The hand passes a few stations and
// stops where the whistle is the key; then the station fades in and out.
void GizmoEngine::shortwave(Voice& v, const Now& now) {
    enum { kPass, kLand, kListen, kLeave };
    Frame& f = v.f;
    const float hz = real(v, now, 900.0f, 900.0f);
    v.left -= now.dt;
    if (v.release >= 0.0f && v.kind != kLeave) {
        v.kind = kLeave;
        v.a = v.d;
        v.b = v.d > 0.0f ? 4200.0f : -4200.0f;
        v.left = v.len = 0.45f;
    }
    if (v.left <= 0.0f) {
        if (v.fresh) {
            v.count = static_cast<int>(3.99f * now.cx * (0.5f + 0.5f * rnd(v)));
            v.kind = v.count > 0 ? kPass : kLand;
        } else if (v.kind == kLeave) {
            if (v.release >= 0.0f) { v.finished = true; return; }
            v.count = static_cast<int>(3.99f * now.cx * rnd(v));
            v.kind = v.count > 0 ? kPass : kLand;
        } else if (v.kind == kPass) {
            if (--v.count <= 0) v.kind = kLand;
        } else {
            v.kind = v.kind == kLand ? kListen : kLeave;
        }
        const float side = (v.rng.nextU32() >> 31) != 0 ? 1.0f : -1.0f;
        switch (v.kind) {
        case kPass: v.a = side * 4200.0f; v.b = -v.a; begin(v, 0.28f + 0.5f * rnd(v)); break;
        case kLand: v.a = -4200.0f; v.b = hz; begin(v, 0.45f + 0.35f * rnd(v)); break; // through zero beat, then up to the key
        case kListen: v.a = v.b = hz; begin(v, 1.2f + 3.0f * rnd(v)); v.bits = v.rng.nextU32(); break;
        default: v.a = v.d; v.b = side * 4200.0f; begin(v, 0.5f); break;
        }
    }
    const float u = clampf(1.0f - v.left / v.len, 0.0f, 1.0f);
    if (v.kind == kListen) v.d = hz * semisToRatio(0.12f * now.chaos * sine(v.clock * 0.31f));
    else {
        // The hand overshoots a little before it settles.
        const float target = v.kind == kLand ? hz : v.b;
        const float over = v.kind == kLand ? 0.12f * sine(u * 1.5f) * (1.0f - u) : 0.0f;
        v.d = v.a + (target - v.a) * (smooth(u) + over);
    }
    const float beat = std::fabs(v.d);
    // Receiver pass band.
    const float inside = clampf((3900.0f - beat) * (1.0f / 1200.0f), 0.0f, 1.0f) * clampf(beat * (1.0f / 60.0f), 0.0f, 1.0f);
    const float fade = 0.75f + 0.25f * sine(v.clock * 0.43f + 0.25f); // the ionosphere
    f.hzA = std::max(20.0f, beat);
    f.ampA = 0.85f * inside * (v.kind == kPass ? 0.7f : fade);
    if (v.kind == kListen && now.cx > 0.3f) { // the station keys a second tone, or mumbles
        const bool dash = ((v.bits >> (static_cast<int>(v.clock * 9.0f) & 31)) & 1u) != 0;
        f.hzB = v.d * ((v.bits & 1u) != 0 ? 1.5f : 0.75f);
        f.ampB = dash ? 0.35f * fade : 0.0f;
    }
    // Static, with atmospherics.
    v.e *= 1.0f - std::min(0.5f, now.dt * 30.0f);
    if (rnd(v) < now.dt * (4.0f + 14.0f * now.chaos)) v.e = rnd(v);
    f.noise = (0.30f + 0.25f * now.chaos) * (1.0f - 0.65f * inside * fade) + 0.8f * v.e;
    f.noiseHz = 9000.0f;
    f.noiseCut = 2600.0f;
    f.waveA = f.waveB = Wave::Sine;
}

// --- telegraph ----------------------------------------------------------------------------------

// Dot = 1.2 s / words per minute (20 at SPEED 1), dash = 3 dots, gaps of 1, 3
// and 7. COMPLEX picks the text, CHAOS is the operator's fist.
void GizmoEngine::morse(Voice& v, const Now& now) {
    constexpr float kDot = 0.06f;
    v.left -= now.dt;
    if (v.left <= 0.0f) {
        const float fist = 1.0f + 0.35f * now.chaos * v.rng.next();
        if (v.fresh) {
            v.aux = std::min(4, static_cast<int>(5.0f * now.cx));
            v.count = 0; // next sign of the text
        }
        if (v.kind == 1 && v.bits > 1u) { // gap inside a sign
            v.kind = 0;
            begin(v, kDot * fist);
        } else {
            if (v.bits <= 1u) { // next sign
                if (v.release >= 0.0f && !v.fresh) { v.finished = true; return; }
                char c;
                if (v.aux < 4) {
                    const char* text = kMessages[v.aux];
                    c = text[v.count];
                    if (c == '\0') {
                        v.release = v.release < 0.0f && !repeat(v) ? 0.0f : v.release;
                        if (v.finished) return;
                        v.count = 0;
                        c = text[0];
                    }
                } else { // cipher groups of five
                    c = v.count % 6 == 5 ? ' ' : static_cast<char>('A' + dice(v, 26));
                }
                ++v.count;
                const bool first = v.fresh;
                if (c == ' ') {
                    v.kind = 0;
                    v.bits = 0;
                    begin(v, 7.0f * kDot * fist);
                    return;
                }
                const std::uint32_t code = c >= 'A' ? kLetters[c - 'A'] : kDigits[c - '0'];
                // Left-align: the top bit goes out first, a 1 closes the sign.
                std::uint32_t length = 0;
                while ((code >> (length + 1u)) != 0u) ++length;
                v.bits = 1u;
                for (std::uint32_t i = 0; i < length; ++i) v.bits = (v.bits << 1) | ((code >> i) & 1u);
                if (!first && v.kind == 1) { // letter gap after the last mark
                    v.kind = 0;
                    begin(v, 3.0f * kDot * fist);
                    return;
                }
            }
            v.kind = 1;
            begin(v, ((v.bits & 1u) != 0 ? 3.0f : 1.0f) * kDot * fist);
            v.bits >>= 1;
        }
    }
    v.f.hzA = real(v, now, 700.0f, 700.0f);
    v.f.ampA = v.kind == 1 ? 1.0f : 0.0f;
    v.f.noise = 0.05f * now.chaos;
    v.f.noiseCut = 2500.0f;
}

// --- motors --------------------------------------------------------------------------------------

void GizmoEngine::motors(Voice& v, const Now& now) {
    Frame& f = v.f;
    const float inv = invSampleRate();
    const bool on = v.release < 0.0f;
    if (v.gadget == Gadget::Stepper) {
        // A disk drive that plays the key: one step per period, the carriage and
        // the case ring. It runs out of tracks every 80 steps and turns around.
        float semis = 0.0f;
        if (on) {
            if (now.cx > 0.35f) { // chords the way one motor has to play them
                static constexpr float kArp[4] = {0.0f, 12.0f, 7.0f, 12.0f};
                const int k = static_cast<int>(v.clock * 14.0f);
                semis = kArp[now.cx > 0.7f ? k & 3 : k & 1];
            }
        } else { // back to track zero
            const float u = v.release * 5.0f;
            if (u >= 1.0f) { v.finished = true; return; }
            semis = -12.0f + 5.0f * u;
        }
        const float hz = std::min(now.hz * semisToRatio(semis), 1800.0f);
        v.a += hz * now.dt;
        if (v.fresh || v.a >= 80.0f) {
            v.a = v.fresh ? 0.0f : v.a - 80.0f;
            v.step ^= 1;
            f.hit = 1.2f + 0.4f * rnd(v); // the stop
            const float side = v.step != 0 ? 1.07f : 0.94f;
            v.res[0].set(230.0f * side, 0.05f, 0.55f, inv);
            v.res[1].set(870.0f * side, 0.025f, 0.45f, inv);
            v.res[2].set(2350.0f * side, 0.014f, 0.50f, inv);
            v.res[3].set(4900.0f * side, 0.007f, 0.40f, inv);
        }
        f.waveB = Wave::Click;
        f.hzB = hz;
        f.ampB = 0.25f;
        f.waveA = Wave::Pulse;
        f.hzA = hz;
        f.ampA = 0.30f;
        f.body = true;
        f.noise = 0.05f;
        f.noiseCut = 1200.0f;
        return;
    }
    // Dot matrix printer: needles hit paper at the column rate (the key), text
    // decides which columns; then carriage return and line feed.
    enum { kPrint, kReturn, kFeed };
    v.left -= now.dt;
    if (v.left <= 0.0f) {
        if (v.fresh) {
            v.res[0].set(480.0f, 0.02f, 0.6f, inv);
            v.res[1].set(1700.0f, 0.012f, 0.55f, inv);
            v.res[2].set(3300.0f, 0.008f, 0.7f, inv);
            v.res[3].set(210.0f, 0.06f, 0.4f, inv);
            v.kind = kFeed;
        }
        if (!on && v.kind != kPrint) { v.finished = true; return; }
        if (v.kind == kFeed) {
            if (!v.fresh && !repeat(v)) return;
            v.kind = kPrint;
            begin(v, 0.35f + 0.55f * rnd(v));
        } else {
            ++v.kind;
            begin(v, v.kind == kReturn ? 0.16f + 0.1f * now.cx : 0.12f);
        }
        v.bits = v.rng.nextU32();
    }
    const float t = v.len - v.left;
    f.body = true;
    if (v.kind == kPrint) {
        const float x = t * 14.0f; // characters per second, in bursts one can hear
        const int c = static_cast<int>(x);
        if (c != v.aux) { v.aux = c; v.c = rnd(v); }
        const bool space = v.c < 0.16f;
        const float ink = space ? 0.0f : 0.45f + 0.55f * v.c;
        f.waveB = Wave::Click;
        f.hzB = std::min(1500.0f, now.hz * (now.cx > 0.6f && v.c > 0.8f ? 2.0f : 1.0f));
        f.ampB = 0.42f * ink;
        f.waveA = Wave::Pulse;
        f.hzA = f.hzB;
        f.ampA = 0.28f * ink;
        f.noise = 0.35f * ink;
        f.noiseHz = f.hzB * 9.0f;
        f.noiseCut = 6000.0f;
    } else if (v.kind == kReturn) { // the head flies back
        const float u = t / v.len;
        f.waveA = Wave::Saw;
        f.hzA = now.hz * semisToRatio(-7.0f + 14.0f * sine(0.5f * u));
        f.ampA = 0.25f * hump(u, 0.1f, 0.2f);
        f.noise = 0.35f * hump(u, 0.2f, 0.2f);
        f.noiseCut = 3000.0f;
    } else {
        f.waveB = Wave::Click;
        f.hzB = 95.0f;
        f.ampB = 0.6f;
    }
}

// --- loose wires ----------------------------------------------------------------------------------

void GizmoEngine::circuits(Voice& v, const Now& now) {
    Frame& f = v.f;
    const float range = p(pRange);
    const bool on = v.release < 0.0f;
    switch (v.gadget) {
    case Gadget::Theremin: {
        // A hand in the air: slides in, finds the note, starts to tremble.
        const float t = v.clock;
        const float in = fall(t * 9.0f);
        v.a += (v.rng.next() - v.a) * now.dt * 3.0f;
        const float ease = clampf((t - 0.3f) * 2.0f, 0.0f, 1.0f);
        const float hand = 5.6f + 0.8f * v.a;
        v.b += hand * now.dt;
        v.b -= static_cast<float>(static_cast<int>(v.b));
        float semis = -4.0f * range * in + (0.12f + 0.5f * now.cx) * ease * sine(v.b) + 0.5f * now.chaos * v.a;
        float amp = std::min(1.0f, t * 14.0f) * (0.88f + 0.12f * sine(v.b + 0.2f));
        if (!on) {
            const float u = v.release * 2.2f;
            if (u >= 1.0f) { v.finished = true; return; }
            semis -= 14.0f * range * u * u;
            amp *= (1.0f - u) * (1.0f - u);
        }
        f.hzA = now.hz * semisToRatio(semis);
        f.hzB = 2.0f * f.hzA;
        f.ampA = amp;
        f.ampB = 0.20f * amp;
        break;
    }
    case Gadget::Saucer: {
        // Hovers over the key; on release it leaves the planet.
        float lift = 0.0f, amp = std::min(1.0f, v.clock * 6.0f), rate = 6.0f;
        if (!on) {
            const float u = v.release * 0.75f;
            if (u >= 1.0f) { v.finished = true; return; }
            lift = 30.0f * u * u;
            rate = 6.0f + 26.0f * u;
            amp = 1.0f - u * u;
        }
        v.a += rate * now.dt;
        v.b += 0.23f * now.dt;
        const float wobble = 5.0f * range * (0.6f + 0.4f * sine(v.b)) * sine(v.a);
        f.hzA = now.hz * semisToRatio(wobble + lift);
        f.hzB = now.hz * semisToRatio(7.02f + lift + 0.7f * wobble * now.cx - 1.5f * now.chaos * sine(v.b * 1.7f));
        f.ampA = 0.8f * amp;
        f.ampB = 0.4f * amp;
        f.ring = 0.5f * now.cx * amp;
        break;
    }
    case Gadget::Bent: {
        // A toy keyboard with a wet finger on its board: a short loop that
        // mutates, stutters, starves and screams.
        if (v.fresh) {
            v.count = 3 + dice(v, 3 + static_cast<int>(3.0f * now.cx));
            for (auto& m : v.memo) m = static_cast<std::int8_t>(dice(v, 11));
            v.d = 0.09f + 0.1f * rnd(v);
            v.step = -1;
        }
        v.left -= now.dt;
        if (v.left <= 0.0f) {
            v.kind = rnd(v) < 0.75f * now.chaos ? 1 + dice(v, 5) : 0;
            if (v.kind != 2 || v.step < 0) v.step = (v.step + 1) % v.count; // 2 = stutter
            if (v.step == 0 && rnd(v) < 0.3f + 0.7f * now.chaos) v.memo[static_cast<unsigned>(dice(v, v.count))] = static_cast<std::int8_t>(dice(v, 11));
            v.c = rnd(v);
            begin(v, v.kind == 2 ? 0.25f * v.d : (v.kind == 4 ? 2.5f * v.d : v.d));
        }
        const float u = 1.0f - v.left / v.len;
        float semis = inScale(v.memo[static_cast<unsigned>(v.step)]), amp = u < 0.8f ? 1.0f : 0.0f;
        f.waveA = (v.memo[static_cast<unsigned>(v.step)] & 1) != 0 ? Wave::Pulse : Wave::Square;
        switch (v.kind) {
        case 1: semis -= 30.0f * range * u * u; amp = 1.0f; break;                                     // starved clock
        case 3: semis += 12.0f * static_cast<float>(static_cast<int>(u * 5.0f) % 3); break;            // address line
        case 4: semis += 0.6f * sine(u * 13.0f); amp = 1.0f; break;                                    // stuck note
        case 5: f.noise = 0.7f; f.noiseHz = now.hz * semisToRatio(semis) * 8.0f; amp *= 0.4f; break;   // screaming memory
        default: break;
        }
        if (!on) { // batteries out
            const float w = v.release * 2.6f;
            if (w >= 1.0f) { v.finished = true; return; }
            semis -= 28.0f * w * w;
            amp = 1.0f - w;
        }
        f.hzA = now.hz * semisToRatio(semis);
        f.hzB = now.hz * (1.0f + 3.0f * v.c);
        f.waveB = Wave::Square;
        f.ampA = 0.8f * amp;
        f.ring = v.kind != 0 ? 0.7f * now.cx * amp : 0.0f;
        f.hard = true;
        break;
    }
    default: { // Computer: lamps blink, tones follow them.
        v.left -= now.dt;
        if (v.left <= 0.0f) {
            if (!on) { v.finished = true; return; }
            ++v.step;
            begin(v, 0.105f * (rnd(v) < 0.4f * now.cx ? 0.5f : 1.0f));
            v.kind = rnd(v) < 0.12f + 0.2f * now.chaos ? 0 : 1; // rests
            v.a = inScale(dice(v, 6 + static_cast<int>(9.0f * now.cx)));
            v.b = inScale(dice(v, 12)) + 12.0f;
            v.aux = v.rng.nextU32() >> 30;
            if (v.step == 1) { v.a = 0.0f; v.kind = 1; }
        }
        const float u = 1.0f - v.left / v.len;
        const float amp = v.kind == 0 ? 0.0f : fall(2.2f * u) * hump(u, 0.02f, 0.1f);
        f.waveA = v.aux == 0 ? Wave::Square : Wave::Sine;
        f.hzA = now.hz * semisToRatio(v.a);
        f.hzB = now.hz * semisToRatio(v.b);
        f.ampA = (v.aux == 0 ? 0.6f : 1.0f) * amp;
        f.ampB = v.aux >= 2 ? 0.5f * now.cx * amp : 0.0f;
        f.noise = u < 0.05f ? 0.25f * now.chaos : 0.0f; // relay
        break;
    }
    }
}

// --- audio ------------------------------------------------------------------------------------------

void GizmoEngine::addTone(Tone& t, float* out, unsigned n) {
    float a = t.amp.value;
    const float da = t.amp.inc;
    std::uint32_t phase = t.phase;
    PhaseInc f;
    f.inc = t.inc;
    f.rinc = t.rinc;
    const std::uint32_t di = static_cast<std::uint32_t>(t.dInc);
    switch (t.wave) {
    case Wave::Sine:
        for (unsigned i = 0; i < n; ++i) { a += da; out[i] += a * sinPhase(phase); f.inc += di; phase += f.inc; }
        break;
    case Wave::Triangle:
        for (unsigned i = 0; i < n; ++i) { a += da; out[i] += a * triangle(phase); f.inc += di; phase += f.inc; }
        break;
    case Wave::Square:
        for (unsigned i = 0; i < n; ++i) { a += da; out[i] += 0.62f * a * blepPulse(phase, 0x80000000u, f); f.inc += di; phase += f.inc; }
        break;
    case Wave::Pulse:
        for (unsigned i = 0; i < n; ++i) { a += da; out[i] += 0.72f * a * blepPulse(phase, 0x38000000u, f); f.inc += di; phase += f.inc; }
        break;
    case Wave::Saw:
        for (unsigned i = 0; i < n; ++i) { a += da; out[i] += 0.85f * a * blepSaw(phase, f); f.inc += di; phase += f.inc; }
        break;
    case Wave::Click: // one impulse per turn, shared by the two nearest samples
        for (unsigned i = 0; i < n; ++i) {
            a += da;
            f.inc += di;
            phase += f.inc;
            float x = t.carry;
            t.carry = 0.0f;
            if (phase < f.inc) {
                const float late = std::min(1.0f, static_cast<float>(phase) * f.rinc);
                x += late * a;
                t.carry = (1.0f - late) * a;
            }
            out[i] += 4.0f * x;
        }
        break;
    }
    t.amp.value = a;
    t.phase = phase;
    t.inc = f.inc;
}

void GizmoEngine::voiceRender(unsigned index, float* l, float* r, unsigned n) {
    Voice& v = voices_[index];
    float a[kTick] = {}, b[kTick] = {}, x[kTick] = {}, exciter[kTick] = {};
    const auto live = [](const Ramp& q) { return q.value != 0.0f || q.inc != 0.0f; };
    const auto skip = [n](Tone& t) { // silent oscillators keep their phase running, to the bit
        const std::uint32_t d = static_cast<std::uint32_t>(t.dInc);
        t.phase += t.inc * n + d * (n * (n + 1u) / 2u);
        t.inc += d * n;
    };
    std::uint32_t pa = v.toneA.phase, ia = v.toneA.inc, pb = v.toneB.phase, ib = v.toneB.inc;
    if (live(v.toneA.amp)) addTone(v.toneA, a, n); else skip(v.toneA);
    const bool clicks = v.toneB.wave == Wave::Click;
    if (live(v.toneB.amp)) addTone(v.toneB, clicks ? exciter : b, n); else skip(v.toneB);
    if (live(v.toneC.amp)) addTone(v.toneC, x, n); else skip(v.toneC);
    if (live(v.ring)) {
        // Two square-ish carriers multiplied: only the product, at full level.
        const std::uint32_t da = static_cast<std::uint32_t>(v.toneA.dInc), db = static_cast<std::uint32_t>(v.toneB.dInc);
        for (unsigned i = 0; i < n; ++i) {
            x[i] += v.ring.next() * triangle(pa) * triangle(pb) * 1.5f;
            ia += da;
            ib += db;
            pa += ia;
            pb += ib;
        }
    }
    const bool hiss = live(v.hiss);
    if (live(v.noise) || hiss) {
        std::uint32_t phase = v.noisePhase;
        float held = v.held01, lp = v.noiseLp;
        for (unsigned i = 0; i < n; ++i) {
            const std::uint32_t before = phase;
            phase += v.noiseInc;
            if (phase < before) held = v.air.next();
            lp += (held - lp) * v.noiseCoef;
            x[i] += lp * v.noise.next();
            if (hiss) exciter[i] += lp * v.hiss.next();
        }
        v.noisePhase = phase;
        v.held01 = held;
        v.noiseLp = lp;
    }
    if (v.hit != 0.0f) { exciter[0] += 4.0f * v.hit; v.hit = 0.0f; }
    if (v.f.body)
        for (Ringer& q : v.res)
            if (q.g != 0.0f || std::fabs(q.y1) + std::fabs(q.y2) > 1.0e-5f)
                for (unsigned i = 0; i < n; ++i) x[i] += q.process(exciter[i]);
    const float pl = 1.0f - std::max(0.0f, v.pan), pr = 1.0f + std::min(0.0f, v.pan);
    for (unsigned i = 0; i < n; ++i) {
        v.tone += (a[i] + b[i] + x[i] - v.tone) * v.color.next();
        const float s = v.tone * v.env.next();
        l[i] += s * pl;
        r[i] += s * pr;
    }
}

void GizmoEngine::onBus(float* l, float* r, unsigned n) {
    if (ringMix_.value > 0.001f || ringMix_.inc > 0.0f)
        for (unsigned i = 0; i < n; ++i) {
            const float m = ringMix_.next(), c = 1.0f - m + m * 1.4f * sinPhase(ringPhase_);
            ringPhase_ += ringInc_;
            l[i] *= c;
            r[i] *= c;
        }
    for (unsigned i = 0; i < n; ++i) {
        const float g = drive_.next();
        l[i] = satCubic(l[i] * g) * driveComp_;
        r[i] = satCubic(r[i] * g) * driveComp_;
    }
    if (crushOn_) {
        // Cheap converter: few steps, slow clock.
        for (unsigned i = 0; i < n; ++i) {
            const std::uint32_t before = crushPhase_;
            crushPhase_ += crushInc_;
            if (crushInc_ == 0u || crushPhase_ < before) {
                const float a = l[i] * steps_, b = r[i] * steps_;
                heldL_ = static_cast<float>(static_cast<std::int32_t>(a + (a < 0.0f ? -0.5f : 0.5f))) * invSteps_;
                heldR_ = static_cast<float>(static_cast<std::int32_t>(b + (b < 0.0f ? -0.5f : 0.5f))) * invSteps_;
            }
            l[i] = heldL_;
            r[i] = heldR_;
        }
    }
    float* out[2] = {l, r};
    const Ramp honk = honk_;
    for (unsigned c = 0; c < 2; ++c) {
        Ramp h = honk;
        for (unsigned i = 0; i < n; ++i) {
            const float y = boxHp_[c].process(out[c][i], SvfMode::Hp);
            boxPeak_[c].tick(y);
            out[c][i] = boxLp_[c].process(y + h.next() * boxPeak_[c].bp, SvfMode::Lp);
        }
        honk_ = h;
    }
}

} // namespace zero
