#include "engines/critter_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
using namespace critter;

namespace {

constexpr float kLevel = 0.20f; // RMS of one animal at full effort

float smooth01(float x) {
    x = clampf(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// The nearest interval that shares harmonics with the first source: in a
// melody the second one must not sound like a wrong note.
float consonant(float semis) {
    static constexpr float kJust[] = {0.0f, 7.02f, 12.0f, 19.02f, 24.0f, 27.86f, 31.02f};
    float best = 0.0f;
    for (float j : kJust)
        if (std::fabs(j - semis) < std::fabs(best - semis)) best = j;
    return best;
}

std::vector<std::string> speciesNames() {
    std::vector<std::string> names;
    for (const Species& s : kBestiary) names.emplace_back(s.name);
    return names;
}

} // namespace

void CritterEngine::Curve::set(float y0, float y1, float y2, float middle) {
    mid = clampf(middle, 0.05f, 0.95f);
    invA = 1.0f / mid;
    invB = 1.0f / (1.0f - mid);
    const float sa = (y1 - y0) * invA, sb = (y2 - y1) * invB; // slopes of the two halves
    // Monotone cubic: flat at a turning point, the gentler slope (weighted)
    // where the curve passes through.
    const float m1 = sa * sb <= 0.0f ? 0.0f : 2.0f * sa * sb / (sa + sb);
    const float m0 = clampf(1.5f * sa - 0.5f * m1, -3.0f * std::fabs(sa), 3.0f * std::fabs(sa));
    const float m2 = clampf(1.5f * sb - 0.5f * m1, -3.0f * std::fabs(sb), 3.0f * std::fabs(sb));
    const auto hermite = [](float* c, float p, float q, float mp, float mq, float width) {
        mp *= width;
        mq *= width;
        c[0] = p;
        c[1] = mp;
        c[2] = 3.0f * (q - p) - 2.0f * mp - mq;
        c[3] = 2.0f * (p - q) + mp + mq;
    };
    hermite(a, y0, y1, m0, m1, mid);
    hermite(b, y1, y2, m1, m2, 1.0f - mid);
}

CritterEngine::CritterEngine() : VaEngineBase("critter", "CRITTER", EngineCategory::Simulation, kPolyphony) {
    info_.tagline = "ANIMALS AND MONSTERS";
    section("CREATURE");
    addEnum(kSpecies, "SPECIES", speciesNames(), Cat);
    add(kSize, "SIZE", -100, 100, 0, "%");
    add(kAge, "AGE", -100, 100, 0, "%");
    add(kMood, "MOOD", 0, 100, 40, "%");
    add(kEffort, "EFFORT", -100, 100, 0, "%");
    add(kVary, "VARIATION", 0, 200, 100, "%");
    addEnum(kOrgan, "ORGAN", {"AUTO", "SYRINX", "FOLDS"}, 0);
    section("CALL");
    addEnum(kMode, "MODE", {"NATURAL", "MELODY", "OWN OCT"}, Natural);
    add(kChatter, "CHATTER", 0, 100, 50, "%");
    addExp(kTempo, "TEMPO", 0.25f, 4, 1, "x");
    add(kContour, "CONTOUR", 0, 200, 100, "%");
    addEnum(kKeyOff, "KEY OFF", {"FINISH", "PHRASE", "CUT"}, Finish);
    addEnum(kVoices, "VOICES", {"POLY", "MONO", "LEGATO"}, 0);
    section("SONG");
    add(kGlide, "GLIDE", 0, 1000, 0, "ms");
    addExp(kOnset, "ONSET", 5, 3000, 90, "ms");
    addExp(kRelease, "RELEASE", 10, 6000, 260, "ms");
    add(kVibrato, "VIBRATO", 0, 200, 0, "ct");
    addExp(kVibRate, "VIB RATE", 0.5f, 14, 5.5f, "Hz");
    add(kPluck, "PLUCK", 0, 100, 0, "%");
    addEnum(kOctave, "OCTAVE", {"-3", "-2", "-1", "0", "+1", "+2", "+3"}, 3);
    section("THROAT");
    add(kRough, "ROUGHNESS", -100, 100, 0, "%");
    add(kBreath, "BREATH", -100, 100, 0, "%");
    add(kTwin, "TWIN", -100, 100, 0, "%");
    add(kTwinInt, "TWIN INT", -24, 24, 0, "st");
    add(kTrill, "TRILL", 0, 200, 100, "%");
    addExp(kTrillRate, "TRILL RATE", 0.25f, 4, 1, "x");
    section("MOUTH");
    add(kMouth, "MOUTH", -100, 100, 0, "%");
    add(kMove, "MOVE", 0, 200, 100, "%");
    add(kFormant, "FORMANT", -24, 24, 0, "st");
    add(kFocus, "FOCUS", -100, 100, 0, "%");
    section("FLOCK");
    addEnum(kFlock, "FLOCK", {"1", "2", "3", "4", "5", "6"}, 0);
    add(kSpread, "SPREAD", 0, 100, 70, "%");
    add(kDetune, "DETUNE", 0, 100, 30, "%");
    add(kLoose, "LOOSE", 0, 100, 50, "%");
    section("OUTPUT");
    add(kDistance, "DISTANCE", 0, 100, 0, "%");
    add(kVelocity, "VEL SENS", 0, 100, 60, "%");
    addEnum(kWheel, "WHEEL", {"MOOD", "MOUTH", "ROUGH", "TRILL", "SIZE"}, 0);
    add(kBend, "BEND", 1, 24, 4, "st");
    add(kVolume, "VOLUME", 0, 100, 80, "%");
    aliasMacro(21, "MOOD", kMood);
    aliasMacro(22, "SIZE", kSize);
    aliasMacro(23, "MOUTH", kMouth);
    aliasMacro(24, "CHATTER", kChatter);
}

bool CritterEngine::onInitialize() {
    // How loud each tract is differs by 20 dB between species. Let every one
    // sing 60 ms in silence and note the level: the first call of a voice then
    // starts at the right loudness instead of finding it.
    for (unsigned i = 0; i < kSpeciesCount; ++i) {
        const Species& s = kBestiary[i];
        const Phrase& p = s.phrases[s.sing];
        const Syllable& y = p.syllables[p.main];
        CreatureVoice probe;
        probe.seed(7u + i);
        probe.begin(0.02f);
        CreatureVoice::Frame f;
        f.organ = s.organ;
        f.hz = noteToHz(s.note + y.p1);
        f.open = s.open;
        f.tiltHz = s.tiltHz;
        f.breath = y.breath;
        f.voice = 1.0f - y.breath;
        f.direct = s.direct;
        f.level = kLevel;
        for (unsigned k = 0; k < CreatureVoice::kFormants; ++k) {
            f.formantHz[k] = s.closedHz[k] + (s.openHz[k] - s.closedHz[k]) * y.m1;
            f.formantGain[k] = s.closedGain[k] + (s.openGain[k] - s.closedGain[k]) * y.m1;
            f.formantQ[k] = s.q[k];
        }
        float l[kTick], r[kTick];
        const unsigned ticks = static_cast<unsigned>(0.06f * sampleRate()) / CreatureVoice::kFrame;
        for (unsigned t = 0; t < ticks; ++t) {
            probe.set(f, invSampleRate());
            for (unsigned part = 0; part < CreatureVoice::kFrame / kTick; ++part) {
                for (unsigned k = 0; k < kTick; ++k) l[k] = r[k] = 0.0f;
                probe.render(l, r, kTick);
            }
        }
        power_[i] = probe.power();
    }
    return true;
}

void CritterEngine::onReset() {
    // Also called when the last tail has faded: only a real reset rewinds the
    // random generators, or every single note would be the same animal.
    if (killed_) {
        seeds_.seed(20261226u);
        lastNote_ = 60.0f;
        hasLast_ = false;
        killed_ = false;
    }
    for (auto& c : air_) c[0] = c[1] = 0.0f;
    airCoef_.snap(1.0f);
}

void CritterEngine::updateFlock() {
    flock_ = static_cast<unsigned>(pi(pFlock)) + 1u;
    setVoiceLimit(std::min(kPolyphony, (melodic() ? kSingers : kPool) / flock_));
    flockGain_ = 1.0f / std::sqrt(static_cast<float>(flock_));
}

void CritterEngine::onParameter(unsigned index) {
    switch (index) {
    case pSpecies: sp_ = &kBestiary[static_cast<unsigned>(pi(pSpecies))]; break;
    case pFlock:
    case pMode: updateFlock(); break;
    case pVoices: setVoiceMode(static_cast<VoiceMode>(pi(pVoices))); break;
    default: break;
    }
}

void CritterEngine::voiceKill(unsigned v) {
    killed_ = true;
    Voice& o = voices_[v];
    o.active = o.held = false;
    for (Animal& a : o.flock) {
        a.voice.reset();
        a.stage = Stage::Idle;
        a.phrase = nullptr;
        a.amp = 0.0f;
    }
}

void CritterEngine::onControl() {
    const float wheel = modWheel();
    float mod[5] = {};
    mod[pi(pWheel)] = wheel;
    mood_ = p(pMood) * 0.01f + mod[0];
    mouthMod_ = p(pMouth) * 0.01f + mod[1] + 0.35f * pressure();
    roughMod_ = p(pRough) * 0.01f + mod[2];
    trillMod_ = p(pTrill) * 0.01f + 1.5f * mod[3];
    const float size = clampf(p(pSize) * 0.01f + mod[4], -1.0f, 1.0f);
    const float age = p(pAge) * 0.01f;
    const float young = age < 0.0f ? -age : 0.0f, old = age > 0.0f ? age : 0.0f;
    // A body of twice the length sings an octave lower through a tract of half
    // the resonance frequencies, and takes its time.
    size_ = size;
    pitchShift_ = -14.0f * size + 7.0f * young - 2.0f * old;
    tractScale_ = exp2Fast(-0.85f * size + 0.45f * young + p(pFormant) * (1.0f / 12.0f));
    timeScale_ = exp2Fast(0.65f * size - 0.35f * young + 0.35f * old) / p(pTempo);
    ageRough_ = 0.22f * old;
    ageWobble_ = 0.9f * young + 0.5f * old;
    bendSemis_ = bend() * 0.5f * p(pBend);
    const float glide = p(pGlide) * 0.001f;
    glide_ = glide < 0.002f ? 1.0f : 1.0f - exp2Fast(-4.0f * tickSeconds() / glide);
    octave_ = 12.0f * (static_cast<float>(pi(pOctave)) - 3.0f); // melodies only
    if (pi(pMode) == OwnOctave) {
        const Phrase& ph = sp_->phrases[sp_->sing];
        const float own = sp_->note + ph.syllables[ph.main].p1;
        octave_ += 12.0f * std::floor((own - 60.0f) * (1.0f / 12.0f) + 0.5f);
    }
    // Air takes the highs first and then the level.
    const float d = p(pDistance) * 0.01f;
    const float w = kTwoPi * 19000.0f * exp2Fast(-5.0f * d) * invSampleRate();
    airA_ = d < 0.005f ? 1.0f : w / (1.0f + w);
    airCoef_.to(airA_, kInvTick);
    setOutputGain(p(pVolume) * 0.0125f * (1.0f - 0.45f * d));
}

// --- calls -------------------------------------------------------------------

void CritterEngine::voiceStart(unsigned index, int note, float velocity, bool legato) {
    Voice& v = voices_[index];
    v.target = static_cast<float>(note);
    v.velocity = velocity;
    v.held = true;
    v.fade = 1.0f;
    if (legato && v.active) return; // the same breath, a new pitch
    v.note = target(pGlide) > 2.0f && hasLast_ ? lastNote_ : v.target;
    v.active = true;
    v.opening = !hasLast_;
    v.count = flock_;
    const bool song = melodic();
    for (unsigned i = 0; i < kMaxFlock; ++i) {
        Animal& a = v.flock[i];
        if (i >= v.count) { a.stage = Stage::Idle; continue; }
        a.rng.seed(seeds_.nextU32());
        a.voice.seed(a.rng.nextU32());
        // Alternate sides from the middle outwards; the first one leads.
        const float place = v.count == 1 ? 0.0f : (static_cast<float>(i) / static_cast<float>(v.count - 1u)) * 2.0f - 1.0f;
        const float wide = place * (1.6f - 0.6f * std::fabs(place)) + 0.12f * random(a) * (v.count > 1 ? 1.0f : 0.0f);
        const float pan = clampf(wide * target(pSpread) * 0.01f, -1.0f, 1.0f);
        a.panL = std::sqrt(0.5f * (1.0f - 0.97f * pan));
        a.panR = std::sqrt(0.5f * (1.0f + 0.97f * pan));
        const float off = v.count == 1 ? 0.0f : random(a) * target(pDetune) * 0.01f;
        a.detune = off * (song ? 0.45f : 5.0f);
        a.scale = exp2Fast(off * (song ? 0.22f : 0.30f));
        a.drift = a.driftTarget = a.sway = a.moodTarget = 0.0f;
        a.vib = a.rng.nextU32();
        a.trill = 0;
        a.phrase = nullptr;
        a.stage = Stage::Wait;
        a.fresh = a.due = true;
        a.pause = false;
        const float loose = target(pLoose) * 0.01f;
        a.wait = i == 0 ? 0.0f : 0.5f * (1.0f + random(a)) * loose * (song ? 0.16f : 0.9f);
        // The first phrase is chosen by the next control tick, which knows the mood.
    }
    lastNote_ = v.target;
    hasLast_ = true;
}

void CritterEngine::voiceRelease(unsigned index) {
    voices_[index].held = false;
}

void CritterEngine::startPhrase(Voice& v, Animal& a) {
    const float vary = target(pVary) * 0.01f;
    const Phrase* chosen = &sp_->phrases[sp_->sing];
    if (!melodic()) {
        // Any phrase whose mood range holds the current mood; not the same one
        // twice while there is a choice.
        const float mood = clampf(mood_ + (v.velocity - 0.75f) * p(pVelocity) * 0.004f + 0.06f * random(a), 0.0f, 1.0f);
        const Phrase* fits[12];
        unsigned n = 0;
        for (unsigned i = 0; i < sp_->phraseCount && n < 12; ++i) {
            const Phrase& ph = sp_->phrases[i];
            if (mood >= ph.moodLo && mood <= ph.moodHi) fits[n++] = &ph;
        }
        if (n > 0) {
            unsigned pick = (a.rng.nextU32() >> 16) % n;
            if (n > 1 && fits[pick] == a.phrase) pick = (pick + 1) % n;
            // A key usually opens with the species' signature call; without
            // variation that is the only one, and after a reset it comes first.
            if (vary < 0.01f || (a.fresh && (v.opening || random(a) > 0.4f * vary - 1.0f))) pick = 0;
            chosen = fits[pick];
        }
        a.repeats = chosen->repeatMin + (a.rng.nextU32() >> 16) % (chosen->repeatMax - chosen->repeatMin + 1u);
        a.index = 0;
    } else {
        a.repeats = 1;
        a.index = chosen->main;
    }
    a.phrase = chosen;
    a.callPitch = random(a) * vary * (melodic() ? 0.0f : sp_->vary);
    a.callTime = 1.0f + 0.14f * vary * random(a);
    a.callLevel = 1.0f - 0.12f * vary * (1.0f + random(a));
}

void CritterEngine::startSyllable(Animal& a) {
    const float vary = target(pVary) * 0.01f;
    const Syllable& s = a.phrase->syllables[a.index];
    a.syl = s;
    const float bent = melodic() ? 0.0f : 0.35f * vary * sp_->vary; // each point of the gesture misses a little
    a.pitch.set(s.p0 + bent * random(a), s.p1 + bent * random(a), s.p2 + bent * random(a), s.mid);
    a.mouth.set(s.m0, s.m1, s.m2, s.mid);
    a.holdPitch = a.pitch.at(s.hold);
    const float seconds = std::max(0.02f, s.ms * 0.001f * timeScale_ * a.callTime * (1.0f + 0.10f * vary * random(a)));
    a.step = frameSeconds() / seconds;
    if (melodic()) a.step = frameSeconds() * s.hold / (target(pOnset) * 0.001f);
    a.t = 0.0f;
    a.held = 0.0f;
    a.passed = false;
    a.wobble = 0.0f;
    a.stage = Stage::Sing;
    a.fresh = a.pause = false;
    a.voice.begin(power_[sp_ - kBestiary]);
}

void CritterEngine::endSyllable(Voice& v, Animal& a) {
    const float vary = target(pVary) * 0.01f;
    const float jitter = 1.0f + 0.18f * vary * random(a);
    a.amp = 0.0f;
    const bool more = v.held || pi(pKeyOff) == Whole;
    const bool song = melodic();
    if (!song && more) {
        if (++a.index < a.phrase->count || (--a.repeats > 0 && (a.index = 0, true))) {
            a.wait = a.syl.gapMs * 0.001f * timeScale_ * a.callTime * jitter;
            a.stage = Stage::Wait;
            return;
        }
    }
    const float chatter = p(pChatter) * 0.01f;
    if (!v.held || chatter < 0.005f) { a.stage = Stage::Idle; return; }
    // Pause: about 5 times the species' own rest at the bottom of CHATTER, its
    // own in the middle, breathless at the top.
    const float breath = (0.75f + 0.5f * vary * (0.5f + 0.5f * random(a))) * timeScale_;
    a.wait = song ? 0.02f + 0.5f * (1.0f - chatter) * jitter
                  : a.syl.gapMs * 0.0004f * timeScale_ + a.phrase->restSeconds * breath * exp2Fast(2.4f - 4.8f * chatter) *
                        (1.2f - 0.5f * clampf(mood_, 0.0f, 1.0f));
    a.stage = Stage::Wait;
    a.pause = true;
    startPhrase(v, a);
}

void CritterEngine::controlAnimal(Voice& v, Animal& a) {
    const float dt = frameSeconds();
    if (a.stage == Stage::Idle) { a.voice.mute(); return; }
    if (a.stage == Stage::Wait) {
        // A key released during a pause ends the conversation.
        if (!v.held && !a.fresh && (a.pause || pi(pKeyOff) != Whole)) { a.stage = Stage::Idle; return; }
        a.wait -= dt;
        if (a.wait <= 0.0f) {
            if (a.fresh) startPhrase(v, a);
            startSyllable(a);
        }
    }
    const Species& sp = *sp_;
    const Syllable& s = a.syl;
    const bool song = melodic();

    // --- where in the gesture ---
    float envelope = 0.0f;
    if (a.stage == Stage::Sing) {
        const float chatter = p(pChatter) * 0.01f;
        const bool main = a.phrase && s.hold > 0.0f && (song || a.index == a.phrase->main);
        if (a.t >= s.hold && !a.passed && main) {
            float limit = 1.0e9f;
            if (song) { if (chatter >= 0.005f) limit = 0.03f + 2.5f * (1.0f - chatter) * (1.0f - chatter); }
            else if (!sp.endless || a.syl.ms < 1500.0f) limit = std::max(0.0f, a.phrase->breathSeconds - 0.45f) * timeScale_ * a.callTime * (a.repeats > 1 ? 0.25f : 1.0f);
            if (v.held && a.held < limit) a.held += dt;
            else {
                a.passed = true;
                if (song) a.step = dt * (1.0f - s.hold) / (target(pRelease) * 0.001f);
            }
            if (!a.passed) a.t = s.hold;
        }
        if (a.t < s.hold || a.passed || !main) a.t += a.step;
        if (a.t >= 1.0f) {
            endSyllable(v, a);
        } else {
            envelope = smooth01(a.t / s.attack) * smooth01((1.0f - a.t) / s.release);
            envelope *= s.level * a.callLevel;
        }
    }

    // --- slow life ---
    a.wobble -= dt;
    if (a.wobble <= 0.0f) {
        a.wobble = 0.09f + 0.06f * random(a);
        a.driftTarget = random(a);
        a.moodTarget = random(a);
    }
    a.drift += (a.driftTarget - a.drift) * 0.008f;
    a.sway += (a.moodTarget - a.sway) * 0.005f; // mouth and strain wander on their own
    const float mood = clampf(mood_ + (v.velocity - 0.75f) * p(pVelocity) * 0.006f, 0.0f, 1.0f);
    const float vary = p(pVary) * 0.01f;

    // --- pitch ---
    float semis = a.pitch.at(a.t);
    float note;
    if (song) {
        note = v.note + octave_ + (semis - a.holdPitch) * p(pContour) * 0.01f + a.detune + 0.03f * a.drift * vary;
    } else {
        note = sp.note + v.note - 60.0f + pitchShift_ + a.holdPitch + (semis - a.holdPitch) * p(pContour) * 0.01f + a.detune +
               a.callPitch + (mood - 0.4f) * sp.arousal + (sp.endless ? 0.8f : 0.25f) * a.drift * vary;
    }
    note += ageWobble_ * 0.35f * a.drift;
    a.vib += static_cast<std::uint32_t>(sp.vibHz * dt * 4294967296.0f);
    const float depth = (song ? (sp.vibHz > 3.0f ? 0.4f : 0.15f) : 1.0f) * sp.vibSemis; // a slow wander would read as bad tuning
    const float vibFade = clampf(a.held * 2.5f, 0.0f, 1.0f);
    float vibrato = depth * sinPhase(a.vib);
    const float extra = p(pVibrato) * 0.01f * (song ? vibFade : 1.0f) + 0.7f * pressure();
    if (extra > 0.001f) {
        a.trill += static_cast<std::uint32_t>(p(pVibRate) * dt * 4294967296.0f);
        vibrato += extra * sinPhase(a.trill);
    }
    const float rate = p(pTrillRate) * (1.0f + 0.25f * (mood - 0.4f));
    const float pulse = (s.pulse0 + (s.pulse1 - s.pulse0) * a.t) * rate;
    CreatureVoice::Frame f;
    f.pulseHz = pulse;
    f.pulseDepth = s.pulseAm * trillMod_;
    f.pulseDuty = s.duty;
    if (s.pulseFm > 0.0f) { // the pitch side of a trill runs with the gate
        a.trill += extra > 0.001f ? 0u : static_cast<std::uint32_t>(pulse * dt * 4294967296.0f);
        vibrato += s.pulseFm * trillMod_ * (song ? 0.10f : 0.5f) * sinPhase(a.trill);
    }
    note += vibrato + bendSemis_;
    f.hz = noteToHz(note);

    // --- organ ---
    const int organ = pi(pOrgan);
    f.organ = organ == 0 ? sp.organ : (organ == 1 ? Organ::Syrinx : Organ::Folds);
    const float excess = mood > 0.6f ? (mood - 0.6f) : 0.0f;
    const float effort = clampf(p(pEffort) * 0.01f + (mood - 0.4f) * 0.8f, -1.0f, 1.0f);
    float open = sp.open;
    if (f.organ != sp.organ) open = f.organ == Organ::Folds ? 0.55f : 0.35f;
    if (f.organ == Organ::Folds) f.open = clampf(open * (1.0f - 0.45f * effort), 0.12f, 0.9f);
    else f.open = clampf(open * (1.0f + 2.0f * effort), 0.0f, 0.8f);
    f.tiltHz = sp.tiltHz * exp2Fast(1.5f * effort);
    const float knob = clampf(roughMod_, -1.0f, 1.0f);
    float rough = s.rough * (knob < 0.0f ? 1.0f + knob : 1.0f) + (knob > 0.0f ? knob : 0.0f) + ageRough_ + 0.5f * excess;
    rough *= 1.0f + 0.5f * a.sway * vary;
    if (song) rough = std::min(rough, 0.45f + 0.55f * std::max(knob, 0.0f)); // a melody needs a pitch
    f.rough = rough;
    f.jitter = sp.jitter * (song ? 0.5f : 1.0f) + 0.02f * ageRough_;
    const float air = p(pBreath) * 0.01f;
    float breath = s.breath * (song ? 0.45f : 1.0f);
    breath = air < 0.0f ? breath * (1.0f + air) : breath + (1.0f - breath) * air * air;
    f.voice = std::min(1.0f, 2.0f * (1.0f - breath));
    f.breath = 1.6f * std::min(1.0f, 2.0f * breath);
    const float tw = p(pTwin) * 0.01f;
    f.twin = clampf(tw < 0.0f ? s.twin * (1.0f + tw) : s.twin + tw, 0.0f, 1.0f);
    f.twinHz = f.twin > 0.0f ? f.hz * semisToRatio((song ? consonant(sp.twinSemis) : sp.twinSemis) + p(pTwinInt)) : f.hz;

    // --- tract ---
    const float open01 = clampf((0.5f + (a.mouth.at(a.t) - 0.5f) * p(pMove) * 0.01f) + mouthMod_ + 0.12f * a.sway * vary, 0.0f, 1.15f);
    // Other keys are other sizes of the same animal: its tract goes along, by
    // less than its pitch. A melody is sung by one throat.
    const float scale = tractScale_ * a.scale * (song ? 1.0f : exp2Fast((v.note - 60.0f) * (0.4f / 12.0f)));
    float follow = 1.0f;
    if (sp.track > 0.0f) follow = 1.0f + sp.track * (f.hz / (noteToHz(sp.note) * scale) - 1.0f);
    const float focus = exp2Fast(p(pFocus) * 0.018f);
    float previous = 0.0f;
    for (unsigned i = 0; i < CreatureVoice::kFormants; ++i) {
        float hz = (sp.closedHz[i] + (sp.openHz[i] - sp.closedHz[i]) * open01) * scale * follow;
        // A singer opens up when the tone passes the first resonance.
        const float floor = i == 0 ? f.hz : previous * 1.25f;
        if (hz < floor) hz = floor;
        previous = hz;
        f.formantHz[i] = hz;
        f.formantQ[i] = clampf(sp.q[i] * focus, 0.8f, 40.0f);
        f.formantGain[i] = std::max(0.0f, sp.closedGain[i] + (sp.openGain[i] - sp.closedGain[i]) * open01);
    }
    f.direct = sp.direct;
    // Lips and cheeks: a closed mouth also muffles the source itself.
    if (sp.organ == Organ::Folds) f.tiltHz *= 0.30f + 0.70f * open01;

    // --- loudness ---
    const float sens = p(pVelocity) * 0.01f;
    const float vel = 1.0f - sens + sens * v.velocity * (0.35f + 0.65f * v.velocity);
    const float swell = 0.92f + 0.08f * open01 + (sp.endless ? 0.35f : 0.20f) * a.drift * vary;
    const float level = kLevel * envelope * vel * swell * (0.8f + 0.35f * mood) * (1.0f + 0.4f * pressure()) * flockGain_ * v.fade *
                        (1.0f + 0.018f * p(pPluck)); // a note that only decays needs more start
    a.amp += (level - a.amp) * 0.58f; // ~1 ms: a stolen or restarted voice never clicks
    f.level = a.amp;
    f.panL = a.panL * 1.41f;
    f.panR = a.panR * 1.41f;
    a.voice.set(f, invSampleRate());
}

void CritterEngine::voiceControl(unsigned index) {
    Voice& v = voices_[index];
    v.note += (v.target - v.note) * glide_;
    if (!v.held && pi(pKeyOff) == Cut) {
        v.fade *= exp2Fast(-10.0f * tickSeconds() / (p(pRelease) * 0.001f));
    }
    // PLUCK: the breath runs out by itself, in 12 s at the bottom of the
    // control and in 70 ms at the top.
    const float pluck = p(pPluck) * 0.01f;
    if (pluck > 0.005f) v.fade *= exp2Fast(-10.0f * tickSeconds() / (12.0f * exp2Fast(-7.42f * pluck)));
    const bool faded = v.fade < 0.002f;
    if (faded) {
        for (Animal& a : v.flock) a.stage = Stage::Idle;
    }
    bool alive = !faded && v.held && p(pChatter) >= 0.5f;
    for (unsigned i = 0; i < v.count; ++i) {
        Animal& a = v.flock[i];
        // Every second tick is enough for a body; the pulse gate and the
        // cycles of the folds run at audio rate anyway.
        if (a.due) controlAnimal(v, a);
        a.due = !a.due;
        alive = alive || a.stage != Stage::Idle || !a.voice.silent();
    }
    v.active = alive;
}

void CritterEngine::voiceRender(unsigned index, float* l, float* r, unsigned n) {
    Voice& v = voices_[index];
    for (unsigned i = 0; i < v.count; ++i)
        if (!v.flock[i].voice.silent()) v.flock[i].voice.render(l, r, n);
}

void CritterEngine::onBus(float* l, float* r, unsigned n) {
    if (airA_ >= 1.0f && airCoef_.value >= 0.999f) return;
    for (unsigned i = 0; i < n; ++i) {
        const float a = airCoef_.next();
        air_[0][0] += (l[i] - air_[0][0]) * a;
        air_[0][1] += (air_[0][0] - air_[0][1]) * a;
        air_[1][0] += (r[i] - air_[1][0]) * a;
        air_[1][1] += (air_[1][0] - air_[1][1]) * a;
        l[i] = air_[0][1];
        r[i] = air_[1][1];
    }
}

} // namespace zero
