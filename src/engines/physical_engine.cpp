#include "engines/physical_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

namespace {

enum Exciter { kStrike, kMallet, kPick, kBowed, kBlown };

// Modes of a circular membrane: zeros of the Bessel functions relative to the
// first, and where they move when the centre is loaded (as a tabla's patch
// does: nearly harmonic). `m` = nodal diameters, which decides how the strike
// position excites them.
constexpr float kHeadIdeal[16] = {1.0f, 1.593f, 2.136f, 2.295f, 2.653f, 2.917f, 3.155f, 3.500f, 3.598f, 3.647f, 4.059f, 4.131f, 4.230f, 4.601f, 4.610f, 4.903f};
constexpr float kHeadLoaded[16] = {1.0f, 2.0f, 3.0f, 3.01f, 4.0f, 3.99f, 5.0f, 5.02f, 4.98f, 6.0f, 6.03f, 7.0f, 5.97f, 7.04f, 8.0f, 6.96f};
constexpr std::uint8_t kHeadM[16] = {0, 1, 2, 0, 3, 1, 4, 2, 0, 5, 3, 6, 1, 4, 7, 2};

// Bodies: resonance frequencies at SIZE 0.5, decay of the lowest, level fall per mode.
struct Body { float hz[12]; float t60, damp, fall; };
constexpr Body kBodies[5] = {
    /* BOX    */ {{126, 212, 338, 455, 640, 873, 1150, 1520, 1990, 2560, 3270, 4180}, 0.11f, 0.86f, 0.90f},
    /* GUITAR */ {{101, 193, 224, 388, 436, 585, 822, 1090, 1480, 2060, 2850, 3820}, 0.20f, 0.84f, 0.88f},
    /* SHELL  */ {{84, 151, 229, 312, 418, 547, 713, 952, 1310, 1790, 2420, 3350}, 0.32f, 0.86f, 0.84f},
    /* PLATE  */ {{214, 347, 523, 791, 1127, 1571, 2113, 2789, 3517, 4327, 5231, 6299}, 1.70f, 0.93f, 0.95f},
    /* TUBE   */ {{110, 331, 549, 772, 988, 1212, 1428, 1653, 1868, 2094, 2310, 2532}, 0.35f, 0.88f, 0.86f},
};

// DaisySP's stiffness law: below 0.25 the partials are squeezed, up to 0.3
// harmonic, above that stretched.
float stiffness(float s) {
    if (s < 0.25f) return -(0.25f - s) * 0.25f;
    if (s < 0.3f) return 0.0f;
    if (s < 0.9f) return (s - 0.3f) / 0.6f;
    s = (s - 0.9f) * 10.0f;
    return 1.5f - 0.5f * sinTurnsBipolar(0.25f - 0.5f * s * s); // 1.5 - cos(pi s^2) / 2
}

} // namespace

