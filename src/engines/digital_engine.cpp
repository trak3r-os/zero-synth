#include "engines/digital_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

namespace {

// Vowel sets: F1..F4 in Hz and their levels, five vowels each. Original
// approximations of average formant positions.
struct Vowel { float f[4]; float g[4]; };
constexpr Vowel kVowelSets[6][5] = {
    { // A E I O U
        {{730, 1090, 2440, 3400}, {1.0f, 0.62f, 0.38f, 0.24f}},
        {{530, 1840, 2480, 3500}, {1.0f, 0.60f, 0.44f, 0.24f}},
        {{270, 2250, 2900, 3600}, {1.0f, 0.62f, 0.48f, 0.30f}},
        {{450, 800, 2830, 3350}, {1.0f, 0.60f, 0.26f, 0.16f}},
        {{300, 870, 2240, 3200}, {1.0f, 0.45f, 0.20f, 0.12f}},
    },
    { // TALKBOX: one mouth movement, U O A E I
        {{300, 640, 2250, 3100}, {1.0f, 0.55f, 0.24f, 0.14f}},
        {{440, 860, 2450, 3250}, {1.0f, 0.70f, 0.34f, 0.20f}},
        {{740, 1180, 2500, 3500}, {1.0f, 0.85f, 0.50f, 0.32f}},
        {{520, 1780, 2600, 3700}, {1.0f, 0.90f, 0.66f, 0.40f}},
        {{290, 2300, 3050, 3900}, {1.0f, 0.95f, 0.80f, 0.50f}},
    },
    { // CHOIR: closed to open, with a singer's formant near 3 kHz
        {{330, 720, 2650, 3000}, {1.0f, 0.40f, 0.22f, 0.20f}},
        {{420, 880, 2700, 3050}, {1.0f, 0.55f, 0.28f, 0.25f}},
        {{560, 960, 2750, 3150}, {1.0f, 0.66f, 0.34f, 0.30f}},
        {{680, 1150, 2800, 3250}, {1.0f, 0.70f, 0.40f, 0.34f}},
        {{460, 1700, 2750, 3300}, {1.0f, 0.55f, 0.42f, 0.32f}},
    },
    { // NASAL
        {{260, 1000, 2100, 3000}, {1.0f, 0.35f, 0.40f, 0.20f}},
        {{310, 1350, 2200, 3300}, {1.0f, 0.50f, 0.45f, 0.24f}},
        {{480, 1500, 2350, 3500}, {1.0f, 0.62f, 0.50f, 0.28f}},
        {{360, 1900, 2500, 3600}, {1.0f, 0.70f, 0.55f, 0.30f}},
        {{250, 2350, 2800, 3900}, {1.0f, 0.75f, 0.60f, 0.32f}},
    },
    { // THROAT: a sharp second formant whistles the overtones
        {{310, 640, 2600, 3300}, {0.70f, 1.20f, 0.16f, 0.10f}},
        {{330, 900, 2600, 3300}, {0.70f, 1.35f, 0.16f, 0.10f}},
        {{350, 1250, 2650, 3400}, {0.70f, 1.55f, 0.18f, 0.12f}},
        {{350, 1700, 2700, 3500}, {0.70f, 1.75f, 0.20f, 0.12f}},
        {{340, 2300, 2900, 3700}, {0.70f, 1.95f, 0.24f, 0.14f}},
    },
    { // BEAST: a very long throat
        {{210, 480, 1250, 2300}, {1.0f, 0.75f, 0.50f, 0.30f}},
        {{290, 620, 1500, 2500}, {1.0f, 0.85f, 0.55f, 0.34f}},
        {{430, 760, 1700, 2700}, {1.0f, 0.90f, 0.60f, 0.40f}},
        {{360, 1150, 1850, 2900}, {1.0f, 0.90f, 0.66f, 0.42f}},
        {{200, 1500, 2100, 3100}, {1.0f, 0.95f, 0.70f, 0.45f}},
    },
};
constexpr float kBandwidth[4] = {85.0f, 105.0f, 150.0f, 220.0f};

// Unison layouts: position of each source in the detune / stereo field.
constexpr unsigned kUnisonCount[5] = {1, 2, 3, 5, 7};
constexpr float kUnisonPos[5][7] = {{0, 0, 0, 0, 0, 0, 0},
                                    {-1, 1, 0, 0, 0, 0, 0},
                                    {0, -1, 1, 0, 0, 0, 0},
                                    {0, -1, 1, -0.55f, 0.52f, 0, 0},
                                    {0, -1, 1, -0.67f, 0.70f, -0.31f, 0.33f}};

// Triangle fold back into [-1, 1], then a soft shoulder.
inline float fold(float x) {
    float t = (x + 1.0f) * 0.25f;
    std::int32_t i = static_cast<std::int32_t>(t);
    if (t < static_cast<float>(i)) --i;
    t = (t - static_cast<float>(i)) * 4.0f; // [0, 4)
    if (t > 2.0f) t = 4.0f - t;
    t -= 1.0f;
    return t - 0.25f * t * t * t;
}

} // namespace

