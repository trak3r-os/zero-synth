#include "engines/tract_engine.h"

#include <algorithm>

namespace zero {

using namespace dsp;
namespace tp = tract_param;

namespace {
enum P : unsigned {
    pMode, pSize, pKeySize, pPhrase, pPlay, pGlide, pOctave, pScoop,
    pTension, pBreath, pFry, pGrowl, pRough, pSubtone, pOvertone, pHarmonic,
    pVowel1, pVowel2, pMorph, pTongue, pHeight, pLips, pNasal, pRing,
    pEnvAmount, pEnvTime, pLfoAmount, pLfoRate, pLfoShape, pWheel,
    pOnset, pEnding, pConsTime, pConsLevel,
    pVibrato, pVibRate, pVibDelay, pEnsemble,
    pAttack, pDecay, pSustain, pRelease, pVelocity, pWidth, pVolume
};
constexpr unsigned kMuscle = 4;  // ticks between two orders to the tongue
constexpr float kFree = VocalTract::kOpen;
constexpr float kTurn = 1.0f / 4294967296.0f;
constexpr float kVoiceGain = 0.165f; // source level that brings the lips to line level
constexpr float kUsualLoudness = 0.61f; // mean output over source level, average of vowels and pitches
constexpr float kRide = 0.6f;        // share of the difference that is evened out
constexpr float kChest = 0.20f;      // how close the beatboxer holds the microphone
// Loudness of the vowels in this waveguide, evened out where the fader is too late.
constexpr float kVowelTrim[kVowelCount] = {1.0f, 1.33f, 1.37f, 1.12f, 1.30f, 1.19f, 1.22f, 1.26f, 1.41f, 1.19f};

using Sound = TractEngine::Sound;

// How each consonant is made. Times in ms at CONS TIME 1.
struct Consonant {
    float place;      // where the tube is narrowed, 0 glottis .. 1 lips
    float gap;        // cm2 left open there
    float hold, open; // time in that position, time to leave it
    float voice;      // vocal folds meanwhile
    float hiss;       // turbulence at the gap
    float breathing;  // ms of open glottis after the release (voice onset time)
    float pop;        // pressure let go at the release
    float velum;      // nose open, cm2; voiced stops leak a little, which is heard as their murmur
    float lips;       // rounding, octaves of area
    int shape;        // the tongue borrows this vowel's position, -1 = the coming vowel
};
constexpr int kU = static_cast<int>(Vowel::U), kI = static_cast<int>(Vowel::I);
constexpr Consonant kConsonants[static_cast<unsigned>(Sound::Count)] = {
    {1.00f, kFree, 0, 0, 1.0f, 0.0f, 0, 0.0f, 0.0f, 0.0f, -1},          // none
    {0.05f, kFree, 85, 40, 0.0f, 0.0f, 40, 0.0f, 0.0f, 0.0f, -1},       // h
    {1.00f, 0.0f, 90, 45, 0.85f, 0.0f, 0, 0.0f, 0.90f, 0.0f, -1},       // m
    {0.89f, 0.0f, 75, 45, 0.85f, 0.0f, 0, 0.0f, 0.80f, 0.0f, -1},       // n
    {0.89f, 0.35f, 75, 55, 0.90f, 0.0f, 0, 0.0f, 0.0f, 0.0f, -1},       // l
    {0.88f, 0.03f, 24, 26, 0.70f, 0.0f, 0, 0.0f, 0.0f, 0.0f, -1},       // r, one tap
    {0.88f, 0.03f, 190, 26, 0.90f, 0.0f, 0, 0.0f, 0.0f, 0.0f, -1},      // rr, trilled
    {1.00f, kFree, 45, 110, 0.90f, 0.0f, 0, 0.0f, 0.0f, -1.0f, kU},     // w
    {0.75f, kFree, 45, 110, 0.90f, 0.0f, 0, 0.0f, 0.0f, 0.0f, kI},      // y
    {1.00f, 0.0f, 55, 26, 0.75f, 0.4f, 0, 0.5f, 0.06f, 0.0f, -1},       // b
    {0.89f, 0.0f, 50, 28, 0.75f, 0.5f, 0, 0.6f, 0.06f, 0.0f, -1},       // d
    {0.64f, 0.0f, 55, 44, 0.75f, 0.5f, 6, 0.6f, 0.06f, 0.0f, -1},       // g
    {1.00f, 0.0f, 8, 24, 0.0f, 0.8f, 48, 1.3f, 0.0f, 0.0f, -1},         // p
    {0.90f, 0.0f, 8, 26, 0.0f, 0.9f, 55, 1.2f, 0.0f, 0.0f, -1},         // t
    {0.64f, 0.0f, 8, 40, 0.0f, 0.9f, 60, 1.2f, 0.0f, 0.0f, -1},         // k
    {0.83f, 0.15f, 85, 35, 0.0f, 0.55f, 20, 1.2f, 0.0f, -0.7f, -1},      // ch
    {0.93f, 0.14f, 115, 40, 0.0f, 0.55f, 10, 0.0f, 0.0f, 0.0f, -1},      // s
    {0.83f, 0.17f, 115, 45, 0.0f, 0.42f, 10, 0.0f, 0.0f, -0.9f, -1},     // sh
    {0.99f, 0.10f, 105, 35, 0.0f, 1.5f, 10, 0.0f, 0.0f, 0.0f, -1},     // f
    {0.99f, 0.14f, 70, 35, 0.70f, 0.45f, 0, 0.0f, 0.0f, 0.0f, -1},      // v
    {0.93f, 0.16f, 85, 35, 0.65f, 0.38f, 0, 0.0f, 0.0f, 0.0f, -1},      // z
};
const Consonant& consonant(Sound s) { return kConsonants[static_cast<unsigned>(s)]; }

// Turbulence of a jet: it needs a narrow gap and enough air through it. Air
// flow is set by the wider of the two valves in series, glottis (0.35 cm2 when
// breathing) and gap; shut gives silence, open gives no jet.
float turbulence(float gap) {
    return gap / (gap + 0.05f) * (0.1225f / (0.1225f + gap * gap));
}

// Mouth drums, one per key of the octave.
struct MouthDrum {
    Vowel shape;
    float hz, hzEnd, drop;       // voiced part: pitch from, to, and the time of the fall (ms)
    float voice, voiceMs;
    float place, gap, hiss, hissMs, hissDelay;
    float pop, lips, velum;
};
constexpr MouthDrum kDrums[12] = {
    {Vowel::O, 210, 50, 28, 2.6f, 95, 1.00f, 0.10f, 0.5f, 9, 0, 1.6f, 0.0f, 0.0f},     // kick: lips pop, throat drops
    {Vowel::A, 1150, 820, 6, 3.2f, 9, 0.64f, 0.20f, 1.0f, 7, 0, 1.2f, 0.0f, 0.0f},     // rim: tongue click
    {Vowel::AE, 260, 165, 20, 0.9f, 45, 0.84f, 0.18f, 1.5f, 75, 4, 1.6f, -0.3f, 0.0f}, // snare: "ksh"
    {Vowel::UH, 300, 250, 10, 0.0f, 10, 0.86f, 0.16f, 2.6f, 50, 12, 1.9f, -0.5f, 0.0f}, // clap: "tch"
    {Vowel::UH, 230, 130, 25, 0.8f, 45, 0.96f, 0.13f, 3.4f, 80, 3, 2.0f, 0.3f, 0.0f},  // snare 2: "pff"
    {Vowel::O, 160, 78, 60, 2.0f, 170, 0.89f, 5.00f, 0.0f, 5, 0, 0.9f, 0.0f, 0.5f},    // low tom: "doom"
    {Vowel::I, 900, 900, 5, 0.0f, 5, 0.93f, 0.13f, 1.4f, 20, 2, 0.8f, 0.0f, 0.0f},     // closed hat: "ts"
    {Vowel::O, 220, 112, 55, 1.8f, 145, 0.89f, 5.00f, 0.0f, 5, 0, 0.9f, 0.0f, 0.5f},   // mid tom
    {Vowel::I, 900, 900, 5, 0.0f, 5, 0.91f, 0.14f, 1.2f, 10, 0, 1.0f, 0.0f, 0.0f},     // pedal hat: "t"
    {Vowel::A, 300, 160, 50, 1.6f, 120, 0.89f, 5.00f, 0.0f, 5, 0, 0.9f, 0.0f, 0.4f},   // high tom
    {Vowel::I, 900, 900, 5, 0.0f, 5, 0.93f, 0.14f, 1.4f, 170, 2, 0.8f, 0.0f, 0.0f},    // open hat: "tsss"
    {Vowel::A, 190, 95, 90, 1.5f, 150, 0.05f, kFree, 0.0f, 5, 0, 0.0f, 0.0f, 0.0f},    // grunt: "huh"
};
} // namespace

TractEngine::TractEngine() : VaEngineBase("tract", "TRACT", EngineCategory::Simulation, kVoices) {
    info_.tagline = "Human vocal tract";
    const std::vector<std::string> vowels = {"A", "E", "I", "O", "U", "EH", "AE", "UH", "UE", "ER"};
    const std::vector<std::string> sounds = {"NONE", "H", "M", "N", "L", "R", "RR", "W", "Y", "B", "D",
                                             "G", "P", "T", "K", "CH", "S", "SH", "F", "V", "Z"};
    section("VOICE");
    addEnum(tp::kMode, "MODE", {"SOLO", "DUET", "CHOIR", "ROBOT", "BEATBOX"}, 0);
    addExp(tp::kSize, "SIZE", 7.0f, 28.0f, 17.0f, "cm");
    add(tp::kKeySize, "KEY SIZE", 0.0f, 1.0f, 0.3f);
    addEnum(tp::kPhrase, "PHRASE", {"OFF", "LA LA", "SOLFEGE", "DOO WOP", "ALELUYA", "SCAT", "MANTRA", "FARM", "GIBBER"}, 0);
    addEnum(tp::kPlay, "PLAY", {"POLY", "MONO", "LEGATO"}, 0);
    add(tp::kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");
    addEnum(tp::kOctave, "OCTAVE", {"-2", "-1", "0", "+1", "+2"}, 2);
    add(tp::kScoop, "SCOOP", -12.0f, 12.0f, 1.0f, "st");
    section("FOLDS");
    add(tp::kTension, "TENSION", 0.0f, 1.0f, 0.5f);
    add(tp::kBreath, "BREATH", 0.0f, 1.0f, 0.12f);
    add(tp::kFry, "FRY", 0.0f, 1.0f, 0.0f);
    add(tp::kGrowl, "GROWL", 0.0f, 1.0f, 0.0f);
    add(tp::kRough, "ROUGH", 0.0f, 1.0f, 0.08f);
    add(tp::kSubtone, "SUBTONE", 0.0f, 1.0f, 0.0f);
    add(tp::kOvertone, "OVERTONE", 0.0f, 1.0f, 0.0f);
    add(tp::kHarmonic, "HARMONIC", 3.0f, 20.0f, 8.0f);
    section("VOWEL");
    addEnum(tp::kVowel1, "VOWEL 1", vowels, 0);
    addEnum(tp::kVowel2, "VOWEL 2", vowels, 3);
    add(tp::kMorph, "MORPH", 0.0f, 1.0f, 0.0f);
    add(tp::kTongue, "TONGUE", -1.0f, 1.0f, 0.0f);
    add(tp::kHeight, "HEIGHT", -1.0f, 1.0f, 0.0f);
    add(tp::kLips, "LIPS", -1.0f, 1.0f, 0.0f);
    add(tp::kNasal, "NASAL", 0.0f, 1.0f, 0.0f);
    add(tp::kRing, "RING", 0.0f, 1.0f, 0.3f);
    section("MOVE");
    add(tp::kEnvAmount, "ENV AMT", -1.0f, 1.0f, 0.0f);
    addExp(tp::kEnvTime, "ENV TIME", 0.02f, 6.0f, 0.25f, "s");
    add(tp::kLfoAmount, "LFO AMT", 0.0f, 1.0f, 0.0f);
    addExp(tp::kLfoRate, "LFO RATE", 0.03f, 20.0f, 0.5f, "Hz");
    addEnum(tp::kLfoShape, "LFO SHAPE", {"SINE", "TRI", "SAW UP", "SAW DN", "SQUARE", "S+H", "RANDOM"}, 0);
    addEnum(tp::kWheel, "WHEEL", {"MORPH", "VIBRATO", "GROWL", "TONGUE", "OVERTONE"}, 0);
    section("SPEECH");
    addEnum(tp::kOnset, "ONSET", sounds, 0);
    addEnum(tp::kEnding, "ENDING", sounds, 0);
    addExp(tp::kConsTime, "CONS TIME", 0.25f, 4.0f, 1.0f, "x");
    add(tp::kConsLevel, "CONS LVL", 0.0f, 1.0f, 0.5f);
    section("VIBRATO");
    add(tp::kVibrato, "VIBRATO", 0.0f, 200.0f, 30.0f, "ct");
    addExp(tp::kVibRate, "VIB RATE", 1.0f, 12.0f, 5.5f, "Hz");
    add(tp::kVibDelay, "VIB DELAY", 0.0f, 2.0f, 0.4f, "s");
    add(tp::kEnsemble, "ENSEMBLE", 0.0f, 1.0f, 0.4f);
    section("LEVEL");
    addExp(tp::kAttack, "ATTACK", 0.002f, 4.0f, 0.02f, "s");
    addExp(tp::kDecay, "DECAY", 0.02f, 8.0f, 0.5f, "s");
    add(tp::kSustain, "SUSTAIN", 0.0f, 1.0f, 0.85f);
    addExp(tp::kRelease, "RELEASE", 0.02f, 8.0f, 0.12f, "s");
    add(tp::kVelocity, "VELOCITY", 0.0f, 1.0f, 0.5f);
    add(tp::kWidth, "WIDTH", 0.0f, 1.0f, 0.5f);
    add(tp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "MORPH", tp::kMorph);
    aliasMacro(22, "SIZE", tp::kSize);
    aliasMacro(23, "TENSION", tp::kTension);
    aliasMacro(24, "GROWL", tp::kGrowl);
}

bool TractEngine::onInitialize() {
    for (unsigned i = 0; i < kTractGrid; ++i) {
        const float x = (static_cast<float>(i) + 0.5f) / static_cast<float>(kTractGrid);
        auto bump = [x](float centre) { // raised cosine, 0.3 wide on each side
            const float d = (x - centre) * (1.0f / 0.3f);
            return d < -1.0f || d > 1.0f ? 0.0f : 0.5f + 0.5f * sinTurnsBipolar(0.25f - 0.5f * (d < 0.0f ? -d : d));
        };
        tongue_[i] = 1.4f * (bump(0.30f) - bump(0.70f));
        jaw_[i] = 1.1f * sinTurnsBipolar(0.25f - 0.5f * x);
    }
    return true;
}

void TractEngine::onReset() {
    if (!cold_) return; // only silence, not a reset(): the singers keep their own time
    cold_ = false;
    for (unsigned v = 0; v < kVoices; ++v) {
        voices_[v] = Voice{};
        voices_[v].env.setSampleRate(sampleRate() * kInvTick);
        for (auto& t : voices_[v].tract) t.prepare(sampleRate());
        voices_[v].rng.seed(v * 6151u + 29u);
        for (unsigned i = 0; i < kFolds; ++i) voices_[v].folds[i].rng.seed(v * 911u + i * 57u + 5u);
        voices_[v].vibrato.seed(v + 3u);
        voices_[v].lfo.seed(v + 40u);
        voices_[v].vibrato.reset(v * 0x2F1B4C77u);
        voices_[v].lfo.reset();
    }
    dice_.seed(77);
    air_.seed(5);
    breathZ_ = jetZ_ = lastJet_ = 0.0f;
    ticks_ = at_ = 0;
    tracts_ = foldsPerTract_ = 1;
    step_ = 0;
    lastNote_ = 60.0f;
}

// --- notes ----------------------------------------------------------------------

void TractEngine::nextSyllable(Voice& o, int note) {
    using S = Sound;
    using W = Vowel;
    static constexpr Syllable kLa[] = {{S::L, W::A, W::A, S::None}};
    // The key names itself: do re mi fa sol la si; sharps borrow the note below.
    static constexpr Syllable kDo = {S::D, W::O, W::O, S::None}, kRe = {S::R, W::E, W::E, S::None},
                              kMi = {S::M, W::I, W::I, S::None}, kFa = {S::F, W::A, W::A, S::None},
                              kSol = {S::S, W::O, W::O, S::L}, kLaNote = {S::L, W::A, W::A, S::None},
                              kSi = {S::S, W::I, W::I, S::None};
    static constexpr Syllable kSolfege[12] = {kDo, kDo, kRe, kRe, kMi, kFa, kFa, kSol, kSol, kLaNote, kLaNote, kSi};
    static constexpr Syllable kDooWop[] = {{S::D, W::U, W::U, S::None}, {S::W, W::O, W::A, S::P}, {S::SH, W::U, W::U, S::None},
                                           {S::B, W::O, W::O, S::M}, {S::D, W::I, W::I, S::None}, {S::D, W::A, W::UH, S::M}};
    static constexpr Syllable kAleluya[] = {{S::H, W::A, W::A, S::None}, {S::L, W::E, W::E, S::None},
                                            {S::L, W::U, W::U, S::None}, {S::Y, W::A, W::A, S::None}};
    static constexpr Syllable kScat[] = {{S::B, W::A, W::A, S::None}, {S::D, W::U, W::U, S::None}, {S::B, W::I, W::I, S::None},
                                         {S::D, W::A, W::A, S::P}, {S::Y, W::A, W::O, S::None}, {S::Z, W::UH, W::UH, S::None},
                                         {S::B, W::O, W::U, S::P}, {S::R, W::I, W::I, S::None}};
    static constexpr Syllable kMantra[] = {{S::None, W::A, W::U, S::M}, {S::None, W::A, W::A, S::None}, {S::H, W::U, W::U, S::M}};
    static constexpr Syllable kFarm[] = {{S::M, W::U, W::U, S::None}, {S::B, W::AE, W::EH, S::None}, {S::M, W::I, W::A, S::W},
                                         {S::W, W::U, W::O, S::F}, {S::K, W::AE, W::A, S::K}};
    auto pick = [&](const Syllable* list, unsigned count) { return list[step_++ % count]; };
    Syllable s{};
    switch (pi(pPhrase)) {
    case 1: s = pick(kLa, 1); break;
    case 2: s = kSolfege[note % 12]; break;
    case 3: s = pick(kDooWop, 6); break;
    case 4: s = pick(kAleluya, 4); break;
    case 5: s = pick(kScat, 8); break;
    case 6: s = pick(kMantra, 3); break;
    case 7: s = pick(kFarm, 5); break;
    case 8: { // gibberish: a language nobody speaks, but everybody pronounces it the same way
        const std::uint32_t r = dice_.nextU32() >> 8;
        s.onset = static_cast<Sound>(1u + r % 20u);
        s.from = static_cast<Vowel>((r >> 5) % 9u);
        s.to = static_cast<Vowel>((r >> 9) % 9u);
        static constexpr Sound kEnds[8] = {S::None, S::None, S::None, S::N, S::M, S::K, S::SH, S::L};
        s.ending = kEnds[(r >> 13) & 7u];
        break;
    }
    default:
        o.spoken = false;
        o.onset = static_cast<Sound>(pi(pOnset));
        o.ending = static_cast<Sound>(pi(pEnding));
        return;
    }
    o.spoken = true;
    o.onset = s.onset;
    o.ending = s.ending;
    o.vowel[0] = s.from;
    o.vowel[1] = s.to;
}

void TractEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& o = voices_[v];
    const bool drums = pi(pMode) == static_cast<int>(Mode::Beatbox);
    o.targetNote = static_cast<float>(note) + 12.0f * static_cast<float>(pi(pOctave) - 2);
    const bool gliding = p(pGlide) > 0.002f;
    if (!o.active) {
        for (auto& t : o.tract) t.reset();
        o.env.reset();
        o.whistle.reset();
        o.tip.reset();
        o.note = gliding && !drums ? lastNote_ : o.targetNote;
        o.voicing.snap(0.0f);
        o.breath.snap(0.0f);
        o.hiss.snap(0.0f);
        o.whistleMix.snap(0.0f);
        o.popLevel = o.rough = 0.0f;
        o.settled = false;
        o.heard = o.meant = 0.6f * kUsualLoudness * kVoiceGain; // a first guess: the ride starts from the middle
        o.loudness = 0.0f;
        o.fader = 1.0f;
        for (Folds& f : o.folds) { f.tilt = 0.0f; f.level = 1.0f; f.stretch = 1.0f; f.phase = o.rng.nextU32(); }
        o.folds[0].phase = 0;
        o.fresh = true;
        o.still = 0;
        o.sample = 0.0f;
    }
    if (!gliding) o.note = o.targetNote;
    lastNote_ = o.targetNote;
    const float amount = p(pVelocity);
    o.effort = 1.0f - amount + amount * (0.15f + 0.85f * velocity);
    o.held = true;
    o.closing = false;
    o.active = true;
    if (!legato || pi(pPhrase) != 0) {
        o.age = 0.0f;
        o.morphEnv = 1.0f;
        nextSyllable(o, note);
    }
    if (!legato) {
        o.scoop = 1.0f;
        o.sizeSpread = 0.02f * o.rng.next();
        o.vibrato.startFade();
        for (Folds& f : o.folds) f.driftTarget = o.rng.next();
        if (!o.spoken) o.lfo.retrigger();
    }
    if (drums) {
        o.drum = static_cast<unsigned>(note % 12);
        o.folds[0].phase = 0;
        o.age = 0.0f;
        o.popLevel = 0.0f;
        o.chestPhase = 0;
        o.fresh = true;
        for (auto& t : o.tract) t.reset();
    }
    o.env.setAdsr(p(pAttack), p(pDecay), p(pSustain), p(pRelease));
    o.env.noteOn();
    static constexpr float kPlace[kVoices] = {0.0f, -0.6f, 0.6f, -0.3f, 0.3f, 0.9f};
    const float pan = (pi(pPlay) != 0 || drums ? 0.0f : kPlace[v]) * 0.6f * p(pWidth);
    o.pan[0] = 1.0f - std::max(0.0f, pan);
    o.pan[1] = 1.0f + std::min(0.0f, pan);
    if (o.fresh) { o.panL.snap(o.pan[0]); o.panR.snap(o.pan[1]); }
}

void TractEngine::voiceRelease(unsigned v) {
    Voice& o = voices_[v];
    o.held = false;
    if (!o.closing) { o.closing = true; o.closingAge = 0.0f; }
    if (o.ending == Sound::None) o.env.noteOff();
}

void TractEngine::voiceKill(unsigned v) {
    Voice& o = voices_[v];
    o.active = o.held = o.closing = false;
    o.env.reset();
    o.voicing.snap(0.0f);
    o.breath.snap(0.0f);
    o.hiss.snap(0.0f);
    o.chest.snap(0.0f);
    cold_ = true;
}

// --- articulation -----------------------------------------------------------------

// What tongue, lips, nose and folds do right now, apart from the vowel.
TractEngine::Speech TractEngine::articulate(Voice& o) const {
    Speech s{kFree, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, -1, false};
    const float inv = 1000.0f / p(pConsTime);
    const float before = (o.age - tickSeconds()) * inv, t = o.age * inv;
    if (o.onset != Sound::None && !(o.closing && o.ending != Sound::None)) {
        const Consonant& c = consonant(o.onset);
        const float leave = c.hold + c.open;
        if (t < leave + c.breathing + 30.0f) {
            const float u = t < c.hold ? 0.0f : clampf((t - c.hold) / std::max(1.0f, c.open), 0.0f, 1.0f);
            s.active = true;
            s.place = c.place;
            if (c.gap < kFree && u < 1.0f) {
                s.gap = c.gap + 9.0f * u * u;
                if (o.onset == Sound::RR && t < c.hold) { // the tongue tip flutters in the air stream, 26 Hz
                    const float turn = t * 0.026f;
                    const float swing = sinTurnsBipolar(turn - static_cast<float>(static_cast<int>(turn + 0.5f)));
                    s.gap = 0.02f + 1.4f * std::max(0.0f, swing + 0.35f);
                }
            }
            s.velum = c.velum * (1.0f - u);
            s.blend = c.shape >= 0 ? 1.0f - u * u * (3.0f - 2.0f * u) : 0.0f;
            s.shape = c.shape;
            s.lips = c.lips * (1.0f - u);
            const float speak = c.hold + c.breathing;
            s.voice = t < speak ? c.voice : clampf(c.voice + (t - speak) * 0.06f, 0.0f, 1.0f);
            s.hiss = c.hiss * turbulence(std::min(s.gap, 12.0f));
            if (c.breathing > 0.0f && t < speak && t >= c.hold * (o.onset == Sound::H ? 0.0f : 1.0f)) s.aspiration = 0.8f;
            if (before < c.hold && t >= c.hold && c.gap < 0.2f) o.popLevel = std::max(o.popLevel, c.pop);
        }
    }
    if (o.closing && o.ending != Sound::None) {
        const Consonant& c = consonant(o.ending);
        const float e = o.closingAge * inv, shut = 45.0f;
        const float u = clampf(1.0f - e / shut, 0.0f, 1.0f);
        const bool stop = c.gap <= 0.0f && c.velum < 0.2f;
        const float held = shut + (stop ? 60.0f : std::max(90.0f, 1.4f * c.hold));
        s.active = true;
        s.place = c.place;
        s.shape = c.shape;
        s.lips = c.lips * (1.0f - u);
        s.blend = c.shape >= 0 ? 1.0f - u : 0.0f;
        if (e < held) {
            if (c.gap < kFree) s.gap = c.gap + 9.0f * u * u;
            s.velum = c.velum * (1.0f - u);
            s.voice = lerp(c.voice, 1.0f, u);
            s.hiss = c.hiss * turbulence(std::min(s.gap, 12.0f)) * (1.0f - u);
            if (o.ending == Sound::H) s.aspiration = 0.7f * (1.0f - u);
        } else {
            // The stop lets go, everything else just stops.
            const float after = clampf((e - held) / 30.0f, 0.0f, 1.0f);
            if (c.gap < kFree) s.gap = c.gap + (stop ? 9.0f * after * after : 0.0f);
            s.velum = c.velum;
            s.voice = stop ? 0.0f : c.voice;
            s.hiss = c.hiss * turbulence(std::min(s.gap, 12.0f));
            if (stop && (o.closingAge - tickSeconds()) * inv < held) o.popLevel = 0.8f * c.pop;
        }
        if (e >= held && !o.env.releasing()) o.env.noteOff();
    }
    return s;
}

void TractEngine::drumControl(Voice& o, Speech& s, float& hz, float& level) {
    const MouthDrum& d = kDrums[o.drum];
    const float scale = 1000.0f / p(pConsTime);
    const float t = o.age * scale;
    const float up = exp2Fast((o.targetNote - 60.0f - static_cast<float>(o.drum)) * (1.0f / 48.0f)); // other octaves: other mouths
    hz = (d.hzEnd + (d.hz - d.hzEnd) * exp2Fast(-1.4427f * t / d.drop)) * up;
    s.active = true;
    s.voice = d.voice * exp2Fast(-1.4427f * t / d.voiceMs) * std::min(1.0f, t * 0.4f);
    s.place = d.place;
    s.lips = d.lips;
    s.velum = d.velum * clampf(t * 0.012f, 0.0f, 1.0f);
    const float since = t - d.hissDelay;
    s.gap = d.gap;
    if (d.gap < kFree) s.gap = d.gap + 7.0f * clampf((since - 2.2f * d.hissMs) / 60.0f, 0.0f, 1.0f);
    s.hiss = since >= 0.0f ? d.hiss * turbulence(std::min(s.gap, 12.0f)) * exp2Fast(-1.4427f * since / d.hissMs) : 0.0f;
    if (o.age <= tickSeconds()) o.popLevel = d.pop;
    level = 1.0f;
    if (t > 7.0f * std::max(d.voiceMs, d.hissMs) + 60.0f) o.active = false;
}

void TractEngine::voiceControl(unsigned v) {
    Voice& o = voices_[v];
    const float dt = tickSeconds();
    const Mode mode = static_cast<Mode>(pi(pMode));
    const Wheel wheel = static_cast<Wheel>(pi(pWheel));
    const bool robot = mode == Mode::Robot, drums = mode == Mode::Beatbox;
    const float wheelUp = modWheel();
    auto dest = [&](Wheel w) { return wheel == w ? wheelUp : 0.0f; };
    o.age += dt;
    if (o.closing) o.closingAge += dt;
    o.panL.to(o.pan[0], kInvTick);
    o.panR.to(o.pan[1], kInvTick);

    // Lungs.
    const float sung = o.env.next();
    if (!o.env.active() && !drums) { // let the mouth ring out, then leave
        if (++o.still > static_cast<unsigned>(0.05f / dt)) { o.active = false; return; }
    } else if (!drums) {
        o.still = 0;
    }
    Speech s = drums ? Speech{kFree, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, -1, false} : articulate(o);
    const float effort = clampf(o.effort + 0.35f * pressure(), 0.0f, 1.3f);

    // Pitch.
    if (o.note != o.targetNote) {
        const float glide = p(pGlide);
        const float gap = o.targetNote - o.note;
        if (glide <= 0.002f || (gap < 0.005f && gap > -0.005f)) o.note = o.targetNote;
        else o.note += gap * std::min(1.0f, 3.5f * dt / glide);
    }
    const float rough = clampf(p(pRough), 0.0f, 1.0f);
    o.scoop *= 1.0f - std::min(1.0f, dt / 0.055f);
    const float vibDepth = p(pVibrato) * 0.01f + 1.0f * dest(Wheel::Vibrato) + 0.35f * pressure();
    const float vib = o.vibrato.tick(p(pVibRate) * (1.0f + 1.5f * o.sizeSpread), dt, LfoShape::Sine, p(pVibDelay));
    float note = o.note + bend() - p(pScoop) * o.scoop + (robot ? 0.0f : vib * vibDepth);
    if (robot) note = static_cast<float>(static_cast<int>(note + 0.5f));
    if (o.closing && o.ending == Sound::None && !robot) note -= 0.5f * std::min(1.0f, o.closingAge * 6.0f); // the sigh
    float hz = noteToHz(note), drumLevel = 1.0f;
    if (drums) drumControl(o, s, hz, drumLevel);
    hz = clampf(hz, 8.0f, 0.2f * sampleRate());
    const float ensemble = p(pEnsemble);
    const unsigned folds = foldsPerTract_ * tracts_;
    static constexpr float kDetune[kFolds] = {-0.31f, 0.37f, 1.0f, -0.93f};
    for (unsigned i = 0; i < folds; ++i) {
        Folds& f = o.folds[i];
        if (!robot && o.rng.next() > 1.0f - 5.0f * dt) f.driftTarget = o.rng.next();
        f.drift += (f.driftTarget - f.drift) * std::min(1.0f, 3.0f * dt);
        float cents = robot ? 0.0f : (2.0f + 16.0f * rough) * f.drift;
        if (folds > 1) cents += ensemble * (17.0f * kDetune[i] + 14.0f * f.drift);
        f.inc = static_cast<std::uint32_t>(hz * (1.0f + cents * 0.00057779f) * invSampleRate() * 4294967296.0f);
    }

    const float tension = clampf(p(pTension), 0.0f, 1.0f), breath = clampf(p(pBreath), 0.0f, 1.0f);
    const float press = clampf(0.62f * tension + 0.42f * effort - 0.25f * breath, 0.0f, 1.0f);

    // Coarse flesh: the slow flutter that makes a scream a scream, 30..150 Hz.
    o.rumble += (o.rng.next() - o.rumble) * std::min(1.0f, 6.28f * 110.0f * dt);
    o.rough += (o.rumble - o.rough) * std::min(1.0f, 6.28f * 35.0f * dt);
    const float shake = 1.0f + 5.0f * rough * rough * (o.rumble - o.rough);

    const float lungs = drums ? drumLevel : sung * (0.12f + 0.88f * effort * effort);
    const float whisper = clampf(2.0f * breath - 1.0f, 0.0f, 1.0f);
    const float crowd = folds == 1 ? 1.0f : folds == 2 ? 0.72f : 0.62f;
    const float voiced = kVoiceGain * lungs * crowd * clampf(s.voice, 0.0f, 4.0f) * std::max(0.0f, shake) * (1.0f - whisper) * (1.7f - 0.9f * press);
    o.voicing.to(voiced, kInvTick);
    const float air = kVoiceGain * (drums ? std::min(1.0f, 0.5f * s.voice + s.hiss) : lungs) * (0.03f + 0.75f * breath * breath + 1.1f * s.aspiration * p(pConsLevel));
    o.breath.to(air * (o.closing && o.ending == Sound::None ? 1.4f : 1.0f), kInvTick);
    o.chest.to(drums ? kChest * s.voice * effort : 0.0f, kInvTick);
    o.popLevel *= 1.0f - std::min(1.0f, dt / 0.0045f);
    const float consonants = p(pConsLevel) * p(pConsLevel) * 4.0f * (0.35f + 0.65f * effort) * (drums ? 1.0f : std::max(sung, 0.5f * o.popLevel));
    o.hiss.to(1.6f * kVoiceGain * consonants * (s.hiss + 0.6f * o.popLevel * o.popLevel), kInvTick);

    // A harmonic on top of a formant is 10 dB louder than one beside it. The
    // engineer rides the fader against the effort, not against the player:
    // what is evened out is the tract, velocity and envelope stay.
    const float heard = o.loudness * kInvTick;
    o.loudness = 0.0f;
    if (!drums && !s.active && !o.closing) {
        const float follow = std::min(1.0f, dt / 0.045f);
        o.heard += (heard - o.heard) * follow;
        o.meant += (kUsualLoudness * kVoiceGain * lungs * crowd - o.meant) * follow;
        if (o.meant > 1.0e-4f) {
            const float wanted = clampf(exp2Fast(-kRide * VocalTract::log2Fast(o.heard / o.meant + 1.0e-4f)), 0.35f, 2.8f);
            o.fader += (wanted - o.fader) * follow;
        }
    }

    // The two cavities close in once the vowel stands: a burst must not ring them.
    o.whistleMix.to(p(pOvertone) * (s.active ? 0.15f : std::min(1.0f, o.age * 20.0f)), 0.25f * kInvTick);

    // Decided once per tick, never per block.
    o.jetOn = o.hiss.value > 1.0e-7f || o.hiss.inc > 0.0f;
    o.chestOn = o.chest.value > 1.0e-5f || o.chest.inc > 0.0f;
    o.whistleOn = o.whistleMix.value > 0.002f || o.whistleMix.inc > 0.0f;

    o.morphEnv *= exp2Fast(-1.4427f * dt / p(pEnvTime) * 2.2f);
    if (o.morphEnv < 0.003f) o.morphEnv = 0.0f; // arrived: a tongue at rest costs nothing
    const float lfo = o.lfo.tick(p(pLfoRate), dt, static_cast<LfoShape>(pi(pLfoShape)));
    o.sample -= dt;
    // Muscles are slow: they get every fourth tick (1.5 ms), the voices in turn.
    if (!o.fresh && (ticks_ + v) % kMuscle != 0u) return;
    const bool frozen = robot && o.sample > 0.0f && !o.fresh; // the robot's tongue moves in steps
    if (!frozen) o.sample = std::max(0.0f, o.sample + 0.045f);

    // Folds: tense and loud means a short open phase and a bright closure.
    o.openQuotient = robot ? 0.35f : clampf(0.86f - 0.40f * tension - 0.12f * effort + 0.10f * breath, 0.32f, 0.92f);
    const float g = tanPi(std::min(0.42f, 1000.0f * exp2Fast(4.5f * press) * invSampleRate()));
    o.tiltCoef = std::min(1.0f, 2.0f * g / (1.0f + g));
    o.glottis = 0.90f - 0.16f * breath - 0.06f * (1.0f - tension);

    float morph;
    if (o.spoken) morph = 1.0f - o.morphEnv;
    else {
        o.vowel[0] = static_cast<Vowel>(pi(pVowel1));
        o.vowel[1] = static_cast<Vowel>(pi(pVowel2));
        morph = p(pMorph) + p(pEnvAmount) * o.morphEnv;
    }
    morph = clampf(morph + p(pLfoAmount) * 0.5f * lfo + dest(Wheel::Morph), 0.0f, 1.0f);
    if (drums) o.vowel[0] = kDrums[o.drum].shape;
    if (drums || o.vowel[0] == o.vowel[1]) morph = 0.0f;
    const float front = clampf(p(pTongue) + dest(Wheel::Tongue), -1.0f, 1.0f);
    // High notes: singers drop the jaw so that the first formant stays above the pitch.
    const float high = p(pHeight) - 0.05f * clampf(o.note - 60.0f, 0.0f, 24.0f);
    bool moving = !frozen && moveTongue(o, morph, front, high, s.shape, s.blend, robot);

    VocalTract::Pose pose;
    pose.logArea = o.shape;
    pose.length = clampf(p(pSize) * exp2Fast(-0.32f * p(pKeySize) * (o.targetNote - 57.0f) * (1.0f / 12.0f)) * (1.0f + o.sizeSpread), 6.0f, 28.5f);
    pose.lips = 1.6f * p(pLips) + s.lips;
    pose.larynx = p(pRing);
    pose.place = s.place;
    pose.gap = s.gap;
    pose.velum = std::max(s.velum, 0.9f * p(pNasal));
    auto differs = [](float x, float y, float tolerance) { return x - y > tolerance || y - x > tolerance; };
    if (!frozen && (differs(pose.length, o.posed.length, 0.002f) || differs(pose.lips, o.posed.lips, 0.004f) ||
        differs(pose.larynx, o.posed.larynx, 0.004f) || differs(pose.velum, o.posed.velum, 0.002f) ||
        pose.gap != o.posed.gap || o.fresh))
        moving = true;
    if (moving) o.posed = pose;
    for (unsigned i = 0; i < tracts_; ++i) {
        if (!moving) { o.tract[i].hold(); continue; }
        if (tracts_ > 1) pose.length = o.posed.length * (i == 0 ? 0.965f : 1.035f); // the choir mixes throats
        o.tract[i].pose(pose, kMuscle * kTick);
    }
    o.fresh = false;

    // Overtone singing: tongue root and tip make two small cavities whose
    // resonances merge into one needle on a single harmonic.
    if (p(pOvertone) > 0.002f || o.whistleMix.value > 0.002f) {
        const float h = static_cast<float>(static_cast<int>(clampf(p(pHarmonic) + 12.0f * dest(Wheel::Overtone), 2.0f, 24.0f) + 0.5f));
        o.harmonic += (h - o.harmonic) * std::min(1.0f, kMuscle * dt / 0.02f);
        // The source falls with frequency; the singer tunes the cavities harder.
        const float up = hz * o.harmonic * (1.0f / 850.0f);
        o.needle = clampf(up * up, 1.0f, 4.0f);
        const float at = std::min(hz * o.harmonic, 0.4f * sampleRate());
        o.whistle.set(at, 0.995f, invSampleRate(), kInvTick / kMuscle);
        o.tip.set(at, 0.985f, invSampleRate(), kInvTick / kMuscle);
    }
    // Vowels are evened out, as a singer does.
    const float even = lerp(kVowelTrim[static_cast<unsigned>(o.vowel[0])], kVowelTrim[static_cast<unsigned>(o.vowel[1])], morph);
    o.level.to(drums ? 0.72f : even * o.fader, kInvTick / kMuscle);
}

// The tongue follows its orders with some inertia. Returns whether it moved.
bool TractEngine::moveTongue(Voice& o, float morph, float front, float high, int borrowed, float blend, bool jump) {
    const Orders now{morph, front, high, blend, o.vowel[0], o.vowel[1], borrowed};
    if (o.settled && !o.fresh && now == o.orders) return false;
    o.orders = now;
    const float* a = VowelShapes::logArea(o.vowel[0]);
    const float* b = VowelShapes::logArea(o.vowel[1]);
    const float* c = borrowed >= 0 ? VowelShapes::logArea(static_cast<Vowel>(borrowed)) : a;
    const float follow = o.fresh || jump ? 1.0f : std::min(1.0f, kMuscle * tickSeconds() / 0.016f);
    float distance = 0.0f;
    for (unsigned i = 0; i < kTractGrid; i += 4) { // in fours: the FPU pipeline is eight deep
        float x[4];
        for (unsigned k = 0; k < 4; ++k) x[k] = a[i + k] + (b[i + k] - a[i + k]) * morph;
        // Tongue body forward: narrow palate, wide throat. Tongue high: the
        // mouth closes and the throat opens, which lowers the first formant.
        for (unsigned k = 0; k < 4; ++k) x[k] += front * tongue_[i + k] + high * jaw_[i + k];
        if (blend > 0.0f)
            for (unsigned k = 0; k < 4; ++k) x[k] += (c[i + k] - x[k]) * blend;
        for (unsigned k = 0; k < 4; ++k) x[k] -= o.shape[i + k];
        for (unsigned k = 0; k < 4; ++k) o.shape[i + k] += x[k] * follow;
        distance += x[0] * x[0] + x[1] * x[1] + x[2] * x[2] + x[3] * x[3];
    }
    o.settled = distance < 1.0e-4f;
    return true;
}

// --- sound -------------------------------------------------------------------------

// The folds just closed and start over: everything irregular happens here.
void TractEngine::newCycle(Folds& f) {
    const float rough = p(pRough), fry = p(pFry), sub = p(pSubtone);
    const float growl = clampf(p(pGrowl) + growlWheel_, 0.0f, 1.0f);
    ++f.count;
    const bool odd = (f.count & 1u) != 0u;
    float stretch = 1.0f, level = 1.0f;
    if (!robot_) { // nobody closes twice in the same way: jitter and shimmer
        stretch += (0.0025f + 0.030f * rough) * f.rng.next();
        level += (0.015f + 0.22f * rough) * f.rng.next();
    }
    if (fry > 0.0f) { // creak: long and short cycles in pairs, some of them missing
        const float loose = fry * f.rng.next();
        stretch *= 1.0f + (odd ? 0.24f : -0.24f) * fry + 0.07f * loose;
        level *= odd ? 1.0f - 0.92f * fry : 1.0f + 0.25f * loose;
    }
    if (sub > 0.0f && odd) level *= 1.0f - 0.95f * sub; // false folds shut every other cycle: an octave down
    if (growl > 0.0f) { // the false folds beat at the subharmonic nearest to 60 Hz and rattle
        const float hz = static_cast<float>(f.inc) * kTurn * sampleRate();
        const unsigned every = hz > 90.0f ? static_cast<unsigned>(hz * (1.0f / 60.0f) + 0.5f) : 2u;
        const float turn = static_cast<float>(f.count % every) / static_cast<float>(every);
        level *= 1.0f - growl * (0.42f + 0.42f * sinTurnsBipolar(turn < 0.25f ? turn + 0.25f : turn - 0.75f) + 0.16f * f.rng.next());
        stretch += 0.035f * growl * f.rng.next();
    }
    f.level = level;
    f.stretch = 1.0f / stretch;
}

void TractEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& o = voices_[v];
    if (!o.active) return;
    float source[2][kTick] = {}, hiss[kTick], out[2][kTick] = {};
    const std::uint32_t openTo = static_cast<std::uint32_t>(o.openQuotient * 4294967295.0f);
    const float invOpen = kTurn / o.openQuotient, tilt = o.tiltCoef;
    const unsigned folds = foldsPerTract_ * tracts_;
    float open[kTick];
    Ramp gain;
    for (unsigned i = 0; i < folds; ++i) {
        Folds& f = o.folds[i];
        float* const to = source[i & (tracts_ - 1u)];
        std::uint32_t phase = f.phase, inc = static_cast<std::uint32_t>(static_cast<float>(f.inc) * f.stretch);
        float rinc = 1.0f / (static_cast<float>(inc) + 1.0f), z = f.tilt;
        gain = o.voicing;
        for (unsigned s = 0; s < n; ++s) {
            phase += inc;
            if (phase < inc) {
                newCycle(f);
                const float over = static_cast<float>(phase) * rinc;
                inc = static_cast<std::uint32_t>(static_cast<float>(f.inc) * f.stretch);
                rinc = 1.0f / (static_cast<float>(inc) + 1.0f);
                phase = static_cast<std::uint32_t>(over * static_cast<float>(inc));
            }
            // Flow x^2 (1 - x) while open, so its derivative ends in a jump:
            // the closure, which is what makes the tract ring.
            float x = 0.0f;
            const std::uint32_t since = phase - openTo, until = openTo - phase;
            if (phase < openTo) {
                const float t = static_cast<float>(phase) * invOpen;
                x = t * (2.0f - 3.0f * t);
                if (until < inc) { const float d = 1.0f - static_cast<float>(until) * rinc; x += 0.5f * d * d; }
                if (i == 0) open[s] = 1.0f;
            } else {
                if (since < inc) { const float d = 1.0f - static_cast<float>(since) * rinc; x -= 0.5f * d * d; }
                if (i == 0) open[s] = 0.3f;
            }
            z += (x * f.level - z) * tilt;
            to[s] += z * gain.next();
        }
        f.phase = phase;
        f.tilt = z;
    }
    o.voicing = gain;