PhysicalEngine::PhysicalEngine() : VaEngineBase("physical", "PHYSICAL", EngineCategory::Physical, kVoices) {
    using namespace phys_param;
    info_.tagline = "STRUCK BOWED BLOWN";
    info_.minSampleRate = info_.maxSampleRate = 44100.0; // tunings and tests are made for this rate only

    section("OBJECT");
    model_ = addEnum(kModel, "MODEL", {"MODAL", "MEMB", "STRING"}, 0);
    structure_ = add(kStructure, "STRUCTURE", 0.0f, 1.0f, 0.5f);
    position_ = add(kPosition, "POSITION", 0.0f, 1.0f, 0.5f);
    harm_ = add(kHarm, "HARM", 0.0f, 1.0f, 0.5f);
    tune_ = add(kTune, "TUNE", -24.0f, 24.0f, 0.0f, "st");

    section("EXCITER");
    exciter_ = addEnum(kExciter, "EXCITER", {"STRIKE", "MALLET", "PICK", "BOW", "BREATH"}, 0);
    accent_ = add(kAccent, "STRIKE", 0.0f, 1.0f, 0.5f);
    hardness_ = add(kHardness, "HARDNESS", 0.0f, 1.0f, 0.5f);
    noise_ = add(kNoise, "NOISE", 0.0f, 1.0f, 0.0f);
    bow_ = add(kBow, "BOW", 0.0f, 1.0f, 0.0f);
    attack_ = addExp(kAttack, "ATTACK", 0.005f, 3.0f, 0.08f, "s");
    bend_ = add(kBend, "BEND", -12.0f, 24.0f, 0.0f, "st");
    bendTime_ = addExp(kBendTime, "BEND TIME", 0.01f, 1.0f, 0.06f, "s");

    section("DAMPING");
    brightness_ = add(kBrightness, "BRIGHTNESS", 0.0f, 1.0f, 0.6f);
    decay_ = add(kDecay, "DECAY", 0.0f, 1.0f, 0.5f);
    release_ = addExp(kRelease, "RELEASE", 0.03f, 12.0f, 0.5f, "s");

    section("BODY");
    bodyP_ = addEnum(kBody, "BODY", {"OFF", "BOX", "GUITAR", "SHELL", "PLATE", "TUBE"}, 0);
    bodyAmount_ = add(kBodyAmount, "BODY AMT", 0.0f, 1.0f, 0.5f);
    bodySizeP_ = add(kBodySize, "BODY SIZE", 0.0f, 1.0f, 0.5f);
    width_ = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.3f);

    section("MOTION");
    motorP_ = add(kMotor, "MOTOR", 0.0f, 1.0f, 0.0f);
    motorRate_ = addExp(kMotorRate, "MOTOR RATE", 0.2f, 12.0f, 5.0f, "Hz");
    vibrato_ = add(kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);

    section("OUT");
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    aliasMacro(kMacroBrightness, "BRIGHTNESS", kBrightness);
    aliasMacro(kMacroDecay, "DECAY", kDecay);
    aliasMacro(kMacroStructure, "STRUCTURE", kStructure);
    aliasMacro(kMacroAccent, "STRIKE", kAccent);
}

bool PhysicalEngine::onInitialize() {
    pluckNoise_.build();
    body_.setCount(kBodyModes);
    return true;
}

void PhysicalEngine::onReset() {
    motor_.reset();
    vib_.reset();
    vibValue_ = 0.0f;
    motorL_.snap(1.0f);
    motorR_.snap(1.0f);
    dry_.snap(1.0f);
    wet_.snap(0.0f);
    tick_ = 0;
    body_.reset();
    bodyType_ = -1;
}

void PhysicalEngine::voiceKill(unsigned i) {
    Voice& v = v_[i];
    v.bank.reset();
    v.string.reset();
    v.used = v.gate = v.exciting = false;
    v.level = v.gather = 0.0f;
    v.rng.seed(5000 + i * 31);
}

// Another object cannot take over a ringing one: silence it.
void PhysicalEngine::onParameter(unsigned index) {
    if (index == model_)
        for (unsigned i = 0; i < kVoices; ++i) voiceKill(i);
}

// Corner of the exciter's low-pass in harmonics of the note: DaisySP's law for
// brightness (one to about eleven), opened or closed by the hardness.
float PhysicalEngine::strikeTone(const Voice& v) const {
    const float acc = target(accent_) + v.vel * (1.0f - target(accent_));
    const float b = target(brightness_) + 0.25f * acc * (1.0f - target(brightness_));
    const float hard = target(hardness_) - 0.5f + 0.3f * (v.vel - 0.7f);
    return 2.0f * exp2Fast((b * (2.0f - b) - 0.5f) * 5.0f + 3.0f * hard);
}