DigitalEngine::DigitalEngine() : VaEngineBase("digital", "DIGITAL", EngineCategory::Other, kVoices) {
    using namespace dig_param;
    info_.tagline = "VOWELS AND WAVETABLES";

    section("MACRO");
    vowel_ = add(kMacroVowel, "VOWEL", 0.0f, 1.0f, 0.0f);
    strike_ = add(kMacroStrike, "STRIKE", 0.0f, 1.0f, 0.4f);
    decay_ = add(kMacroDecay, "DECAY", 0.02f, 2.0f, 0.3f, "s");
    reson_ = add(kMacroReson, "RESON", 0.0f, 1.0f, 0.5f);

    section("SOURCE");
    model_ = addEnum(kModel, "MODEL", {"FORMANT", "WAVETABLE"}, 0);
    source_ = addEnum(kSource, "SOURCE", {"SAW", "VOICE", "PULSE"}, 0);
    waves_ = addEnum(kWaves, "WAVES", {"BASIC", "RESO", "SYNC", "PWM", "FM", "VOCAL", "BELL", "ORGAN", "STEPS"}, 0);
    glottis_ = add(kGlottis, "GLOTTIS", 0.0f, 1.0f, 0.5f);
    breath_ = add(kBreath, "BREATH", 0.0f, 1.0f, 0.0f);
    excitation_ = add(kExcitation, "BRIGHT", 200.0f, 10000.0f, 3000.0f, "Hz");
    tune_ = add(kTune, "TUNE", -24.0f, 24.0f, 0.0f, "st");
    sub_ = add(kSub, "SUB", 0.0f, 1.0f, 0.0f);

    section("VOCAL");
    vowels_ = addEnum(kVowels, "VOWELS", {"AEIOU", "TALKBOX", "CHOIR", "NASAL", "THROAT", "BEAST"}, 0);
    formant_ = add(kFormant, "FORMANT", -12.0f, 12.0f, 0.0f, "st");
    talk_ = add(kTalk, "TALK", -1.0f, 1.0f, 0.0f);
    talkTime_ = addExp(kTalkTime, "TALK TIME", 0.02f, 3.0f, 0.2f, "s");
    vocMix_ = add(kVocMix, "VOC MIX", 0.0f, 1.0f, 0.0f);

    section("UNISON");
    unison_ = addEnum(kUnison, "UNISON", {"1", "2", "3", "5", "7"}, 0);
    detune_ = add(kDetune, "DETUNE", 0.0f, 50.0f, 14.0f, "ct");
    width_ = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.8f);
    human_ = add(kHuman, "HUMAN", 0.0f, 1.0f, 0.0f);

    section("FILTER");
    cutoff_ = addExp(kCutoff, "CUTOFF", 40.0f, 18000.0f, 18000.0f, "Hz");
    reso_ = add(kReso, "RESO", 0.0f, 1.0f, 0.1f);
    filterEnv_ = add(kFilterEnv, "FLT ENV", -1.0f, 1.0f, 0.0f);
    drive_ = add(kDrive, "DRIVE", 0.0f, 1.0f, 0.0f);

    section("ENV");
    attack_ = addExp(kAttack, "ATTACK", 0.001f, 4.0f, 0.003f, "s");
    sustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.0f);
    release_ = addExp(kRelease, "RELEASE", 0.01f, 5.0f, 0.09f, "s");

    section("MOTION");
    lfoRate_ = addExp(kLfoRate, "LFO RATE", 0.03f, 20.0f, 0.5f, "Hz");
    lfoVowel_ = add(kLfoVowel, "LFO>VOWEL", 0.0f, 1.0f, 0.0f);
    vibrato_ = add(kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);
    vibRate_ = add(kVibRate, "VIB RATE", 3.0f, 9.0f, 5.4f, "Hz");
    glide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");
    mode_ = addEnum(kMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);

    section("OUT");
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
}

