#include "engines/elements_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
using namespace elements;

namespace {

constexpr float kThird = 1.0f / 3.0f;

float smooth01(float x) {
    x = clampf(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
float unit(NoiseGen& rng) { return (static_cast<float>(rng.nextU32() >> 8) + 0.5f) * (1.0f / 16777216.0f); } // (0, 1)
float bell(NoiseGen& rng) { return 0.62f * (rng.next() + rng.next() + rng.next()); } // about normal, sigma 0.62

std::vector<std::string> elementNames() {
    std::vector<std::string> names;
    for (const Element& e : kAtlas) names.emplace_back(e.name);
    return names;
}
std::vector<std::string> chordNames() {
    std::vector<std::string> names;
    for (const Chord& c : kChords) names.emplace_back(c.name);
    return names;
}

} // namespace

ElementsEngine::ElementsEngine() : VaEngineBase("elements", "ELEMENTS", EngineCategory::Simulation, kPolyphony) {
    info_.tagline = "WEATHER, WATER, FIRE";
    section("ELEMENT");
    addEnum(kElement, "ELEMENT", elementNames(), Rain);
    add(kIntensity, "INTENSITY", 0, 100, 50, "%");
    add(kDensity, "DENSITY", 0, 100, 50, "%");
    add(kSize, "SIZE", -100, 100, 0, "%");
    addExp(kPace, "PACE", 0.25f, 4, 1, "x");
    add(kRegular, "REGULAR", -100, 100, 0, "%");
    addEnum(kTrigger, "TRIGGER", {"HOLD", "ONE SHOT"}, 0);
    addExp(kLength, "LENGTH", 0.05f, 12, 2.5f, "s");
    section("TUNING");
    add(kTune, "TUNE", 0, 100, 0, "%");
    addEnum(kChord, "CHORD", chordNames(), 0);
    addEnum(kOctave, "OCTAVE", {"-3", "-2", "-1", "0", "+1", "+2", "+3"}, 3);
    add(kRise, "RISE", 0, 200, 100, "%");
    addExp(kDecay, "RING", 0.1f, 10, 1, "x");
    add(kReso, "RESONANCE", -100, 100, 0, "%");
    add(kColor, "COLOR", -100, 100, 0, "%");
    section("LAYERS");
    add(kBed, "BED", 0, 200, 100, "%");
    add(kGrainsLevel, "GRAINS", 0, 200, 100, "%");
    add(kImpact, "IMPACT", 0, 200, 100, "%");
    add(kWetness, "WETNESS", 0, 100, 0, "%");
    section("MOTION");
    add(kMotion, "MOTION", 0, 200, 100, "%");
    addExp(kGustRate, "GUST RATE", 0.1f, 10, 1, "x");
    add(kDistance, "DISTANCE", 0, 100, 0, "%");
    add(kWidth, "WIDTH", 0, 100, 80, "%");
    section("OUTPUT");
    addExp(kAttack, "ATTACK", 1, 8000, 120, "ms");
    addExp(kRelease, "RELEASE", 10, 12000, 900, "ms");
    add(kVelocity, "VEL SENS", 0, 100, 60, "%");
    addEnum(kWheel, "WHEEL", {"INTENSITY", "DENSITY", "SIZE", "TUNE", "DISTANCE"}, 0);
    add(kBend, "BEND", 1, 24, 5, "st");
    add(kVolume, "VOLUME", 0, 100, 80, "%");
    aliasMacro(21, "INTENSITY", kIntensity);
    aliasMacro(22, "DENSITY", kDensity);
    aliasMacro(23, "SIZE", kSize);
    aliasMacro(24, "TUNE", kTune);
}

bool ElementsEngine::onInitialize() {
    pool_.setSampleRate(sampleRate());
    for (unsigned i = 0; i < kElementCount; ++i)
        for (unsigned b = 0; b < 4; ++b) bandNote_[i][b] = 69.0f + 12.0f * std::log2(kAtlas[i].bands[b].hz / 440.0f);
    return true;
}

void ElementsEngine::onReset() {
    // Also called after the last tail has faded; only a real reset may rewind
    // the generators, or every single raindrop would be the same one.
    if (killed_) {
        seeds_.seed(19770503u);
        killed_ = false;
    }
    pool_.reset();
    for (auto& c : air_) c[0] = c[1] = 0.0f;
    airA_.snap(1.0f);
}

void ElementsEngine::onParameter(unsigned index) {
    if (index == pElement) el_ = &kAtlas[static_cast<unsigned>(pi(pElement))];
}

void ElementsEngine::voiceKill(unsigned v) {
    killed_ = true;
    voices_[v] = Voice{};
    pool_.reset();
}

void ElementsEngine::onControl() {
    float mod[5] = {};
    mod[pi(pWheel)] = modWheel();
    intensity_ = clampf(p(pIntensity) * 0.01f + mod[0] + 0.25f * pressure(), 0.0f, 1.0f);
    density_ = clampf(p(pDensity) * 0.01f + mod[1] + 0.3f * pressure(), 0.0f, 1.3f);
    size_ = clampf(p(pSize) * 0.01f + mod[2], -1.0f, 1.0f);
    tune_ = clampf(p(pTune) * 0.01f + mod[3], 0.0f, 1.0f);
    distance_ = clampf(p(pDistance) * 0.01f + mod[4], 0.0f, 1.0f);
    rate_ = 4.0f * density_ * density_;
    time_ = exp2Fast(0.8f * size_);
    bed_ = p(pBed) * 0.01f * exp2Fast(1.5f * (intensity_ - 0.5f));
    // Twice the events must not be twice the noise.
    grains_ = p(pGrains) * 0.01f * exp2Fast(1.6f * (intensity_ - 0.5f)) * exp2Fast(-0.5f * (density_ - 0.5f));
    bendSemis_ = bend() * 0.5f * p(pBend);
    root_ = 12.0f * static_cast<float>(pi(pOctave) - 3) + bendSemis_;
    const float dt = tickSeconds();
    attackA_ = std::min(1.0f, 4.0f * dt / (p(pAttack) * 0.001f));
    releaseK_ = exp2Fast(-9.97f * dt / (p(pRelease) * 0.001f));
    lengthK_ = exp2Fast(-9.97f * dt / p(pLength));
    // Air: highs go first, then the level.
    airOn_ = distance_ > 0.004f;
    const float w = kTwoPi * 19000.0f * exp2Fast(-6.2f * distance_) * invSampleRate();
    airA_.to(airOn_ ? w / (1.0f + w) : 1.0f, kInvTick);
    setOutputGain(p(pVolume) * 0.0125f * (1.0f - 0.35f * distance_));
}

// --- events ------------------------------------------------------------------

// Pulls a natural pitch towards the harmony. follow: the event belongs at the
// key itself (`pick` chooses the chord tone); otherwise it goes to the chord
// tone nearest to where nature put it, in whatever octave that is.
float ElementsEngine::tuned(const Voice& v, float note, float amount, bool follow, unsigned pick, NoiseGen* rng) const {
    if (amount <= 0.0f) return note;
    const Chord& c = kChords[static_cast<unsigned>(pi(pChord))];
    const float root = v.note + root_;
    float goal;
    if (follow) {
        if (rng) pick = (rng->nextU32() >> 12) % (c.count + (c.count + 1u) / 2u); // some an octave up
        goal = root + static_cast<float>(c.semis[pick % c.count]) + 12.0f * static_cast<float>(pick / c.count);
    } else {
        float d = note - root;
        const float oct = 12.0f * static_cast<float>(static_cast<int>(d * (1.0f / 12.0f) + 100.0f) - 100);
        d -= oct;
        float best = 12.0f, gap = d > 6.0f ? 12.0f - d : 99.0f; // the root above
        for (unsigned i = 0; i < c.count; ++i) {
            const float s = static_cast<float>(c.semis[i]);
            const float g = d > s ? d - s : s - d;
            if (g < gap) { gap = g; best = s; }
        }
        goal = root + oct + best;
    }
    return note + (goal - note) * amount;
}

void ElementsEngine::grain(Voice& v, const Stream& s, float level, float shift, bool full, bool lead) {
    const float u = unit(v.rng);
    const float dyn = full ? 1.0f : exp2Fast(1.442695f * s.dyn * lnFast(u));
    if (dyn < 0.004f) return;
    // Big ones are deep, small ones are high.
    float note = s.note + v.voicePitch + shift + s.spread * bell(v.rng) - 5.0f * (dyn - 0.35f);
    if (lead) note = s.note + v.voicePitch + shift;
    if (lead && tune_ > 0.0f && el_->follow > 0.0f && shift == 0.0f && &s == &el_->streams[0]) // the key itself
        note += (v.note + root_ - note) * tune_;
    else note = tuned(v, note, tune_, el_->follow > 0.0f, 0, &v.rng) + (el_->follow > 0.0f && &s != &el_->streams[0] ? 12.0f * tune_ : 0.0f);
    GrainSpec g;
    g.kind = s.kind;
    g.hz = noteToHz(note);
    g.level = level * s.level * dyn * grains_ * el_->gain;
    const float ring = p(pDecay) * (0.75f + 0.5f * unit(v.rng));
    if (s.kind == GrainKind::Bubble) {
        g.seconds = 6.9f / bubbleDamping(g.hz) * s.ms * ring;
        g.slide = s.shape * p(pRise) * 0.01f / std::max(0.5f, p(pDecay) * s.ms); // rise over the audible life stays
    } else {
        g.seconds = s.ms * 0.001f * time_ * ring * (1.0f - 0.45f * p(pWetness) * 0.01f);
        g.slide = s.shape * p(pRise) * 0.01f;
        g.q = s.kind == GrainKind::Tick ? s.shape * exp2Fast(0.02f * p(pReso) + 3.5f * tune_) : 1.0f;
        if (s.kind == GrainKind::Tick && tune_ > 0.0f) g.seconds *= 1.0f + 5.0f * tune_ * tune_; // a pitch needs a few cycles
    }
    const float pan = p(pWidth) * 0.01f * v.rng.next();
    g.panL = std::sqrt(0.5f * (1.0f - 0.95f * pan)) * 1.41f;
    g.panR = std::sqrt(0.5f * (1.0f + 0.95f * pan)) * 1.41f;
    g.delay = (v.rng.nextU32() >> 20) & (kTick - 1u);
    pool_.start(g, v.rng);
    // Wet ground: the hit also traps a bubble.
    const float wet = p(pWetness) * 0.01f;
    if (s.kind != GrainKind::Bubble && wet > 0.0f && unit(v.rng) < 0.55f * wet) {
        g.kind = GrainKind::Bubble;
        g.hz = noteToHz(tuned(v, 82.0f + v.voicePitch + 8.0f * bell(v.rng), tune_, false, 0, nullptr));
        g.seconds = 6.9f / bubbleDamping(g.hz);
        g.slide = 0.15f * p(pRise) * 0.01f;
        g.level *= 0.7f * wet;
        g.delay += 200u + (v.rng.nextU32() >> 24);
        pool_.start(g, v.rng);
    }
}

void ElementsEngine::launch(Voice& v, const Burst& b, float level, bool farewell) {
    if (b.stream < 0) return;
    Swarm* slot = &v.swarms[0];
    for (Swarm& s : v.swarms) {
        if (!s.burst) { slot = &s; break; }
        if (s.rate < slot->rate) slot = &s;
    }
    slot->burst = &b;
    slot->delay = b.delayMs * 0.001f * time_ * (1.0f + 0.3f * v.rng.next()) / (el_->regular > 0.8f ? target(pPace) : 1.0f);
    slot->rate = b.perSecond / time_;
    slot->decay = exp2Fast(-1.442695f * tickSeconds() / (b.tauMs * 0.001f * time_ * (1.0f + 0.25f * v.rng.next())));
    slot->level = level * b.level;
    slot->lead = b.lead;
    slot->farewell = farewell;
    v.swarmClocks[slot - &v.swarms[0]].reset(v.rng);
}

void ElementsEngine::macroEvent(Voice& v, float level) {
    level *= target(pImpact) * 0.01f;
    if (level <= 0.0f) return;
    for (const Burst& b : el_->bursts) launch(v, b, level, false);
    v.strikeGoal = std::max(level, 0.02f);
}

void ElementsEngine::voiceStart(unsigned index, int note, float velocity, bool) {
    Voice& v = voices_[index];
    const bool sounding = v.active && v.env > 0.01f;
    v.rng.seed(seeds_.nextU32());
    v.noise.seed(v.rng.nextU32());
    v.note = static_cast<float>(note);
    v.velocity = velocity;
    v.active = v.held = v.rising = true;
    if (!sounding) {
        v.env = 0.0f;
        for (Filter& f : v.bands) { f.primed = false; f.s[0][0] = f.s[0][1] = f.s[1][0] = f.s[1][1] = 0.0f; }
        v.gust.reset(v.rng);
        v.gust2.reset(v.rng);
        v.flutter.reset(v.rng);
        v.strike = 0.0f;
        v.pulseEnv = 0.0f;
        v.pulsePhase = 0xFFFFFFF0u;
    }
    v.voicePitch = (v.note - 60.0f) * 0.5f - 14.0f * size_;
    v.strikeGoal = 0.0f;
    for (Swarm& s : v.swarms) s.burst = nullptr;
    for (PoissonClock& c : v.clocks) c.reset(v.rng);
    v.wave = 0.40f; // the first breaker is already on its way
    v.waveStep = 0.0f;
    v.waveHeight = 1.0f;
    v.nextEvent = 1.0e9f;
    v.fresh = true; // the first event comes with the next control tick, once the controls are up to date
}

void ElementsEngine::voiceRelease(unsigned index) {
    Voice& v = voices_[index];
    if (!v.held) return;
    v.held = false;
    if (pi(pTrigger) == 0) launch(v, el_->last, (0.4f + 0.6f * v.velocity) * target(pImpact) * 0.01f, true);
}

float ElementsEngine::source(const Voice& v, Mod m) const {
    const float motion = p(pMotion) * 0.01f, push = 1.1f * (intensity_ - 0.5f);
    switch (m) {
    case Mod::None: return 0.0f;
    case Mod::Gust: return motion * v.gust.value() + push;
    case Mod::Gust2: return motion * v.gust2.value() + push;
    case Mod::Flutter: return motion * (0.8f * v.flutter.fast() + 0.4f * v.gust.value()) + push;
    case Mod::Strike: return v.strike;
    case Mod::Roll: { // the thunder's roll: echoes from kilometres of lightning channel
        const float f = v.flutter.fast();
        return v.strike * clampf(1.0f - 0.75f * motion + 0.75f * motion * (f < 0.0f ? -1.6f * f : 1.6f * f), 0.05f, 1.3f);
    }
    case Mod::Build: {
        const float w = v.wave;
        return v.waveHeight * (w < 0.55f ? smooth01(w * (1.0f / 0.55f)) : 1.0f - smooth01((w - 0.55f) * (1.0f / 0.3f)));
    }
    case Mod::Crash: {
        const float w = v.wave - 0.50f;
        if (w < 0.0f) return 0.0f;
        const float tail = 1.0f - w * 2.0f;
        return v.waveHeight * smooth01(w * (1.0f / 0.055f)) * tail * tail;
    }
    case Mod::Wash: {
        const float w = v.wave < 0.5f ? v.wave + 1.0f : v.wave;
        return v.waveHeight * smooth01((w - 0.56f) * 7.0f) * (1.0f - smooth01((w - 0.70f) * (1.0f / 0.55f)));
    }
    }
    return 0.0f;
}

void ElementsEngine::voiceControl(unsigned index) {
    Voice& v = voices_[index];
    const Element& e = *el_;
    const float dt = tickSeconds();
    const bool hold = pi(pTrigger) == 0;

    // --- envelope ---
    if (v.rising) {
        v.env += (1.02f - v.env) * attackA_;
        if (v.env >= 1.0f) { v.env = 1.0f; v.rising = false; }
        if (hold && !v.held) v.rising = false;
    } else if (!hold) {
        v.env *= lengthK_;
    } else if (!v.held) {
        v.env *= releaseK_;
    }
    v.voicePitch = (v.note - 60.0f) * 0.5f - 14.0f * size_ + bendSemis_ * (1.0f - tune_);

    // --- slow weather ---
    const float pace = p(pPace);
    const float gustDt = dt * e.gustHz * p(pGustRate) * 4.0f;
    v.gust.step(gustDt, v.rng);
    v.gust2.step(gustDt * 0.83f, v.rng);
    v.flutter.step(dt * e.flutterHz * 0.35f, v.rng);
    if (v.strikeGoal > 0.0f) {
        v.strike += (1.06f * v.strikeGoal - v.strike) * std::min(1.0f, dt * 3.0f / (e.strikeAttack * time_));
        if (v.strike >= v.strikeGoal) v.strikeGoal = 0.0f;
    } else {
        v.strike *= exp2Fast(-1.442695f * dt / (e.strikeDecay * time_));
    }
    if (e.wave > 0.0f) {
        if (v.waveStep == 0.0f) v.waveStep = dt / (e.wave * time_ * (1.0f + 0.25f * v.rng.next()));
        v.wave += v.waveStep * pace;
        if (v.wave >= 1.0f) {
            if (hold) {
                v.wave -= 1.0f;
                v.waveStep = 0.0f;
                v.waveHeight = 0.78f + 0.22f * v.rng.next() * std::min(2.0f, p(pMotion) * 0.01f);
            } else v.wave = 0.9999f;
        }
    }

    // --- events ---
    const float vel = 1.0f - p(pVelocity) * 0.01f * (1.0f - v.velocity * v.velocity);
    if (v.fresh) {
        v.fresh = false;
        if (e.every > 0.0f) {
            macroEvent(v, vel);
            v.nextEvent = 0.0f;
        } else if (p(pImpact) > 0.0f && e.streams[0].level > 0.0f) {
            grain(v, e.streams[0], vel * p(pImpact) * 0.01f, 0.0f, true, true);
        }
    }
    if (e.every > 0.0f && hold && v.held) {
        if (v.nextEvent > 0.0f) {
            v.nextEvent -= dt * pace * (e.regular > 0.8f ? 1.0f : 0.25f + 0.75f * rate_);
            if (v.nextEvent <= 0.0f) macroEvent(v, vel * (0.45f + 0.55f * unit(v.rng)) * (e.regular > 0.8f ? 1.25f : 1.0f));
        }
        if (v.nextEvent <= 0.0f) {
            const float regular = clampf(e.regular + p(pRegular) * 0.01f, 0.0f, 1.0f);
            v.nextEvent = e.every * time_ * std::max(0.08f, regular + (1.0f - regular) * -lnFast(unit(v.rng)));
        }
    }
    const float loud = vel * v.env;
    for (unsigned i = 0; i < 3; ++i) {
        const Stream& s = e.streams[i];
        if (s.perSecond <= 0.0f || loud < 0.01f) continue;
        float rate = s.perSecond * rate_;
        const float m = source(v, s.mod);
        if (s.mod >= Mod::Strike) rate *= clampf(m, 0.0f, 1.0f);
        else if (s.mod != Mod::None) rate *= exp2Fast(1.6f * clampf(m, -1.5f, 1.5f));
        for (unsigned n = v.clocks[i].count(rate * dt, v.rng); n > 0; --n) grain(v, s, loud, 0.0f, false, false);
    }
    bool busy = false;
    const float thick = 0.35f + 0.65f * std::min(2.0f, rate_);
    for (unsigned i = 0; i < kSwarms; ++i) {
        Swarm& s = v.swarms[i];
        if (!s.burst) continue;
        busy = busy || s.farewell;
        if (s.delay > 0.0f) { s.delay -= dt; continue; }
        const Stream& st = e.streams[s.burst->stream];
        // A release also fades what is in flight, except its own last event.
        const float level = s.level * vel * (s.farewell ? 1.0f : v.held || !hold ? 0.3f + 0.7f * v.env : v.env);
        if (s.lead) { grain(v, st, level, s.burst->shift, true, true); s.lead = false; }
        for (unsigned n = v.swarmClocks[i].count(s.rate * thick * dt, v.rng); n > 0; --n) grain(v, st, level, s.burst->shift, false, false);
        s.rate *= s.decay;
        if (s.rate * time_ < 0.035f * s.burst->perSecond || s.rate < 0.5f) s.burst = nullptr;
    }

    // --- pulse train: stick-slip or spark gap ---
    if (e.pulseNote > 0.0f) {
        const float g = clampf(source(v, Mod::Gust), -1.4f, 1.4f);
        float note = e.pulseNote + v.voicePitch + e.pulseWander * g;
        note = tuned(v, note, tune_, true, 0, nullptr) + 0.15f * g * tune_ * std::min(1.0f, p(pMotion) * 0.01f);
        if (!v.held && hold) note += e.fall * (1.0f - v.env);
        const float hz = clampf(noteToHz(note), 2.0f, 0.2f * sampleRate());
        v.pulseInc = static_cast<std::uint32_t>(hz * invSampleRate() * 4294967296.0f);
        v.pulseK = exp2Fast(-1.442695f * invSampleRate() / (e.pulseMs * 0.001f));
        v.pulseGain = std::sqrt(sampleRate() * kThird / hz * (1.0f - v.pulseK * v.pulseK));
        if (e.pulseGate > 0.0f) { // the hinge sticks, then lets go; a tuned one is steadier
            const float grip = clampf(0.55f + 2.6f * v.gust2.value(), 0.0f, 1.0f);
            v.pulseGain *= 1.0f - e.pulseGate * std::min(1.0f, p(pMotion) * 0.01f) * (1.0f - 0.8f * tune_) * (1.0f - grip);
        }
        v.pulseJitter = e.pulseJitter * (1.0f - 0.85f * tune_);
    }

    // --- noise resonances ---
    const float reso = exp2Fast(0.03f * p(pReso)), color = 0.24f * p(pColor);
    const float gain = 0.24f * e.gain * bed_ * loud;
    const float invSr = invSampleRate();
    const unsigned id = static_cast<unsigned>(el_ - kAtlas);
    for (unsigned i = 0; i < 4; ++i) {
        const Band& b = e.bands[i];
        Filter& f = v.bands[i];
        if (b.level <= 0.0f) continue;
        const float m = source(v, b.mod);
        const float swing = b.mod >= Mod::Strike ? m : clampf(m, -1.4f, 1.4f);
        const float natural = bandNote_[id][i] + v.voicePitch + color;
        const float amount = tune_ * b.tuned;
        float note = natural + b.semis * swing;
        float q = b.q;
        if (amount > 0.0f) {
            note = tuned(v, natural, 1.0f, e.follow > 0.0f, i - (e.bands[0].tuned > 0.0f ? 0u : 1u), nullptr);
            note = natural + b.semis * swing + (note + 0.12f * swing - natural - b.semis * swing) * amount;
            q *= exp2Fast(amount * amount * 1.442695f * lnFast(48.0f / q));
        }
        q = clampf(q * reso, 0.4f, 160.0f);
        if (!v.held && hold) note += e.fall * (1.0f - v.env);
        const float hz = clampf(noteToHz(note), 18.0f, 0.42f * sampleRate());
        float level = b.level * gain;
        if (b.mod >= Mod::Strike) level *= 1.0f - b.depth + b.depth * swing;
        else if (b.mod != Mod::None) level *= exp2Fast(2.2f * b.depth * (swing < 0.8f ? swing : 0.8f) - 0.8f * b.depth * (intensity_ - 0.5f));
        const float g = tanPi(hz * invSr);
        f.k = 1.0f / q;
        // Unit RMS from white noise whatever the band: resonances of any
        // width and pitch keep the balance of the table.
        float norm;
        switch (b.mode) {
        case Mode::Low: norm = std::sqrt(1.35f * sampleRate() / hz); break;
        case Mode::Band: norm = f.k * std::sqrt(0.95f * sampleRate() * q / hz); break;
        default: norm = std::sqrt(3.0f / std::max(0.12f, 1.0f - 2.2f * hz * invSr)); break;
        }
        const float a = 1.0f / (1.0f + g * (g + f.k));
        if (!f.primed) { f.a.snap(a); f.g.snap(g); f.gain.snap(level * norm); f.primed = true; }
        else { f.a.to(a, kInvTick); f.g.to(g, kInvTick); f.gain.to(level * norm, kInvTick); }
    }
    v.active = v.held && hold ? true : v.env > 0.002f || (busy && hold);
}

// --- audio -------------------------------------------------------------------

// Both channels in one loop: each uses the other's wait states.
template <Mode kMode>
void ElementsEngine::run(Filter& f, const float* x, const float* y, float* l, float* r, unsigned n) {
    Ramp a = f.a, g = f.g, m = f.gain;
    float p1 = f.s[0][0], p2 = f.s[0][1], q1 = f.s[1][0], q2 = f.s[1][1];
    const float damp = f.k;
    for (unsigned i = 0; i < n; ++i) {
        const float ka = a.next(), kg = g.next(), km = m.next();
        const float in = x[i], ir = y[i];
        const float bl = ka * (p1 + kg * (in - p2)), br = ka * (q1 + kg * (ir - q2));
        const float dl = kg * bl, dr = kg * br;
        const float ll = p2 + dl, lr = q2 + dr;
        p1 = bl + bl - p1;
        q1 = br + br - q1;
        p2 = ll + dl;
        q2 = lr + dr;
        if (kMode == Mode::Band) { l[i] += km * bl; r[i] += km * br; }
        else if (kMode == Mode::Low) { l[i] += km * ll; r[i] += km * lr; }
        else { l[i] += km * (in - damp * bl - ll); r[i] += km * (ir - damp * br - lr); }
    }
    f.a = a; f.g = g; f.gain = m;
    f.s[0][0] = p1; f.s[0][1] = p2; f.s[1][0] = q1; f.s[1][1] = q2;
}

void ElementsEngine::voiceRender(unsigned index, float* l, float* r, unsigned n) {
    Voice& v = voices_[index];
    const Element& e = *el_;
    bool any = false, pulsed = false;
    for (const Band& b : e.bands) { any = any || b.level > 0.0f; pulsed = pulsed || b.pulse > 0.0f; }
    if (!any) return;
    float nl[kTick], nr[kTick], pulse[kTick];
    const float w = p(pWidth) * 0.01f;
    const float norm = 1.0f / std::sqrt((1.0f - w) * (1.0f - w) + w * w);
    const float c1 = (1.0f - w) * norm, c2 = w * norm;
    for (unsigned i = 0; i < n; ++i) {
        nl[i] = v.noise.next();
        nr[i] = nl[i] * c1 + v.noise.next() * c2;
    }
    if (pulsed) {
        float env = v.pulseEnv;
        std::uint32_t inc = static_cast<std::uint32_t>(static_cast<float>(v.pulseInc) * v.pulseCycle);
        for (unsigned i = 0; i < n; ++i) {
            const std::uint32_t before = v.pulsePhase;
            v.pulsePhase += inc;
            env *= v.pulseK;
            if (v.pulsePhase < before) { // every slip has its own size and length
                v.pulseCycle = 1.0f + v.pulseJitter * v.rng.next();
                inc = static_cast<std::uint32_t>(static_cast<float>(v.pulseInc) * v.pulseCycle);
                env = v.pulseGain * (1.0f + 2.5f * v.pulseJitter * v.rng.next());
            }
            pulse[i] = env * (0.75f + 0.45f * nl[i]);
        }
        v.pulseEnv = env;
    }
    for (unsigned k = 0; k < 4; ++k) {
        const Band& b = e.bands[k];
        if (b.level <= 0.0f) continue;
        Filter& f = v.bands[k];
        const float* x = nl;
        const float* y = nr;
        float mixL[kTick], mixR[kTick];
        if (b.pulse > 0.0f) {
            const float wet = 1.0f - b.pulse, dry = b.pulse;
            for (unsigned i = 0; i < n; ++i) {
                mixL[i] = nl[i] * wet + pulse[i] * dry;
                mixR[i] = nr[i] * wet + pulse[i] * dry;
            }
            x = mixL;
            y = mixR;
        }
        if (b.mode == Mode::Band) run<Mode::Band>(f, x, y, l, r, n);
        else if (b.mode == Mode::Low) run<Mode::Low>(f, x, y, l, r, n);
        else run<Mode::High>(f, x, y, l, r, n);
    }
}

void ElementsEngine::onBus(float* l, float* r, unsigned n) {
    pool_.render(l, r, n);
    if (!airOn_ && airA_.value > 0.999f) return;
    for (unsigned i = 0; i < n; ++i) {
        const float a = airA_.next();
        air_[0][0] += (l[i] - air_[0][0]) * a;
        air_[0][1] += (air_[0][0] - air_[0][1]) * a;
        air_[1][0] += (r[i] - air_[1][0]) * a;
        air_[1][1] += (air_[1][0] - air_[1][1]) * a;
        l[i] = air_[0][1];
        r[i] = air_[1][1];
    }
}

} // namespace zero