void PhysicalEngine::voiceStart(unsigned i, int note, float velocity, bool) {
    Voice& v = v_[i];
    const bool string = pi(model_) == 2;
    v.note = static_cast<float>(note);
    v.vel = velocity;
    v.gate = true;
    v.age = 0;
    v.bend = 1.0f;
    v.vibFade = 0.0f;
    if (!v.used) {
        v.fresh = true;
        v.bowEnv = 0.0f;
        v.bow.snap(0.0f);
        v.tone.reset();
        v.level = v.gather = v.lastSaw = 0.0f;
        v.sawPh = 0;
        if (string) v.string.reset();
    }
    v.used = true;

    const float hard = clampf(target(hardness_) + 0.35f * (velocity - 0.7f), 0.0f, 1.0f);
    const int kind = pi(exciter_);
    v.impulse = v.pulseAmp = 0.0f;
    v.pulsePh = 1.0f;
    v.pluck.left = 0;
    const float period = sampleRate() / noteToHz(v.note + target(tune_));
    // Bandwidth the exciter tone lets through on a string (fraction of the
    // spectrum): dull and bright strokes should be equally loud.
    const float band = clampf(5.2f * strikeTone(v) / period, 0.004f, 1.0f);
    // Plucked close to its end a string moves less; give part of it back.
    const float edge = clampf(1.0f - (0.04f + 0.92f * target(position_)) * 3.0f, 0.0f, 1.0f);
    const float reach = 1.0f + 1.1f * edge * edge;
    if (kind == kStrike || kind == kPick) { // a pick is a stroke plus its click
        if (string) { // one period of noise
            v.pluck = pluckNoise_.start(period, (kind == kPick ? 0.36f : 0.42f) * reach / std::sqrt(band), v.rng);
        } else {
            v.impulse = kind == kPick ? 0.85f : 1.0f;
        }
    } else if (kind == kMallet) {
        // Raised cosine, 0.25 to 8 ms of contact, but never longer than half a
        // period so that the note itself is always excited.
        const float n = std::max(2.0f, std::min(0.00025f * exp2Fast(5.0f * (1.0f - hard)) * sampleRate(), 0.5f * period));
        v.pulsePh = 0.0f;
        v.pulseInc = 1.0f / n;
        // Same energy per period on a string, unit area for the modes.
        v.pulseAmp = string ? reach * std::min(0.39f * v.pulseInc * std::sqrt(period / std::min(1.5f * v.pulseInc, 0.6f * band)), 4.0f) : v.pulseInc;
    }
    // Attack noise: always there for the pick, optional for the others.
    const float amount = kind == kPick ? 0.35f + 0.65f * p(noise_) : p(noise_) * p(noise_);
    v.noiseEnv = amount * (string ? std::min((kind == kPick ? 0.105f : 0.03f) * std::sqrt(period / band), 4.0f) : (kind == kPick ? 0.30f : 0.11f));
    v.noiseFall = exp2Fast(-9.97f / ((kind == kPick ? 0.006f : 0.030f) * sampleRate()));
    v.exciting = true;
}

// Frequencies, decays and levels of the partials. Runs at a strike and every
// 64 samples while the voice sounds.
void PhysicalEngine::setModes(Voice& v, float f, bool strike) {
    const float acc = p(accent_) + v.vel * (1.0f - p(accent_));
    const float b = p(brightness_) + 0.25f * acc * (1.0f - p(brightness_));
    const float damping = 1.0f - p(decay_);
    const float d = damping + 0.25f * acc * (1.0f - damping);
    const bool head = pi(model_) == 1;
    const float s = head ? 0.0f : p(structure_);
    // Q of the lowest mode, 500 * 2^(13.28 d), as a decay time, and how much
    // faster each following mode decays.
    const float bb = b * (1.0f - 0.3f * s) * (1.0f - 0.3f * d);
    const float loss = bb * (2.0f - bb) * 0.85f + 0.15f;
    float t60 = std::min(1100.0f * exp2Fast(13.28f * d), 30.0f * sampleRate());
    const float rel = p(release_) * sampleRate();
    const float stiff0 = stiffness(s);
    const float pos = p(position_);

    // Level of the partials: the exciter's low-pass, twice over, more top with
    // brightness and hardness.
    const float cut = std::min(strikeTone(v), 0.42f / f);

    const unsigned count = head ? kHeadModes : kBarModes;
    v.bank.setCount(count);
    float stretch = 1.0f, stiff = stiff0, power = 1.0e-6f;
    float gain[kBarModes];
    float ratio[kBarModes];
    float w[8];
    if (head) { // m = 0 is loud in the centre, the others towards the rim
        const float rim = std::min(1.0f, 1.5f * pos);
        w[0] = 1.0f - 0.6f * pos;
        w[1] = rim;
        for (unsigned k = 2; k < 8; ++k) w[k] = w[k - 1] * rim;
    }
    for (unsigned i = 0; i < count; ++i) {
        float r, g;
        if (head) {
            r = lerp(kHeadIdeal[i], kHeadLoaded[i], p(harm_));
            g = w[kHeadM[i]] / (0.5f + 0.5f * r);
        } else {
            r = static_cast<float>(i + 1) * stretch;
            stretch += stiff;
            stiff *= stiff < 0.0f ? 0.93f : 0.98f;
            const std::uint32_t node = static_cast<std::uint32_t>(pos * 65535.0f) * i; // turns, Q16
            g = sinPhase((node << 16) + 0x40000000u) * exp2Fast(-0.22f * static_cast<float>(i > 5 ? 5 : i));
        }
        ratio[i] = r;
        const float x = 1.0f + r * r / (cut * cut);
        g *= (1.0f - std::min(1.0f, 2.0f * f * r)) / (x * x);
        if (f * r >= 0.49f) g = 0.0f;
        gain[i] = g;
        power += g * g;
    }
    // Every object, position and brightness at a comparable level.
    v.norm = 0.37f / std::sqrt(power);
    for (unsigned i = 0; i < count; ++i) {
        const float fr = f * ratio[i];
        float t = std::max(t60, 60.0f);
        if (!v.gate) t = std::min(t, rel / std::sqrt(ratio[i])); // the damper takes the high partials first
        v.bank.setMode(i, std::min(fr, 0.49f), fr >= 0.49f ? 0.0f : t, gain[i]);
        t60 *= loss;
    }
    if (strike || v.fresh) { v.toneHz = cut * f * sampleRate(); v.toneRes = 0.2f; }
}