// Eight frames per bank, one cycle each, drawn in the time domain or as a
// spectrum and band-limited to 128 / 64 / 32 / 16 / 8 / 4 harmonics.
void DigitalEngine::buildTables() {
    constexpr unsigned kLog2 = 10, kLen = 1u << kLog2;
    TablePairSynth synth(kLog2);
    std::vector<float> w[2] = {std::vector<float>(kLen), std::vector<float>(kLen)};
    NoiseGen rng;
    rng.seed(0xD161);
    float step[2][16] = {};
    auto turns = [](float t) { // sin(2 pi t) for any t >= 0
        t -= static_cast<float>(static_cast<std::int32_t>(t));
        return sinTurnsBipolar(t > 0.5f ? t - 1.0f : t);
    };
    for (unsigned bank = 0; bank < kBanks; ++bank) {
        for (unsigned frame = 0; frame < kFrames; frame += 2) {
            synth.begin(kLog2);
            bool drawn = false;
            for (unsigned k = 0; k < 2; ++k) {
                const unsigned fr = frame + k;
                const float x = static_cast<float>(fr) / 7.0f; // 0..1 through the bank
                float* d = w[k].data();
                switch (bank) {
                case 0: { // BASIC: sine, triangle, 10-harmonic saw, 7-harmonic square, interpolated
                    const float pos = x * 3.0f;
                    const unsigned a = pos >= 3.0f ? 2u : static_cast<unsigned>(pos);
                    const float t = pos - static_cast<float>(a);
                    for (unsigned h = 1; h <= 13; ++h) {
                        const float odd = (h & 1u) ? 1.0f : 0.0f;
                        const float fh = static_cast<float>(h);
                        const float tri = odd * ((h & 2u) ? -1.0f : 1.0f) / (fh * fh) * 1.05f;
                        const float shapes[4] = {h == 1 ? 1.0f : 0.0f, tri, h <= 10 ? 0.78f / fh : 0.0f,
                                                 h <= 7 ? odd * 0.98f / fh : 0.0f};
                        synth.partial(k, h, shapes[a] + (shapes[a + 1] - shapes[a]) * t, 0.0f);
                    }
                    break;
                }
                case 1: { // RESO: a saw under a resonant peak that climbs from harmonic 2 to 40
                    const float peak = 2.0f * exp2Fast(x * 4.32f);
                    for (unsigned h = 1; h < 128; ++h) {
                        const float fh = static_cast<float>(h), r = fh / peak;
                        const float lp = 1.0f / (1.0f + r * r * r * r);
                        const float bump = 5.0f / (1.0f + 60.0f * (r - 1.0f) * (r - 1.0f));
                        synth.partial(k, h, (lp + bump * 0.5f) / fh, r > 1.0f ? 0.5f : 0.0f);
                    }
                    break;
                }
                case 2: { // SYNC: a saw restarted by a master, ratio 1 to 6
                    const float ratio = 1.0f + 5.0f * x * (0.6f + 0.4f * x);
                    for (unsigned i = 0; i < kLen; ++i) {
                        float p = static_cast<float>(i) * ratio / kLen;
                        p -= static_cast<float>(static_cast<std::int32_t>(p));
                        d[i] = 2.0f * p - 1.0f;
                    }
                    drawn = true;
                    break;
                }
                case 3: { // PWM: square to a 3 % pulse
                    const float width = 0.5f - 0.47f * x;
                    for (unsigned h = 1; h < 128; ++h)
                        synth.partial(k, h, turns(0.5f * width * static_cast<float>(h)) / static_cast<float>(h), 0.25f);
                    break;
                }
                case 4: { // FM: 1:1 warming up, then 1:3 and 1:5 on top
                    const float i1 = 0.75f * x, i2 = 0.5f * x * x, i3 = x > 0.5f ? 0.35f * (x - 0.5f) : 0.0f;
                    for (unsigned i = 0; i < kLen; ++i) {
                        const float t = static_cast<float>(i) / kLen;
                        d[i] = turns(4.0f + t + 0.4f * (i1 * turns(t) + i2 * turns(3.0f * t) + i3 * turns(5.0f * t + 0.1f)));
                    }
                    drawn = true;
                    break;
                }
                case 5: { // VOCAL: U O A E I drawn as spectra around 110 Hz
                    const float pos = x * 4.0f;
                    const unsigned a = pos >= 4.0f ? 3u : static_cast<unsigned>(pos);
                    const float t = pos - static_cast<float>(a);
                    for (unsigned h = 1; h < 80; ++h) {
                        const float hz = 110.0f * static_cast<float>(h);
                        float amp = 0.02f;
                        for (unsigned f = 0; f < 4; ++f) {
                            const Vowel& v0 = kVowelSets[1][a];
                            const Vowel& v1 = kVowelSets[1][a + 1];
                            const float dist = (hz - lerp(v0.f[f], v1.f[f], t)) / (80.0f + 40.0f * static_cast<float>(f));
                            amp += lerp(v0.g[f], v1.g[f], t) / (1.0f + dist * dist);
                        }
                        synth.partial(k, h, amp / (0.6f + 0.2f * static_cast<float>(h)), rng.next() * 0.1f);
                    }
                    break;
                }
                case 6: { // BELL: a few partials spread wider and wider
                    static constexpr std::uint8_t kSets[8][6] = {{1, 2, 3, 4, 6, 8},     {1, 3, 4, 7, 9, 12},    {1, 3, 5, 8, 13, 17},
                                                                 {1, 4, 7, 11, 16, 21},  {2, 5, 7, 12, 17, 26},  {2, 5, 9, 14, 23, 31},
                                                                 {3, 7, 11, 17, 27, 38}, {3, 8, 13, 21, 34, 55}};
                    for (unsigned i = 0; i < 6; ++i)
                        synth.partial(k, kSets[fr][i], 1.0f / (1.0f + 0.55f * static_cast<float>(i)), 0.17f * static_cast<float>(i));
                    break;
                }
                case 7: { // ORGAN: drawbar registrations, flute to full
                    static constexpr std::uint8_t kBar[9] = {1, 2, 3, 4, 6, 8, 10, 12, 16};
                    static constexpr std::uint8_t kReg[8][9] = {{8, 8, 0, 0, 0, 0, 0, 0, 0}, {8, 8, 3, 2, 0, 0, 0, 0, 0},
                                                                {8, 8, 8, 0, 0, 0, 0, 0, 0}, {8, 8, 8, 4, 0, 0, 0, 3, 0},
                                                                {8, 6, 0, 8, 0, 6, 0, 0, 4}, {6, 8, 8, 6, 4, 4, 3, 2, 2},
                                                                {8, 8, 6, 8, 6, 8, 4, 4, 8}, {8, 8, 8, 8, 8, 8, 8, 8, 8}};
                    for (unsigned i = 0; i < 9; ++i)
                        synth.partial(k, kBar[i], static_cast<float>(kReg[fr][i]) * 0.125f, 0.11f * static_cast<float>(i));
                    break;
                }
                default: { // STEPS: sample-and-hold waves with more and more steps
                    static constexpr std::uint8_t kSteps[8] = {4, 5, 6, 8, 10, 12, 14, 16};
                    for (float& s : step[k]) s = rng.next();
                    for (unsigned i = 0; i < kLen; ++i) d[i] = step[k][i * kSteps[fr] / kLen];
                    drawn = true;
                    break;
                }
                }
            }
            if (drawn) synth.waves(w[0].data(), w[1].data(), 127);
            synth.finish(tables_[bank * kFrames + frame], tables_[bank * kFrames + frame + 1], 6, 1.0f, 1.0f, 0.5f);
        }
    }
}