    // Breath through the open folds, turbulence at the tongue or lips.
    const bool jet = o.jetOn;
    const float* const soft = soft_ + at_;
    const float* const sharp = sharp_ + at_;
    if (tracts_ > 1) { // the same air backwards: a second singer for free
        Ramp breath = o.breath;
        const float* const other = soft_ + (kTick - 1u - at_);
        for (unsigned s = 0; s < n; ++s) source[1][s] += other[-static_cast<int>(s)] * open[s] * breath.next() * 0.8f;
    }
    for (unsigned s = 0; s < n; ++s) source[0][s] += soft[s] * open[s] * o.breath.next();
    if (jet)
        for (unsigned s = 0; s < n; ++s) hiss[s] = sharp[s] * o.hiss.next();
    for (unsigned i = 0; i < tracts_; ++i) o.tract[i].render(source[i], jet ? hiss : nullptr, o.glottis, out[i], n);

    if (o.whistleOn) {
        const float needle = 2.6f * o.needle;
        for (unsigned s = 0; s < n; ++s) {
            const float x = out[0][s], mix = o.whistleMix.next();
            o.whistle.tick(x);
            o.tip.tick(o.whistle.bp * o.whistle.k);
            out[0][s] = x + (needle * o.tip.bp - 0.62f * x) * mix;
        }
    }
    if (o.chestOn) { // lips on the microphone
        const std::uint32_t inc = o.folds[0].inc;
        for (unsigned s = 0; s < n; ++s) { o.chestPhase += inc; out[0][s] += sinTurnsBipolar(static_cast<float>(static_cast<std::int32_t>(o.chestPhase)) * kTurn) * o.chest.next(); }
    }
    float loudness = o.loudness;
    if (tracts_ > 1) { // the two halves of the choir stand left and right
        const float wide = 0.5f + 0.5f * p(pWidth);
        const float narrow = 1.0f - wide;
        for (unsigned s = 0; s < n; ++s) {
            loudness += __builtin_fabsf(out[0][s]);
            const float level = o.level.next(), a = out[0][s] * level, b = out[1][s] * level;
            l[s] += (a * wide + b * narrow) * o.panL.next();
            r[s] += (b * wide + a * narrow) * o.panR.next();
        }
    } else {
        for (unsigned s = 0; s < n; ++s) {
            loudness += __builtin_fabsf(out[0][s]);
            const float x = out[0][s] * o.level.next();
            l[s] += x * o.panL.next();
            r[s] += x * o.panR.next();
        }
    }
    o.loudness = loudness;
}