void PhysicalEngine::setString(Voice& v, float f, bool strike) {
    const float acc = p(accent_) + v.vel * (1.0f - p(accent_));
    const float b = p(brightness_) + 0.25f * acc * (1.0f - p(brightness_));
    const float d = 1.0f - p(decay_);
    const float s = p(structure_);
    // DaisySP's laws: STRUCTURE to buzz or stiffness, and a loss corner of
    // 12 + 60 d^2 + 24 b semitones above the note.
    // (A bridge bent all the way would pull the pitch of long notes.)
    const float curve = s < 0.24f ? (0.24f - s) * (1.0f / 0.24f) : 0.0f, buzz = curve * (1.0f - 0.35f * curve);
    const float stiff = s > 0.26f ? (s - 0.26f) * (1.0f / 0.74f) : 0.0f;
    float corner = semisToRatio(12.0f + 60.0f * d * d + 24.0f * b);
    // On top of it a broadband decay, 0.15 to 24 s, shorter up the keyboard.
    float t60 = 0.15f * exp2Fast(7.3f * d) * exp2Fast((60.0f - v.note) * (1.0f / 36.0f));
    if (!v.gate) { // a finger: everything decays in RELEASE, the top at once
        t60 = std::min(t60, p(release_));
        corner = std::min(corner, 6.0f + 30.0f * p(release_));
    }
    v.string.set(f, corner, t60 * sampleRate(), stiff, buzz, 0.04f + 0.92f * p(position_), kInvTick);
    if (strike || v.fresh) { v.toneHz = clampf(strikeTone(v) * 2.0f * f * sampleRate(), 60.0f, 18000.0f); v.toneRes = 0.0f; }
    v.norm = 1.35f;
}

void PhysicalEngine::updateBody() {
    const int type = pi(bodyP_);
    const float size = p(bodySizeP_);
    if (type == bodyType_ && std::fabs(size - bodySize_) < 1.0e-4f) return;
    if (type != bodyType_) body_.reset();
    bodyType_ = type;
    bodySize_ = size;
    if (type == 0) return;
    const Body& b = kBodies[type - 1];
    const float scale = exp2Fast(1.0f - 2.0f * size);
    float t60 = b.t60 * std::sqrt(1.0f / scale) * sampleRate(), g = 0.5f;
    for (unsigned i = 0; i < kBodyModes; ++i) {
        // Unit gain at resonance before the per-mode level.
        body_.setMode(i, std::min(b.hz[i] * scale * invSampleRate(), 0.45f), t60, g * 13.8f / t60 * ((i & 2u) ? -1.0f : 1.0f));
        t60 *= b.damp;
        g *= b.fall;
    }
}

void PhysicalEngine::onControl() {
    ++tick_;
    vibValue_ = vib_.tick(5.4f, tickSeconds(), LfoShape::Sine);
    const float m = motor_.tick(p(motorRate_), tickSeconds(), LfoShape::Sine), depth = p(motorP_);
    motorL_.to(1.0f - depth * 0.45f * (1.0f + m), kInvTick);
    motorR_.to(1.0f - depth * 0.45f * (1.0f - m * 0.6f), kInvTick); // the vanes of the two sides are out of phase
    if ((tick_ & 7u) == 1u) updateBody();
    const float amount = pi(bodyP_) == 0 ? 0.0f : p(bodyAmount_);
    dry_.to(1.0f - 0.55f * amount, kInvTick);
    wet_.to(amount * 1.1f, kInvTick);
}