bool DigitalEngine::onInitialize() {
    if (tables_[0].data.empty()) buildTables(); // independent of the sample rate
    for (Voice& v : v_) v.env.setSampleRate(sampleRate());
    return true;
}

void DigitalEngine::onReset() {
    lfo_.seed(77);
    lfo_.reset();
    lfoValue_ = 0.0f;
}

void DigitalEngine::voiceKill(unsigned i) {
    Voice& v = v_[i];
    v.env.reset();
    v.rng.seed(1000 + i * 17);
    for (unsigned u = 0; u < kUni; ++u) { v.ph[u] = 0; v.drift[u] = v.driftTo[u] = 0.0f; }
    v.subPh = v.vibPh = 0;
    v.fresh = true;
}

void DigitalEngine::onParameter(unsigned index) {
    if (index == mode_) setVoiceMode(static_cast<VoiceMode>(pi(mode_)));
}

void DigitalEngine::onControl() {
    lfoValue_ = lfo_.tick(p(lfoRate_), tickSeconds(), LfoShape::Sine);

    const unsigned u = static_cast<unsigned>(pi(unison_));
    s_.uni = kUnisonCount[u];
    const float norm = 1.0f / std::sqrt(static_cast<float>(s_.uni));
    const float width = p(width_);
    for (unsigned i = 0; i < s_.uni; ++i) {
        s_.detune[i] = kUnisonPos[u][i] * p(detune_) * 0.01f;
        const float pan = kUnisonPos[u][i] * width * 0.9f;
        const float a = norm / std::sqrt(1.0f + pan * pan);
        s_.panL[i] = a * (1.0f - pan);
        s_.panR[i] = a * (1.0f + pan);
    }
    const float oq = 0.85f - 0.62f * p(glottis_);
    s_.openQ = static_cast<std::uint32_t>(oq * 4294967295.0f);
    s_.openInv = 1.0f / (oq * 4294967296.0f);
    s_.glottisGain = 1.65f / std::sqrt(oq); // the pulse is silent for 1 - oq of the cycle
    s_.bank = static_cast<unsigned>(pi(waves_)) * kFrames;
    const float d = p(drive_);
    s_.driveGain = 1.0f + 9.0f * d * d + 2.0f * d;
    s_.driveComp = 1.0f / (1.0f + 1.7f * d);
    s_.driveMix = clampf(d * 8.0f, 0.0f, 1.0f);
}