// Long throats, two of them, an open nose and moving lips all cost time. The
// polyphony follows the bill, so that no patch can choke the board: six voices
// for nearly everything, four for a moving choir, never less than two. The
// prices are percent of the Pi Zero for one voice, measured there with
// zero-engine-bench; the budget leaves room for the effects rack.
unsigned TractEngine::affordableVoices() const {
    const Mode mode = static_cast<Mode>(pi(pMode));
    const float tracts = mode == Mode::Choir ? 2.0f : 1.0f, rate = sampleRate() * (1.0f / 44100.0f);
    const float length = target(pSize) * rate;
    float tube = 0.104f * length;
    if (target(pNasal) > 0.004f) tube += 1.0f + 0.07f * length;
    if (target(pLfoAmount) > 0.004f || target(pEnvAmount) > 0.004f || target(pEnvAmount) < -0.004f) tube += 1.4f;
    if (pi(pPhrase) != 0) tube += 2.2f;
    float price = 3.4f + 2.6f * (tracts - 1.0f) + tracts * tube;
    if (target(pOvertone) > 0.002f) price += 1.6f;
    if (mode == Mode::Duet) price += 0.7f;
    if (mode == Mode::Beatbox) price += 2.6f;
    if (pi(pOnset) != 0) price += 0.5f;
    const float voices = 52.0f / (price * rate);
    return voices >= static_cast<float>(kVoices) ? kVoices : std::max(2u, static_cast<unsigned>(voices));
}

