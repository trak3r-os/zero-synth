#include "engines/brown_engine.h"

#include <algorithm>

namespace zero {

using namespace dsp;
namespace bp = brown_param;

namespace {
enum P : unsigned {
    pPressure, pLength, pTrigger, pPush, pSputter, pSag, pFinale, pVelocity,
    pTightness, pFlap, pSqueeze, pSqueezePitch, pDamping,
    pPlay, pGlide, pOctave, pWobble,
    pWetness, pBubbles, pLeak, pLeakTone,
    pCheeks, pFlesh, pTube, pBrass,
    pSeat, pSeatMix, pWidth, pTone, pVolume
};

constexpr float kShortest = 0.07f;    // seconds: a trigger this short still gives a complete note
constexpr float kFinaleAir = 0.16f;   // the last part of the reservoir is the finale
constexpr float kMinnaert = 3.26f;    // Hz * m: frequency of an air bubble in water times its radius
constexpr float kNominalFlow = 1.9f;  // mean valve flow at unit pressure
constexpr float kVoiceGain = 0.052f;
constexpr float kTurn = 1.0f / 4294967296.0f; // phase accumulator to turns
} // namespace

BrownEngine::BrownEngine() : VaEngineBase("brown", "BROWN TROMBONE", EngineCategory::Simulation, kVoices) {
    info_.tagline = "Wind from within";
    section("WIND");
    add(bp::kPressure, "PRESSURE", 0.0f, 1.0f, 0.6f);
    addExp(bp::kLength, "LENGTH", 0.08f, 16.0f, 3.0f, "s");
    addEnum(bp::kTrigger, "TRIGGER", {"GATE", "ONE SHOT", "ENDLESS"}, 0);
    addExp(bp::kPush, "PUSH", 0.002f, 1.5f, 0.012f, "s");
    add(bp::kSputter, "SPUTTER", 0.0f, 1.0f, 0.2f);
    add(bp::kSag, "SAG", -12.0f, 24.0f, 3.0f, "st");
    addEnum(bp::kFinale, "FINALE", {"RANDOM", "SQUEAK", "FLUTTER", "CLEAN"}, 0);
    add(bp::kVelocity, "VELOCITY", 0.0f, 1.0f, 0.6f);
    section("VALVE");
    add(bp::kTightness, "TIGHTNESS", 0.0f, 1.0f, 0.55f);
    add(bp::kFlap, "FLAP", 0.0f, 1.0f, 0.25f);
    add(bp::kSqueeze, "SQUEEZE", 0.0f, 1.0f, 0.2f);
    add(bp::kSqueezePitch, "SQZ PITCH", -12.0f, 24.0f, 7.0f, "st");
    add(bp::kDamping, "DAMPING", 0.0f, 1.0f, 0.35f);
    section("PLAY");
    addEnum(bp::kPlay, "PLAY", {"POLY", "MONO", "SLIDE"}, 0);
    add(bp::kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");
    addEnum(bp::kOctave, "OCTAVE", {"-3", "-2", "-1", "0", "+1", "+2"}, 3);
    add(bp::kWobble, "WOBBLE", 0.0f, 1.0f, 0.2f);
    section("JUICE");
    add(bp::kWetness, "WETNESS", 0.0f, 1.0f, 0.2f);
    addExp(bp::kBubbles, "BUBBLES", 1.0f, 16.0f, 4.0f, "mm");
    add(bp::kLeak, "LEAK", 0.0f, 1.0f, 0.2f);
    addExp(bp::kLeakTone, "LEAK TONE", 400.0f, 9000.0f, 2200.0f, "Hz");
    section("BODY");
    add(bp::kCheeks, "CHEEKS", 0.0f, 1.0f, 0.5f);
    add(bp::kFlesh, "FLESH", 0.0f, 1.0f, 0.4f);
    add(bp::kTube, "TUBE", 0.0f, 1.0f, 0.0f);
    add(bp::kBrass, "BRASS", 0.0f, 1.0f, 0.4f);
    section("PLACE");
    addEnum(bp::kSeat, "SEAT", {"DRY", "WOOD", "SOFA", "BATH", "TOILET", "BIN", "CHURCH"}, 1);
    add(bp::kSeatMix, "SEAT MIX", 0.0f, 1.0f, 0.35f);
    add(bp::kWidth, "WIDTH", 0.0f, 1.0f, 0.4f);
    addExp(bp::kTone, "TONE", 500.0f, 18000.0f, 14000.0f, "Hz");
    add(bp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "TIGHTNESS", bp::kTightness);
    aliasMacro(22, "FLAP", bp::kFlap);
    aliasMacro(23, "WETNESS", bp::kWetness);
    aliasMacro(24, "LENGTH", bp::kLength);
}

bool BrownEngine::onInitialize() {
    for (auto& bore : bores_) bore.prepare(static_cast<unsigned>(0.062f * sampleRate())); // one period of 16 Hz
    room_.prepare(sampleRate());
    return true;
}

void BrownEngine::onReset() {
    if (cold_) { // a real reset(), not just silence: renders repeat from here
        for (unsigned v = 0; v < kVoices; ++v) {
            voices_[v] = Voice{};
            voices_[v].bell.setHz(950.0f, invSampleRate());
            voices_[v].rng.seed(v * 7919u + 17u);
        }
        hissBand_ = spit_ = creakBody_ = SvfFilter{};
        for (auto& side : cheek_) for (auto& f : side) f = SvfFilter{};
        nextBubble_ = 0;
        creakHz_ = 300.0f;
        creakDrift_ = creakPhase_ = creakInc_ = vibratoValue_ = 0.0f;
        noise_.seed(3);
        chance_.seed(11);
        vibrato_ = 0;
        cold_ = false;
        lastNote_ = 60.0f;
    }
    std::fill(hiss_, hiss_ + kTick, 0.0f);
    for (Bubble& b : bubbles_) b = Bubble{};
    hissBand_.reset();
    spit_.reset();
    creakBody_.reset();
    for (auto& side : cheek_) for (auto& f : side) f.reset();
    for (unsigned c = 0; c < 2; ++c) { flesh_[c].reset(); tone_[c].reset(); cheekGain_[c].snap(0.0f); }
    spitAmp_.snap(0.0f);
    snap_.snap(1.0f);
    creakAmp_.snap(0.0f);
    spitEnv_ = creakEnv_ = 0.0f;
    room_.reset();
}

float BrownEngine::reservoir() const {
    float most = 0.0f;
    for (const Voice& o : voices_) if (o.active) most = std::max(most, o.air);
    return most;
}

// --- voices --------------------------------------------------------------------

void BrownEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& o = voices_[v];
    o.targetNote = static_cast<float>(note) + 12.0f * static_cast<float>(pi(pOctave) - 3);
    const bool sliding = pi(pPlay) != 0 || p(pGlide) > 0.002f;
    if (!o.active) {
        o.valve.reset();
        o.canal = o.area = o.last = o.boreOut = 0.0f;
        bores_[v].clear();
        o.bell.reset();
        o.trim = 1.0f;
        o.supply.snap(0.0f);
        o.leak.snap(0.0f);
        o.amp.snap(1.0f);
        o.step.snap(0.0f);
        o.note = sliding && p(pGlide) > 0.002f ? lastNote_ : o.targetNote;
        o.slide = 0.0f;
        o.wander = o.wanderTarget = 0.0f;
        o.flow = 1.0f;
        o.trembling = o.tremblingTarget = 0.0f;
        o.shut = false;
        o.closeAt = 0.4f;
        o.boreLength.snap(0.0f);
    }
    if (p(pGlide) <= 0.002f) { o.note = o.targetNote; o.slide = 0.0f; }
    lastNote_ = o.targetNote;
    const float amount = p(pVelocity);
    o.force = 1.0f - amount + amount * (0.25f + 0.95f * velocity);
    o.releasing = o.ended = false;
    o.clench = 0.0f;
    if (!legato) {
        o.age = 0.0f;
        if (!o.active) o.push = 0.0f;
        else o.push *= 0.3f; // an occupied valve is squeezed for an instant: the new note still speaks
        o.valve.nudge(0.02f * o.force);
        o.burst = 1.0f;
        const int finale = pi(pFinale);
        o.finaleSign = finale == 0 ? (o.rng.next() < 0.25f ? 1.0f : -1.0f) : finale == 1 ? 1.0f : finale == 2 ? -1.0f : 0.0f;
        // No two notes alike: the flaps never meet in quite the same way.
        o.roughness = 0.5f + 0.5f * o.rng.next();
        startCreak(0.8f * velocity);
    }
    o.air = legato ? std::max(o.air, 0.75f) : 1.0f;
    o.locked = false;
    o.active = true;
    static constexpr float kSeats[kVoices] = {0.0f, -0.7f, 0.7f, -0.35f, 0.35f, 1.0f};
    const float pan = pi(pPlay) != 0 ? 0.0f : 0.6f * p(pWidth) * kSeats[v];
    o.pan[0] = 1.0f - std::max(0.0f, pan);
    o.pan[1] = 1.0f + std::min(0.0f, pan);
    if (o.push == 0.0f) { o.panL.snap(o.pan[0]); o.panR.snap(o.pan[1]); }
}

void BrownEngine::voiceRelease(unsigned v) {
    if (pi(pTrigger) != static_cast<int>(Trigger::OneShot)) voices_[v].releasing = true;
}

void BrownEngine::voiceKill(unsigned v) {
    voices_[v].active = false;
    voices_[v].valve.reset();
    voices_[v].air = 0.0f;
    cold_ = true;
}

void BrownEngine::voiceControl(unsigned v) {
    Voice& o = voices_[v];
    const float dt = tickSeconds();
    o.age += dt;
    o.panL.to(o.pan[0], kInvTick);
    o.panR.to(o.pan[1], kInvTick);

    // Hand on the slide: a critically damped arm, so a glide starts and lands softly.
    const float glide = p(pGlide);
    if (glide > 0.002f) {
        const float w = 5.5f / glide;
        o.slide += (w * w * (o.targetNote - o.note) - 2.0f * w * o.slide) * std::min(dt, 0.5f / w);
        o.note += o.slide * std::min(dt, 0.5f / w);
    } else {
        o.note = o.targetNote;
    }

    // Drift of everything a player does not control: slow, and a nervous one.
    if (o.rng.next() > 1.0f - 9.0f * dt) o.wanderTarget = o.rng.next();
    o.wander += (o.wanderTarget - o.wander) * std::min(1.0f, 7.0f * dt);
    if (o.rng.next() > 1.0f - 60.0f * dt) o.tremblingTarget = o.rng.next();
    o.trembling += (o.tremblingTarget - o.trembling) * std::min(1.0f, 45.0f * dt);

    // Reservoir.
    if (!o.shut) o.flow += (o.flowSum * (kInvTick / kNominalFlow) - o.flow) * 0.02f;
    o.flowSum = 0.0f;
    o.valve.limit();
    if (o.bubble > 0.0f) { // bubbles of the last tick, here so that the order never depends on the block size
        emitBubble(o.bubble, false);
        o.bubble = 0.0f;
    }
    const bool endless = pi(pTrigger) == static_cast<int>(Trigger::Endless);
    if (endless) o.air = 1.0f;
    else if (!o.ended) {
        // Escaping air empties it; a valve that hardly opens still loses some.
        // Scaled so that a forte note of the default patch lasts LENGTH.
        const float loss = 0.55f + 1.6f * std::min(0.8f, o.flow);
        o.air -= dt * loss / p(pLength);
        if (o.air <= 0.0f) { o.air = 0.0f; o.ended = true; }
    }
    o.push += (1.0f - o.push) * std::min(1.0f, dt / (0.35f * p(pPush)));
    if (o.releasing && o.age > kShortest) o.clench = std::min(1.0f, o.clench + dt / 0.055f);
    if (o.clench >= 1.0f) o.ended = true;

    const float wobble = p(pWobble);
    const float full = (0.35f + 0.95f * p(pPressure)) * o.force * (1.0f + 0.5f * pressure());
    // Pressure sags slowly, faster over the last third, and is gone at the end.
    const float left = std::min(1.0f, o.air * 3.0f);
    const float sagged = (0.75f + 0.25f * o.air) * (0.5f + 0.5f * left) * std::min(1.0f, o.air * 40.0f);
    // The air trapped behind a closed valve comes out first: the initial pop.
    const float pop = 1.0f + 0.7f * o.burst;
    o.burst *= 1.0f - std::min(1.0f, dt / 0.03f);
    const float shake = 1.0f + wobble * (0.22f * o.wander + 0.30f * o.trembling);
    const float supply = o.ended ? 0.0f : full * sagged * pop * o.push * shake * (1.0f - 0.75f * o.clench);
    o.supply.to(supply, kInvTick);

    // End of the reservoir: the valve gives up in one of two ways.
    const float last = clampf(1.0f - o.air / kFinaleAir, 0.0f, 1.0f);
    const float squeak = o.finaleSign > 0.0f ? last : 0.0f, flutter = o.finaleSign < 0.0f ? last : 0.0f;

    // Muscle tone.
    const float squeeze = clampf(p(pSqueeze) + modWheel(), 0.0f, 1.0f);
    const float tight = p(pTightness);
    float rest = 0.32f - 0.95f * tight - 0.35f * squeeze;
    rest += (0.25f + 0.1f * wobble) * o.stick; // the film between the flaps, changes every cycle
    // The player always pushes hard enough for the valve to open at all...
    rest = std::max(rest, -0.56f * full);
    // ...and near the end keeps the flaps in reach of what is left.
    if (last > 0.0f) rest = lerp(rest, supply * (squeak > 0.0f ? -0.3f : 0.1f), last);
    rest = lerp(rest, -0.8f * std::max(supply, 0.05f), o.clench);
    FlapValve::Shape& s = o.shape;
    s.rest = rest;
    s.damping = 0.08f + 0.42f * p(pDamping) + 0.10f * squeeze;
    s.wave = 0.35f + 0.75f * tight + 0.8f * squeeze + 0.5f * squeak;
    const float flap = p(pFlap);
    s.skew = clampf(0.62f * flap + 0.12f * flutter + 0.05f * flap * o.wander, 0.0f, 0.66f);
    s.collision = 9.0f + 7.0f * tight;
    o.valve.setShape(s);

    // Pitch.
    const float vib = pressure() * 0.35f * vibratoValue_;
    float note60 = o.note + bend() + vib + wobble * wobble * (2.6f * o.wander + 1.4f * o.trembling) + modWheel() * p(pSqueezePitch);
    note60 -= p(pSag) * (1.0f - sagged) * (1.0f - last * 0.5f);
    note60 += 15.0f * squeak * squeak - 20.0f * flutter * flutter;
    note60 += o.clench * o.clench * (2.0f + 0.35f * std::max(0.0f, p(pSqueezePitch)));
    const float hz = clampf(noteToHz(note60), 6.0f, 0.2f * sampleRate());
    const float perStep = hz * invSampleRate() * 0.5f; // turns per half sample
    o.phaseInc = static_cast<std::uint32_t>(perStep * 4294967296.0f);
    const float load = clampf(rest / std::max(o.canal, 0.05f), -0.65f, 0.7f);
    const float ratio = FlapValve::speedUp(load, s.damping, s.wave, std::min(s.skew, 0.42f));
    o.step.to(std::min(0.42f, kTwoPi * perStep / ratio * o.trim * (1.0f + o.trimKick)), kInvTick);
    if (o.step.value == 0.0f) o.step.snap(o.step.value + o.step.inc * kTick);
    // The change of the flow is what radiates; per radian of the valve it has
    // the same size at every pitch.
    o.slope = 0.5f * kVoiceGain / std::max(1.0e-4f, o.step.value);

    // Canal: with a slow supply the flow empties it down to about half the
    // pressure. When it falls below what the muscle tolerates the valve snaps
    // shut until the canal has filled up again: the sputter.
    const float sputter = std::min(1.0f, p(pSputter) + 0.8f * flutter);
    // At the onset the canal is already loaded: no waiting for the first pop.
    const float fillSeconds = 0.0004f + 0.045f * sputter * (1.0f + 1.2f * flutter) * std::min(1.0f, o.age * 16.0f);
    o.fill = std::min(1.0f, 0.5f * invSampleRate() / fillSeconds);
    const float flowRatio = clampf(o.flow * kNominalFlow / std::max(0.05f, o.canal), 0.4f, 6.0f);
    o.drain = o.fill * std::min(1.0f, sputter * 4.0f) / flowRatio;
    if (o.rng.next() > 1.0f - 24.0f * dt) // the muscle's mind changes a dozen times per second
        o.closeAt = 0.38f + 0.22f * sputter + (0.05f + 0.07f * sputter) * o.rng.next();
    if (sputter > 0.02f && !o.ended) {
        if (!o.shut && o.age > 0.05f && o.canal < o.closeAt * supply) {
            o.shut = true; // reopens with a little pop, each time a bit earlier or later
            o.openAt = 0.80f + 0.14f * o.rng.next();
        } else if (o.shut && o.canal > o.openAt * supply) {
            o.shut = false;
        }
    } else {
        o.shut = false;
    }
    if (o.shut) o.valve.setRest(-0.6f * supply);

    // Constant leak: a chink the flaps never close.
    const float leak = p(pLeak);
    o.leak.to(leak * leak * supply * 0.55f, kInvTick);
    if (o.ended) {
        const float ring = p(pTube) > 0.01f ? 0.10f : 0.03f;
        const float next = o.amp.value * exp2Fast(-dt / ring * 3.0f);
        if (next < 2.0e-4f) { o.active = false; o.amp.snap(0.0f); return; }
        o.amp.to(next, kInvTick);
    } else {
        o.amp.to(1.0f, kInvTick);
    }

    // Tube: one period long, so that its whole harmonic series helps the note.
    o.boreOn = p(pTube) > 0.004f;
    if (o.boreOn) {
        const float period = clampf(sampleRate() / hz - 1.0f - (1.0f - o.bell.a) / o.bell.a, 2.0f, 0.06f * sampleRate());
        if (o.boreLength.value < 1.0f) o.boreLength.snap(period);
        else o.boreLength.to(period, kInvTick);
    }
}

void BrownEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& o = voices_[v];
    const float wet = p(pWetness), flap = p(pFlap), tube = p(pTube);
    const float steep = 14.0f * p(pBrass) * sampleRate() * (1.0f / 44100.0f);
    const float turbulence = 0.010f + 0.05f * p(pLeak);
    const float fill = o.fill, drain = o.drain;
    const float slope = o.slope;
    float canal = o.canal, area = o.area, before = o.last;
    float total = o.flowSum;
    const float open = o.shut ? 0.0f : 1.0f; // the muscle holds against the pressure
    FlapValve valve = o.valve;               // local: stays in registers
    Ramp step = o.step, supplyRamp = o.supply, amp = o.amp, panL = o.panL, panR = o.panR, leak = o.leak;
    const std::uint32_t phaseInc = 2u * o.phaseInc;
    std::uint32_t phase = o.phase;
    unsigned sinceOpen = o.sinceOpen;
    for (unsigned i = 0; i < n; ++i) {
        const float h = step.next(), supply = supplyRamp.next();
        // Two valve steps per sample, joined by a short symmetric kernel.
        const float blow = canal * open;
        const float first = valve.step(h, blow);
        const float second = valve.step(h, blow);
        const float flow = 0.25f * area + 0.5f * first + 0.25f * second;
        area = second;
        canal += 2.0f * ((supply - canal) * fill - flow * drain);
        if (canal < 0.0f) canal = 0.0f;
        phase += phaseInc;
        ++sinceOpen;
        if (valve.opened(h)) {
            o.phase = phase - static_cast<std::uint32_t>(valve.late() * static_cast<float>(phaseInc));
            cycle(o, static_cast<float>(sinceOpen) * static_cast<float>(phaseInc) * kTurn, wet, flap, canal);
            sinceOpen = 0;
        }
        total += area;
        float x = (flow - before) * slope;
        before = flow;
        hiss_[i] += turbulence * area * area + leak.next();
        if (o.boreOn) {
            // Loud waves travel faster than quiet ones: the front steepens and
            // the tone turns brassy with the level.
            const float d = o.boreLength.next() - steep * o.boreOut;
            const float y = bores_[v].read(d < 1.0f ? 1.0f : d);
            const float back = o.bell.lp(y);
            o.boreOut = satCubic(0.7f * x + 0.88f * back);
            bores_[v].write(o.boreOut);
            x += (0.95f * (y - 0.72f * back) - x) * tube;
        }
        x *= amp.next();
        l[i] += x * panL.next();
        r[i] += x * panR.next();
    }
    o.valve = valve;
    o.step = step; o.supply = supplyRamp; o.amp = amp; o.panL = panL; o.panR = panR; o.leak = leak;
    o.phase = phase;
    o.sinceOpen = sinceOpen;
    o.canal = canal;
    o.area = area;
    o.last = before;
    o.flowSum = total;
}