void DigitalEngine::voiceStart(unsigned i, int note, float velocity, bool legato) {
    Voice& v = v_[i];
    const bool sounding = v.env.active();
    v.note = static_cast<float>(note);
    if (!sounding || p(glide_) <= 0.001f) v.pitch = v.note;
    v.vel = velocity;
    if (legato && sounding) { v.env.noteOn(); return; }
    v.decay = target(decay_); // latched: the macro shapes the next note, not this one
    v.env.noteOn();
    v.strike = 1.0f;
    v.talk = 1.0f;
    v.vibFade = 0.0f;
    if (!sounding) {
        for (unsigned u = 0; u < kUni; ++u) v.ph[u] = u == 0 ? 0u : v.rng.nextU32();
        v.subPh = 0;
        v.nz = 0.0f;
        for (auto& ch : v.fIc)
            for (auto& f : ch) f[0] = f[1] = 0.0f;
        for (unsigned c = 0; c < 2; ++c) { v.bright[c].reset(); v.filter[c].reset(); }
        v.amp.snap(0.0f);
        v.fresh = true;
    }
}

// Band-pass coefficients of the four formants for a vowel position 0..1.
void DigitalEngine::setFormants(Voice& v, float vowel, float hz) {
    const Vowel* set = kVowelSets[pi(vowels_)];
    const float pos = clampf(vowel, 0.0f, 1.0f) * 4.0f;
    const unsigned a = pos >= 4.0f ? 3u : static_cast<unsigned>(pos);
    const float t = pos - static_cast<float>(a);
    const float shift = semisToRatio(p(formant_));
    const float bwScale = exp2Fast(1.6f - 3.4f * p(reson_));
    float power = 0.004f, first = 0.0f;
    for (unsigned k = 0; k < kFormants; ++k) {
        float f = lerp(set[a].f[k], set[a + 1].f[k], t) * shift;
        // Singers move the first formant up with a high fundamental.
        // The second must keep clear of it: their signs are opposite.
        if (k == 0 && f < hz * 1.03f) f = hz * 1.03f;
        if (k == 1 && f < first * 1.3f) f = first * 1.3f;
        if (k == 0) first = f;
        f = clampf(f, 60.0f, sampleRate() * 0.42f);
        const float bw = clampf(kBandwidth[k] * bwScale * (0.6f + 0.4f * shift), 25.0f, f * 1.2f);
        const float g = tanPi(f * invSampleRate());
        const float q = bw / f; // damping k = 1/Q
        Formant& c = v.f[k];
        c.a1 = 1.0f / (1.0f + g * (g + q));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        // Undo part of the source's -6 dB/oct so the upper formants speak.
        const float level = lerp(set[a].g[k], set[a + 1].g[k], t) * (1.0f + f * (1.0f / 2800.0f));
        c.g = q * level * ((k & 1u) ? -1.0f : 1.0f); // alternating signs: no notch between formants
        // Power this formant lets through: its nearest harmonic, plus the
        // neighbours when the band is wide. A saw partial falls as 1/f.
        const float partial = level * hz / f;
        const float h = std::max(1.0f, static_cast<float>(static_cast<int>(f / hz + 0.5f)));
        const float off = 2.0f * (h * hz - f) / bw;
        power += partial * partial * (1.0f / (1.0f + off * off) + 0.9f * bw / hz);
    }
    // Same loudness for every vowel, register and resonance.
    const float makeup = clampf(0.42f / std::sqrt(power), 0.1f, 12.0f);
    for (Formant& c : v.f) c.g *= makeup;
}