void PhysicalEngine::voiceControl(unsigned i) {
    Voice& v = v_[i];
    const float dt = tickSeconds();
    const int model = pi(model_), kind = pi(exciter_);
    const bool strike = v.age == 0;
    v.bend *= 1.0f - 5.0f * dt / (5.0f * dt + p(bendTime_));
    v.vibFade = std::min(1.0f, v.vibFade + dt * 2.0f);
    const float semis = v.note + p(tune_) + bend() + p(bend_) * v.bend +
                        vibValue_ * (p(vibrato_) * v.vibFade * 0.5f + modWheel() * 0.4f);
    const float hz = clampf(noteToHz(semis), 8.0f, 11000.0f), f = hz * invSampleRate();
    v.inc = hzToInc(hz, invSampleRate());

    // Level of the last tick, smoothed: feeds the bow and ends the voice.
    const float now = std::sqrt(v.gather * kInvTick);
    v.gather = 0.0f;
    v.level += (now - v.level) * (now > v.level ? 0.35f : 0.05f);

    if (model == 2) setString(v, f, strike);
    // Every 4th tick is enough for the bank, staggered so voices do not add up.
    else if (strike || v.fresh || ((tick_ + i) & 3u) == 0) setModes(v, f, strike);

    // Sustained excitation. A bow only pushes while the string is slower than
    // the bow, so its drive falls as the voice reaches its level.
    const bool sustained = kind == kBowed || kind == kBlown;
    const float held = v.gate ? (sustained ? 0.45f + 0.55f * p(bow_) : p(bow_)) : 0.0f;
    const float time = v.gate ? p(attack_) : 0.04f;
    v.bowEnv += (held - v.bowEnv) * (1.0f - exp2Fast(-4.0f * dt / time));
    if (held == 0.0f && v.bowEnv < 1.0e-4f) v.bowEnv = 0.0f;
    // (High notes carry further: about 1.7 dB per octave.)
    const float goal = (model == 2 ? 0.55f * exp2Fast((60.0f - v.note) * (0.28f / 12.0f)) : 0.55f) * v.bowEnv * (0.6f + 0.4f * v.vel + 0.4f * pressure());
    v.bow.to(goal > 1.0e-5f ? v.bowEnv * clampf(3.0f * (goal - v.level) / goal, 0.0f, 1.0f) : 0.0f, kInvTick);

    const float amp = v.vel * (0.35f + 0.65f * v.vel);
    const float out = amp * p(volume_) * v.norm;
    if (v.fresh || strike) v.gain.snap(out); // the object is silent or being struck: no ramp needed
    else v.gain.to(out, kInvTick);
    const float w = p(width_) * 0.8f * clampf((v.note - 60.0f) * (1.0f / 30.0f), -1.0f, 1.0f);
    v.pan[0] = 1.0f - w * 0.5f;
    v.pan[1] = 1.0f + w * 0.5f;

    ++v.age;
    v.fresh = false;
    const bool busy = v.exciting || v.bowEnv > 0.0f;
    if (busy) v.tone.set(v.toneHz, v.toneRes, invSampleRate(), kInvTick); // its ramps last one tick
    const bool ringing = model == 2 ? v.level > 3.0e-5f || v.age < 60u : v.bank.ringing();
    if (!busy && !ringing) v.used = false;
}