// One opening of the valve: the tuning loop listens, the flesh settles anew.
// `turns` is the time since the last one in cycles of the wanted pitch.
void BrownEngine::cycle(Voice& o, float turns, float wet, float flap, float canal) {
    const std::uint32_t at = o.phase;
    if (!o.locked || turns > 3.4f) { // first opening, or the first one after a pause
        o.phaseRef = at;
        o.locked = true;
        o.trimKick = 0.0f;
    } else {
        // Wanted phase ahead of the valve: it is flat, tighten it.
        const float late = static_cast<float>(static_cast<std::int32_t>(at - o.phaseRef)) * kTurn;
        o.trimKick = 0.45f * late;
        o.trim = clampf(o.trim + 0.06f * late, 0.6f, 1.6f);
    }
    // The film between the flaps and the loose flesh differ every time.
    const float a = o.rng.next(), b = o.rng.next();
    o.stick = -wet * (0.5f + 0.5f * a) - 0.6f * flap * o.roughness * b;
    if (wet > 0.01f && 0.5f + 0.5f * o.rng.next() < 0.4f * wet) o.bubble = canal * wet;
}

// --- juice, body and place ------------------------------------------------------

void BrownEngine::emitBubble(float strength, bool big) {
    Bubble& b = bubbles_[nextBubble_];
    nextBubble_ = nextBubble_ + 1 == kBubbles ? 0 : nextBubble_ + 1;
    const float spread = chance_.next();
    const float radius = p(pBubbles) * 0.001f * exp2Fast(0.8f * spread) * (big ? 1.8f : 1.0f);
    b.hz = clampf(kMinnaert / radius, 60.0f, 0.3f * sampleRate());
    b.rise = 0.6f + 2.5f * (0.5f + 0.5f * chance_.next()); // the bubble nears the surface and its pitch climbs
    // Small bubbles lose their energy sooner: 13 / radius per second, plus a floor.
    b.decay = exp2Fast(-1.4427f * tickSeconds() * (8.0f + 0.11f / radius));
    const float pan = 0.7f * p(pWidth) * chance_.next();
    const float level = strength * 0.30f * (0.55f + 0.45f * chance_.next());
    const float t = b.hz * invSampleRate();
    b.c = sinTurnsBipolar(0.25f - t);
    b.s = sinTurnsBipolar(t);
    b.im = 0.0f; // starts at a zero crossing: no click
    b.re = level;
    b.gl = 1.0f - std::max(0.0f, pan);
    b.gr = 1.0f + std::min(0.0f, pan);
    spitEnv_ = std::max(spitEnv_, 0.5f * strength); // the film tears: a tiny spray
}