void DigitalEngine::voiceControl(unsigned i) {
    Voice& v = v_[i];
    const float dt = tickSeconds();
    v.env.setAdsr(p(attack_), v.decay, p(sustain_), p(release_));
    // Pitch: glide, bend, vibrato (fades in; mod wheel adds), drift per source.
    const float g = p(glide_);
    v.pitch += (v.note - v.pitch) * (g <= 0.001f ? 1.0f : 1.0f - exp2Fast(-6.0f * dt / g));
    v.vibFade = std::min(1.0f, v.vibFade + dt * 2.2f);
    v.vibPh += static_cast<std::uint32_t>(p(vibRate_) * dt * 4294967296.0f);
    const float depth = p(vibrato_) * v.vibFade * 0.6f + modWheel() * 0.45f;
    const float base = v.pitch + bend() + p(tune_) + depth * sinPhase(v.vibPh);
    const float human = p(human_) * 0.24f;
    for (unsigned u = 0; u < s_.uni; ++u) {
        if (human > 0.0f) {
            v.drift[u] += (v.driftTo[u] - v.drift[u]) * 0.004f;
            if ((v.rng.nextU32() >> 24) == 0) v.driftTo[u] = v.rng.next(); // a new target about every 90 ms
        }
        v.inc[u].setHz(noteToHz(base + s_.detune[u] + v.drift[u] * human), invSampleRate());
    }
    const float hz = noteToHz(base);

    const float strike = p(strike_);
    v.strike *= 0.982f; // ~20 ms
    v.talk *= 1.0f - 3.5f * dt / (3.5f * dt + p(talkTime_));
    const float vowelTo =
        clampf(p(vowel_) + p(talk_) * v.talk + 0.5f * p(lfoVowel_) * lfoValue_ + 0.25f * pressure(), 0.0f, 1.0f);
    v.vowel = v.fresh ? vowelTo : v.vowel + (vowelTo - v.vowel) * 0.12f;

    const bool wt = pi(model_) == 1;
    const float vocMix = wt ? p(vocMix_) : 1.0f;
    v.vocal = vocMix > 0.001f;
    if (v.vocal) setFormants(v, v.vowel, hz);
    v.stereo = s_.uni > 1;

    const float bright = p(excitation_) * (0.3f + 1.2f * v.vel + strike + 1.5f * strike * v.strike + 0.8f * pressure());
    const float cut = std::min(wt ? bright * 5.0f : bright * 1.5f, 19000.0f);
    // Folding makes harmonics: ease off in the top octaves to keep aliasing down.
    const float drive = clampf(p(reson_) + 0.5f * strike * v.strike, 0.0f, 1.3f);
    const float foldScale = clampf((5000.0f - hz) * (1.0f / 3500.0f), 0.1f, 1.0f);

    const float fenv = p(filterEnv_);
    const float cutoff = p(cutoff_);
    const bool filterOn = cutoff < 17500.0f || fenv < -0.001f;
    if (filterOn && !v.filterOn) { v.filter[0].reset(); v.filter[1].reset(); }
    v.filterOn = filterOn;
    for (unsigned c = 0; c < (v.stereo ? 2u : 1u); ++c) {
        v.bright[c].set(cut, 0.0f, invSampleRate(), kInvTick);
        if (filterOn)
            v.filter[c].set(cutoff * exp2Fast(fenv * 6.0f * v.env.value() + (v.pitch - 60.0f) * (1.0f / 36.0f) + 1.5f * modWheel()),
                            p(reso_), invSampleRate(), kInvTick);
    }
    auto ramp = [&](Ramp& r, float to) { if (v.fresh) r.snap(to); else r.to(to, kInvTick); };
    ramp(v.breath, p(breath_) * p(breath_) * 1.6f + (wt ? 0.0f : 0.9f * strike * strike * v.strike));
    ramp(v.fold, 1.0f + drive * 6.0f * foldScale);
    ramp(v.level, vocMix);
    ramp(v.sub, p(sub_) * 0.55f);
    if (wt) {
        const float pos = v.vowel * 7.0f;
        const unsigned a = pos >= 7.0f ? 6u : static_cast<unsigned>(pos);
        const float cps = hz * invSampleRate() * 1.02f;
        v.read[0].set(tables_[s_.bank + a], cps);
        v.read[1].set(tables_[s_.bank + a + 1], cps);
        v.morph = pos - static_cast<float>(a);
    }
    // Decaying sounds get some of the level back that a held one keeps.
    const float rest = 1.0f - p(sustain_);
    v.amp.to(v.vel * (1.0f + 0.45f * rest * rest), kInvTick);
    v.fresh = false;
}