void TractEngine::onParameter(unsigned i) { // at once, not at the next tick: a note may come first
    if (i == pMode || i == pSize || i == pNasal || i == pLfoAmount || i == pEnvAmount || i == pOvertone || i == pPhrase ||
        i == pOnset)
        setVoiceLimit(affordableVoices());
    if (i != pPlay && i != pMode) return;
    const bool drums = pi(pMode) == static_cast<int>(Mode::Beatbox);
    setVoiceMode(drums || pi(pPlay) == 0 ? VoiceMode::Poly : pi(pPlay) == 1 ? VoiceMode::Mono : VoiceMode::Legato);
}

void TractEngine::onControl() {
    ++ticks_;
    at_ = 0;
    // One stream of turbulence for everybody; each voice shapes its own.
    for (unsigned i = 0; i < kTick; ++i) {
        const float white = air_.next();
        breathZ_ += (white - breathZ_) * 0.55f;
        soft_[i] = breathZ_;
        // A jet is weak at the bottom, strongest around 5 kHz and falls above.
        jetZ_ += (breathZ_ - jetZ_) * 0.45f;
        sharp_[i] = 2.6f * (jetZ_ - 0.95f * lastJet_);
        lastJet_ = jetZ_;
    }
    const Mode mode = static_cast<Mode>(pi(pMode));
    robot_ = mode == Mode::Robot;
    const unsigned tracts = mode == Mode::Choir ? 2u : 1u;
    if (tracts != tracts_) {
        for (Voice& o : voices_) if (o.active) { o.tract[1].reset(); o.fresh = true; }
        tracts_ = tracts;
    }
    foldsPerTract_ = mode == Mode::Duet || mode == Mode::Choir ? 2u : 1u;
    growlWheel_ = pi(pWheel) == static_cast<int>(Wheel::Growl) ? modWheel() : 0.0f;
    setOutputGain(1.7f * p(pVolume));
}

void TractEngine::onBus(float* /*l*/, float* /*r*/, unsigned n) { at_ += n; }

} // namespace zero