void BrownEngine::startCreak(float amount) { // leather and wood complain when weight shifts
    creakEnv_ = std::max(creakEnv_, amount * (0.6f + 0.4f * chance_.next()));
    creakHz_ = 240.0f + 160.0f * chance_.next();
    creakDrift_ = 1.0f + 1.6f * chance_.next();
}

void BrownEngine::onParameter(unsigned i) { // at once, not at the next tick: a note may come first
    if (i == pPlay) setVoiceMode(pi(pPlay) == 0 ? VoiceMode::Poly : pi(pPlay) == 1 ? VoiceMode::Mono : VoiceMode::Legato);
}

void BrownEngine::onControl() {
    const float inv = invSampleRate(), dt = tickSeconds();
    vibrato_ += static_cast<std::uint32_t>(5.3f * dt * 4294967296.0f);
    vibratoValue_ = sinPhase(vibrato_);

    float blow = 0.0f;
    bool sounding = false;
    for (const Voice& o : voices_)
        if (o.active) { blow = std::max(blow, o.canal); sounding = sounding || !o.ended; }

    hissBand_.set(p(pLeakTone) * (0.7f + 0.5f * blow), 0.35f, inv, kInvTick);
    spit_.set(4200.0f, 0.2f, inv, kInvTick);
    spitAmp_.to(spitEnv_ * 0.12f, kInvTick);
    spitEnv_ *= exp2Fast(-1.4427f * dt / 0.004f);

    // Cheeks: a cavity between two soft walls. Bigger is lower; soft flesh
    // damps the resonance and swallows the top.
    const float size = p(pCheeks), flesh = p(pFlesh), width = p(pWidth);
    const float cavity = 1250.0f * exp2Fast(-3.1f * size);
    const float reso = 0.72f - 0.42f * flesh;
    for (unsigned c = 0; c < 2; ++c) {
        const float side = 1.0f + (c == 0 ? -0.07f : 0.07f) * width;
        cheek_[c][0].set(cavity * side, reso, inv, kInvTick);
        cheek_[c][1].set(2.7f * cavity / side, reso * 0.8f, inv, kInvTick);
        flesh_[c].setHz(1700.0f, inv);
        tone_[c].setHz(p(pTone), inv);
    }
    cheekGain_[0].to(1.1f * (2.0f - 1.96f * reso), kInvTick);
    cheekGain_[1].to(0.8f * (2.0f - 1.96f * reso * 0.8f), kInvTick);

    // Bare skin reflects the top of the spectrum, thick flesh swallows it.
    const float firm = 1.0f - flesh;
    snap_.to(0.12f + 2.6f * firm * firm, kInvTick);

    // Underwater every flap lets a bubble go, whatever the wetness.
    const Seat seat = static_cast<Seat>(pi(pSeat));
    const float seatMix = p(pSeatMix);
    if (seat == Seat::Bath && blow > 0.05f && sounding) {
        const float rate = (18.0f + 40.0f * blow) * seatMix; // bubbles per second
        if (0.5f + 0.5f * chance_.next() < rate * dt) emitBubble(0.9f * blow * seatMix, chance_.next() > 0.2f);
    }
    for (Bubble& b : bubbles_) {
        if (b.hz <= 0.0f) continue;
        b.hz *= 1.0f + b.rise * dt;
        const float t = std::min(0.45f, b.hz * inv);
        b.c = sinTurnsBipolar(0.25f - t);
        b.s = sinTurnsBipolar(t);
        b.re *= b.decay;
        b.im *= b.decay;
        if (b.re * b.re + b.im * b.im < 1.0e-9f) b.hz = 0.0f;
    }

    // Leather creaks and loose joints: stick-slip, faster while the weight shifts.
    if (seat == Seat::Sofa && sounding && chance_.next() > 1.0f - 1.6f * dt) startCreak(0.5f * blow);
    creakEnv_ *= exp2Fast(-1.4427f * dt / 0.06f);
    creakHz_ *= 1.0f + (creakDrift_ - 1.0f) * 3.0f * dt;
    creakInc_ = creakHz_ * (1.0f + 0.25f * chance_.next()) * inv;
    creakAmp_.to(seat == Seat::Sofa ? creakEnv_ * seatMix * 0.16f : seat == Seat::Wood ? creakEnv_ * seatMix * 0.05f : 0.0f, kInvTick);
    creakBody_.set(seat == Seat::Sofa ? 1250.0f : 780.0f, 0.75f, inv, kInvTick);

    room_.set(seat, seatMix, kInvTick);
    setOutputGain((1.15f + 0.45f * p(pSputter)) * p(pVolume)); // gaps cost loudness
}