void DigitalEngine::renderFormantSource(Voice& v, float* l, float* r, unsigned n) {
    const int kind = pi(source_);
    for (unsigned u = 0; u < s_.uni; ++u) {
        std::uint32_t ph = v.ph[u];
        const PhaseInc f = v.inc[u];
        const float gl = s_.panL[u], gr = s_.panR[u];
        for (unsigned k = 0; k < n; ++k) {
            float x;
            if (kind == 1) {
                // Glottal flow derivative: x (2 - 3 x) while the folds are open,
                // then closed. The closing jump (-1 to 0) is where the energy is.
                const float o = static_cast<float>(ph) * s_.openInv;
                x = o < 1.0f ? o * (2.0f - 3.0f * o) : 0.0f;
                x = (x + 0.5f * blepResidual(ph - s_.openQ, f.inc, f.rinc)) * s_.glottisGain;
            } else if (kind == 0) {
                x = blepSaw(ph, f);
            } else {
                x = 0.8f * blepPulse(ph, s_.openQ >> 1, f);
            }
            ph += f.inc;
            l[k] += x * gl;
            r[k] += x * gr;
        }
        v.ph[u] = ph;
    }
}

void DigitalEngine::renderWavetable(Voice& v, float* l, float* r, unsigned n) {
    const LoopReader a = v.read[0], b = v.read[1];
    const float m = v.morph;
    for (unsigned u = 0; u < s_.uni; ++u) {
        std::uint32_t ph = v.ph[u];
        const std::uint32_t inc = v.inc[u].inc;
        const float gl = s_.panL[u], gr = s_.panR[u];
        for (unsigned k = 0; k < n; ++k) {
            const float x0 = a.linear(ph);
            const float x = x0 + (b.linear(ph) - x0) * m;
            ph += inc;
            l[k] += x * gl;
            r[k] += x * gr;
        }
        v.ph[u] = ph;
    }
}