// One chunk of excitation, low-passed by the exciter tone. False = silence.
bool PhysicalEngine::renderExciter(Voice& v, float* x, unsigned n) {
    const bool bowing = v.bow.value > 1.0e-6f || v.bow.inc > 0.0f;
    if (!v.exciting && !bowing) { v.bow.value += v.bow.inc * static_cast<float>(n); return false; }
    for (unsigned k = 0; k < n; ++k) x[k] = 0.0f;
    x[0] += v.impulse;
    v.impulse = 0.0f;
    if (v.pulsePh < 1.0f) {
        for (unsigned k = 0; k < n && v.pulsePh < 1.0f; ++k) {
            x[k] += v.pulseAmp * (1.0f - sinTurnsBipolar(v.pulsePh < 0.75f ? v.pulsePh + 0.25f - (v.pulsePh > 0.25f ? 1.0f : 0.0f) : v.pulsePh - 0.75f));
            v.pulsePh += v.pulseInc;
        }
    }
    for (unsigned k = 0; k < n && v.pluck.left > 0; ++k) x[k] += v.pluck.next();
    if (v.noiseEnv > 1.0e-5f) {
        for (unsigned k = 0; k < n; ++k) { x[k] += v.rng.next() * v.noiseEnv; v.noiseEnv *= v.noiseFall; }
    } else v.noiseEnv = 0.0f;
    if (bowing) {
        const bool string = pi(model_) == 2;
        const float scale = string ? 0.25f : 0.06f;
        if (pi(exciter_) == kBlown) {
            // Air: noise that pulses with the note.
            for (unsigned k = 0; k < n; ++k) {
                x[k] += v.rng.next() * (0.75f + 0.65f * sinPhase(v.sawPh)) * v.bow.next() * scale * 2.4f;
                v.sawPh += v.inc;
            }
        } else {
            // Stick and slip: a saw's jump once per period, with some grit.
            PhaseInc inc;
            inc.inc = v.inc;
            inc.rinc = 1.0f / static_cast<float>(v.inc);
            // A pulse per period: long strings need stronger ones.
            const float push = 2.0f * scale * (string ? std::sqrt(4294967296.0f * inc.rinc * 0.01f) : 1.0f);
            for (unsigned k = 0; k < n; ++k) {
                const float saw = blepSaw(v.sawPh, inc);
                v.sawPh += v.inc;
                x[k] += ((v.lastSaw - saw) + v.rng.next() * 0.12f) * v.bow.next() * push;
                v.lastSaw = saw;
            }
        }
    }
    for (unsigned k = 0; k < n; ++k) { v.tone.tick(x[k]); x[k] = v.tone.lp; }
    v.exciting = v.pulsePh < 1.0f || v.pluck.left > 0 || v.noiseEnv > 0.0f || std::fabs(v.tone.lp) > 1.0e-5f || std::fabs(v.tone.bp) > 1.0e-5f;
    return true;
}

void PhysicalEngine::voiceRender(unsigned i, float* outL, float* outR, unsigned n) {
    Voice& v = v_[i];
    float x[kTick];
    const bool driven = renderExciter(v, x, n);
    if (pi(model_) == 2) {
        float y[kTick], z[kTick];
        v.string.process(driven ? x : nullptr, y, z, n);
        const float w = p(width_) * 0.6f; // the second pickup goes to the sides only: mono-safe
        float sum = 0.0f;
        for (unsigned k = 0; k < n; ++k) {
            sum += y[k] * y[k];
            const float g = v.gain.next(), side = z[k] * w;
            outL[k] += (y[k] + side) * g * v.pan[0];
            outR[k] += (y[k] - side) * g * v.pan[1];
        }
        v.gather += sum;
        return;
    }
    float a[kTick] = {}, b[kTick] = {};
    v.bank.process(driven ? x : nullptr, a, b, n);
    // Even partials to one side, odd to the other: a wide object, mono-safe.
    const float w = p(width_) * 0.7f;
    float sum = 0.0f;
    for (unsigned k = 0; k < n; ++k) {
        const float mid = a[k] + b[k], side = (a[k] - b[k]) * w;
        sum += mid * mid;
        const float g = v.gain.next();
        outL[k] += (mid + side) * g * v.pan[0];
        outR[k] += (mid - side) * g * v.pan[1];
    }
    v.gather += sum * v.norm * v.norm * 3.2f; // same scale as a string
}

void PhysicalEngine::onBus(float* l, float* r, unsigned n) {
    if (wet_.value > 1.0e-5f || wet_.inc > 0.0f || body_.ringing()) {
        float in[kTick], a[kTick] = {}, b[kTick] = {};
        const bool on = bodyType_ > 0;
        for (unsigned k = 0; k < n; ++k) in[k] = 0.5f * (l[k] + r[k]);
        if (on) body_.process(in, a, b, n);
        const float w = p(width_);
        for (unsigned k = 0; k < n; ++k) {
            const float mid = a[k] + b[k], side = (a[k] - b[k]) * w, d = dry_.next(), g = wet_.next();
            l[k] = l[k] * d + (mid + side) * g;
            r[k] = r[k] * d + (mid - side) * g;
        }
    } else {
        for (unsigned k = 0; k < n; ++k) { dry_.next(); wet_.next(); }
    }
    for (unsigned k = 0; k < n; ++k) { l[k] *= motorL_.next(); r[k] *= motorR_.next(); }
}

} // namespace zero