void BrownEngine::onBus(float* l, float* r, unsigned n) {
    // Bubbles first: they ring inside the body too.
    for (Bubble& b : bubbles_) {
        if (b.hz <= 0.0f) continue;
        float re = b.re, im = b.im;
        const float c = b.c, s = b.s;
        for (unsigned i = 0; i < n; ++i) {
            const float t = re * c - im * s;
            im = re * s + im * c;
            re = t;
            l[i] += im * b.gl;
            r[i] += im * b.gr;
        }
        b.re = re;
        b.im = im;
    }
    const bool creak = creakAmp_.value > 1.0e-5f || creakAmp_.inc > 0.0f;
    const bool room = room_.active();
    for (unsigned i = 0; i < n; ++i) {
        const float white = noise_.next();
        hissBand_.tick(white * hiss_[i]);
        hiss_[i] = 0.0f;
        spit_.tick(white * spitAmp_.next());
        float add = 1.4f * hissBand_.bp + 0.3f * hissBand_.lp + spit_.bp;
        if (creak) {
            creakPhase_ += creakInc_;
            float pulse = 0.0f;
            if (creakPhase_ >= 1.0f) { creakPhase_ -= 1.0f; pulse = 1.0f; }
            creakBody_.tick((pulse - creakInc_) * creakAmp_.next() * 8.0f);
            add += creakBody_.bp;
        }
        const float g1 = cheekGain_[0].next(), g2 = cheekGain_[1].next(), snap = snap_.next();
        for (unsigned c = 0; c < 2; ++c) {
            float& out = c == 0 ? l[i] : r[i];
            const float x = out + add;
            cheek_[c][0].tick(x);
            cheek_[c][1].tick(x);
            const float low = flesh_[c].lp(x);
            out = tone_[c].lp(0.7f * (low + snap * (x - low)) + g1 * cheek_[c][0].bp + g2 * cheek_[c][1].bp);
        }
        if (room) room_.process(l[i], r[i]);
    }
}

} // namespace zero