void DigitalEngine::voiceRender(unsigned i, float* outL, float* outR, unsigned n) {
    Voice& v = v_[i];
    float buf[2][kTick] = {};
    const bool wt = pi(model_) == 1;
    const unsigned channels = v.stereo ? 2u : 1u;
    if (wt) {
        renderWavetable(v, buf[0], buf[1], n);
        const Ramp f = v.fold;
        for (unsigned c = 0; c < channels; ++c) {
            v.fold = f;
            for (unsigned k = 0; k < n; ++k) {
                const float d = v.fold.next();
                if (d <= 1.0f) continue;
                const float x = buf[c][k], mix = d < 1.5f ? 2.0f * (d - 1.0f) : 1.0f;
                buf[c][k] = x + (fold(x * d * 1.25f) - x) * mix;
            }
        }
    } else {
        renderFormantSource(v, buf[0], buf[1], n);
    }

    // Breath rides on the open part of the first source's cycle.
    if (v.breath.value > 1.0e-4f || v.breath.inc > 0.0f) {
        const std::uint32_t inc = v.inc[0].inc;
        std::uint32_t ph = v.ph[0] - inc * n;
        for (unsigned k = 0; k < n; ++k) {
            const float w = v.rng.next();
            const float x = (w - 0.7f * v.nz) * (ph < s_.openQ ? 0.5f : 0.18f) * v.breath.next();
            v.nz = w;
            ph += inc;
            buf[0][k] += x;
            buf[1][k] += x;
        }
    }

    const Ramp mix = v.level, sub0 = v.sub;
    const std::uint32_t subPh0 = v.subPh, subInc = v.inc[0].inc >> 1;
    for (unsigned c = 0; c < channels; ++c) {
        float* x = buf[c];
        for (unsigned k = 0; k < n; ++k) { v.bright[c].tick(x[k]); x[k] = v.bright[c].lp; }
        if (v.vocal) {
            float wet[kTick] = {};
            for (unsigned f = 0; f < kFormants; ++f) {
                const Formant q = v.f[f];
                float ic1 = v.fIc[c][f][0], ic2 = v.fIc[c][f][1];
                for (unsigned k = 0; k < n; ++k) {
                    const float v3 = x[k] - ic2;
                    const float bp = q.a1 * ic1 + q.a2 * v3;
                    const float lp = ic2 + q.a2 * ic1 + q.a3 * v3;
                    ic1 = bp + bp - ic1;
                    ic2 = lp + lp - ic2;
                    wet[k] += bp * q.g;
                }
                v.fIc[c][f][0] = ic1;
                v.fIc[c][f][1] = ic2;
            }
            v.level = mix;
            for (unsigned k = 0; k < n; ++k) x[k] += (wet[k] - x[k]) * v.level.next();
        }
        if (v.filterOn)
            for (unsigned k = 0; k < n; ++k) x[k] = v.filter[c].process(x[k]);
        if (sub0.value > 1.0e-4f || sub0.inc > 0.0f) {
            v.sub = sub0;
            v.subPh = subPh0;
            for (unsigned k = 0; k < n; ++k) { x[k] += sinPhase(v.subPh) * v.sub.next(); v.subPh += subInc; }
        }
        if (s_.driveMix > 0.0f)
            for (unsigned k = 0; k < n; ++k) x[k] += (tanhFast(x[k] * s_.driveGain) * s_.driveComp - x[k]) * s_.driveMix;
    }
    const float vol = p(volume_) * (wt ? 0.50f : 1.15f);
    const float* xr = v.stereo ? buf[1] : buf[0];
    for (unsigned k = 0; k < n; ++k) {
        const float e = v.env.next() * v.amp.next() * vol;
        outL[k] += buf[0][k] * e;
        outR[k] += xr[k] * e;
    }
}

} // namespace zero
