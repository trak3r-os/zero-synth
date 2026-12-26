#include "engines/soline_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
namespace sp = soline_param;

namespace {
constexpr float kVoiceLevel = 0.26f;

// 2^-k for the reciprocal increments of the octave shifts.
constexpr float kHalves[16] = {1.0f,       0.5f,        0.25f,       0.125f,      0.0625f,      0.03125f,     0.015625f,    0.0078125f,
                               0.00390625f, 0.001953125f, 9.765625e-4f, 4.8828125e-4f, 2.44140625e-4f, 1.220703125e-4f, 6.103515625e-5f, 3.0517578125e-5f};

// Formant centre (Hz) and level of the choir vowels OO, OH, AH, EH.
constexpr float kFormantHz[4][4] = {{330, 760, 2350, 3250}, {480, 880, 2450, 3300}, {740, 1150, 2600, 3500}, {520, 1780, 2550, 3600}};
constexpr float kFormantLevel[4][4] = {{1.0f, 0.42f, 0.10f, 0.07f}, {1.0f, 0.55f, 0.16f, 0.10f}, {1.0f, 0.62f, 0.32f, 0.20f}, {1.0f, 0.5f, 0.36f, 0.20f}};
} // namespace

SolineEngine::SolineEngine() : VaEngineBase("soline", "SOLINE", EngineCategory::VirtualAnalog, kVoices) {
    info_.tagline = "70S STRING MACHINE";
    // Order must match enum Param.
    section("REGISTERS");
    add(sp::kBass, "C.BASS 16", 0.0f, 1.0f, 0.0f);
    add(sp::kCello, "CELLO 8", 0.0f, 1.0f, 0.45f);
    add(sp::kViola, "VIOLA 8", 0.0f, 1.0f, 0.75f);
    add(sp::kViolin, "VIOLIN 4", 0.0f, 1.0f, 0.65f);
    add(sp::kTrumpet, "TRUMPET", 0.0f, 1.0f, 0.0f);
    add(sp::kHorn, "HORN", 0.0f, 1.0f, 0.0f);
    add(sp::kChoir, "CHOIR", 0.0f, 1.0f, 0.0f);
    add(sp::kPerc, "PERC", 0.0f, 1.0f, 0.0f);
    section("TONE");
    add(sp::kVowel, "VOWEL", 0.0f, 1.0f, 0.6f);
    add(sp::kPercHarm, "PERC HARM", 0.0f, 1.0f, 0.4f);
    addExp(sp::kPercDecay, "PERC DEC", 0.05f, 2.5f, 0.35f, "s");
    add(sp::kDetune, "DETUNE", 0.0f, 1.0f, 0.2f);
    add(sp::kAge, "AGE", 0.0f, 1.0f, 0.25f);
    section("ENVELOPE");
    addExp(sp::kAttack, "ATTACK", 0.003f, 6.0f, 0.12f, "s");
    addExp(sp::kDecay, "DECAY", 0.02f, 8.0f, 1.0f, "s");
    add(sp::kSustain, "SUSTAIN", 0.0f, 1.0f, 1.0f);
    addExp(sp::kRelease, "RELEASE", 0.02f, 10.0f, 0.9f, "s");
    add(sp::kVelocity, "VELOCITY", 0.0f, 1.0f, 0.3f);
    section("FILTER");
    addExp(sp::kCutoff, "CUTOFF", 60.0f, 18000.0f, 14000.0f, "Hz");
    add(sp::kReso, "RESO", 0.0f, 1.0f, 0.1f);
    add(sp::kEnvAmount, "ENV AMT", -1.0f, 1.0f, 0.0f);
    addExp(sp::kFAttack, "F ATTACK", 0.002f, 6.0f, 0.05f, "s");
    addExp(sp::kFDecay, "F DECAY", 0.02f, 8.0f, 0.8f, "s");
    add(sp::kFSustain, "F SUSTAIN", 0.0f, 1.0f, 0.3f);
    addEnum(sp::kFTrig, "F TRIG", {"SINGLE", "MULTI"}, 1);
    add(sp::kFLfo, "F LFO", 0.0f, 1.0f, 0.0f);
    section("ENSEMBLE");
    add(sp::kEnsemble, "ENSEMBLE", 0.0f, 1.0f, 1.0f);
    addExp(sp::kEnsRate, "ENS RATE", 0.25f, 4.0f, 1.0f, "x");
    add(sp::kEnsSlow, "ENS SLOW", 0.0f, 1.0f, 0.5f);
    add(sp::kEnsFast, "ENS FAST", 0.0f, 1.0f, 0.45f);
    addExp(sp::kEnsTone, "ENS TONE", 2000.0f, 18000.0f, 14000.0f, "Hz");
    add(sp::kWidth, "WIDTH", 0.0f, 1.0f, 0.6f);
    section("PHASER");
    add(sp::kPhaser, "PHASER", 0.0f, 1.0f, 0.0f);
    addExp(sp::kPhRate, "PH RATE", 0.03f, 6.0f, 0.18f, "Hz");
    add(sp::kPhDepth, "PH DEPTH", 0.0f, 1.0f, 0.75f);
    add(sp::kPhColor, "PH COLOR", 0.0f, 1.0f, 0.45f);
    section("MASTER");
    addExp(sp::kLfoRate, "LFO RATE", 0.05f, 12.0f, 5.4f, "Hz");
    add(sp::kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);
    add(sp::kVibDelay, "VIB DELAY", 0.0f, 3.0f, 0.4f, "s");
    add(sp::kTremolo, "TREMOLO", 0.0f, 1.0f, 0.0f);
    add(sp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "CUTOFF", sp::kCutoff);
    aliasMacro(22, "ENSEMBLE", sp::kEnsemble);
    aliasMacro(23, "PHASER", sp::kPhaser);
    aliasMacro(24, "ATTACK", sp::kAttack);
}

bool SolineEngine::onInitialize() {
    const float controlRate = sampleRate() * kInvTick;
    for (Voice& v : voices_) v.env.setSampleRate(controlRate);
    filterEnv_.setSampleRate(controlRate);
    for (unsigned c = 0; c < 12; ++c) {
        classHz_[c] = noteToHz(static_cast<float>(c) - 12.0f); // 16' of the lowest octave
        div_[0].phase[c] = c * 0x2C6A3F11u;
        div_[1].phase[c] = c * 0x5D1B7A35u + 0x60000000u;
    }
    rng_.seed(5);
    lfo_.seed(9);
    ensemble_.prepare(sampleRate());
    phaser_.prepare(sampleRate());
    const float inv = invSampleRate();
    violaHp_.setHz(520.0f, inv);
    violaLp_.setHz(7000.0f, inv);
    violinHp_.setHz(1500.0f, inv);
    violinLp_.setHz(13000.0f, inv);
    return true;
}

void SolineEngine::onReset() {
    for (auto& bus : bus_) std::fill(bus, bus + kTick, 0.0f);
    std::fill(percBus_, percBus_ + kTick, 0.0f);
    for (auto* f : {&bassLp_, &celloLp_, &trumpetBp_, &hornLp_}) f->reset();
    for (auto& f : formant_) f.reset();
    for (auto* f : {&violaHp_, &violaLp_, &violinHp_, &violinLp_}) f->reset();
    ladder_.reset();
    filterEnv_.reset();
    ensemble_.reset();
    phaser_.reset();
    lfo_.reset();
    keysDown_ = 0;
    vibFade_ = 0.0f;
    static constexpr unsigned kGain[8] = {pBass, pCello, pViola, pViolin, pTrumpet, pHorn, pChoir, pPerc};
    for (unsigned i = 0; i < 8; ++i) gain_[i].snap(p(kGain[i]));
    ensMix_.snap(p(pEnsemble));
    width_.snap(p(pWidth));
    tremolo_.snap(1.0f);
    hiss_.snap(0.0f);
    chordGain_.snap(1.0f);
    phaserMix_ = p(pPhaser);
}

// --- control ------------------------------------------------------------------

void SolineEngine::tuneDividers() {
    // Component drift of the twelve masters: one new random target per tick,
    // reached over about a second.
    const float age = p(pAge);
    driftClass_ = driftClass_ == 11 ? 0 : driftClass_ + 1;
    if ((rng_.nextU32() >> 24) == 0u) driftTarget_[driftClass_] = rng_.next();
    drift_[driftClass_] += (driftTarget_[driftClass_] - drift_[driftClass_]) * 0.02f;

    vibFade_ = std::min(1.0f, vibFade_ + tickSeconds() / std::max(0.01f, p(pVibDelay)));
    const float lfo = lfo_.tick(p(pLfoRate), tickSeconds(), LfoShape::Sine);
    const float vib = lfo * (0.5f * p(pVibrato) * vibFade_ + 0.6f * modWheel());
    const float ratio = semisToRatio(bend() + vib);
    const float spread = semisToRatio(0.16f * p(pDetune)); // second divider, up to 16 cents
    const float inv = invSampleRate();
    for (unsigned c = 0; c < 12; ++c) {
        const float hz = classHz_[c] * ratio * (1.0f + 0.0035f * age * drift_[c]);
        const float inc = hz * inv * 4294967296.0f;
        div_[0].inc[c] = static_cast<std::uint32_t>(inc);
        div_[0].rinc[c] = 1.0f / inc;
        if (dual_) {
            const float inc2 = inc * spread;
            div_[1].inc[c] = static_cast<std::uint32_t>(inc2);
            div_[1].rinc[c] = 1.0f / inc2;
        }
    }
    const float trem = 1.0f - p(pTremolo) * 0.5f * (1.0f + lfo);
    tremolo_.to(trem, kInvTick);
    const float cutoffLfo = 2.5f * p(pFLfo) * lfo;

    // Shared filter.
    filterEnv_.setAdsr(p(pFAttack), p(pFDecay), p(pFSustain), p(pRelease));
    const float env = filterEnv_.next();
    const float octaves = 7.0f * p(pEnvAmount) * env + cutoffLfo + 2.0f * pressure();
    ladder_.set(clampf(p(pCutoff) * exp2Fast(octaves), 30.0f, 19000.0f), 0.92f * p(pReso), inv, kInvTick);
}

void SolineEngine::setFormants() {
    const float x = 3.0f * p(pVowel);
    const unsigned i = std::min(2u, static_cast<unsigned>(x));
    const float t = x - static_cast<float>(i);
    static constexpr float kRes[4] = {0.86f, 0.90f, 0.93f, 0.94f};
    for (unsigned k = 0; k < 4; ++k) {
        formant_[k].set(lerp(kFormantHz[i][k], kFormantHz[i + 1][k], t), kRes[k], invSampleRate(), kInvTick);
        const float damping = 2.0f - 1.96f * kRes[k]; // band-pass peak = 1 / damping
        formantGain_[k] = 1.9f * lerp(kFormantLevel[i][k], kFormantLevel[i + 1][k], t) * damping;
    }
}

void SolineEngine::onControl() {
    static constexpr unsigned kGain[8] = {pBass, pCello, pViola, pViolin, pTrumpet, pHorn, pChoir, pPerc};
    // Register mix with loudness compensation between the fixed filters.
    static constexpr float kTrim[8] = {1.0f, 1.0f, 1.55f, 2.0f, 2.3f, 0.95f, 1.1f, 0.8f};
    auto on = [&](unsigned i) { return p(kGain[i]) > 0.002f; };
    for (unsigned i = 0; i < 8; ++i) gain_[i].to(on(i) ? p(kGain[i]) * kTrim[i] : 0.0f, kInvTick);
    foot_[0] = on(0) || on(5) || on(6);
    foot_[1] = on(1) || on(2) || on(4) || on(5) || on(6);
    foot_[2] = on(3);
    choirOn_ = on(6);
    percOn_ = on(7);
    dual_ = p(pDetune) > 0.01f;
    dualGain_ = dual_ ? 0.74f : 1.0f; // two uncorrelated saws: keep the loudness
    percCoef_ = exp2Fast(-9.965784f * tickSeconds() / p(pPercDecay));

    const float inv = invSampleRate();
    bassLp_.set(820.0f, 0.15f, inv, kInvTick);
    celloLp_.set(1750.0f, 0.22f, inv, kInvTick);
    trumpetBp_.set(1450.0f, 0.42f, inv, kInvTick);
    hornLp_.set(640.0f, 0.5f, inv, kInvTick);
    if (choirOn_) setFormants();
    tuneDividers();

    const float rate = p(pEnsRate);
    ensemble_.set(0.61f * rate, 6.1f * rate, 2.6f * p(pEnsSlow), 0.55f * p(pEnsFast), p(pEnsTone));
    ensMix_.to(p(pEnsemble), kInvTick);
    width_.to(p(pWidth) * 1.4f, kInvTick);
    phaserMix_ = p(pPhaser);
    phaserOn_ = phaserMix_ > 0.003f;
    if (phaserOn_) phaser_.set(p(pPhRate), p(pPhDepth), p(pPhColor), phaserMix_);
    // The common bus rides its gain on the summed envelopes, like the shared VCA
    // of a paraphonic: one key is present and a ten-key chord does not clip.
    float keys = 0.0f;
    for (const Voice& v : voices_) keys += v.env.value();
    chordGain_.to(1.0f / (1.0f + 0.15f * std::max(0.0f, keys - 1.0f)), kInvTick);
    // Line hiss belongs to the machine but must stop with the last note.
    hiss_.to(keys > 0.0f ? 0.0022f * p(pAge) * p(pAge) : 0.0f, kInvTick);
    setOutputGain(p(pVolume) * 1.25f * (1.0f + 0.35f * pressure()));
}

// --- voices ---------------------------------------------------------------------

void SolineEngine::voiceStart(unsigned v, int note, float velocity, bool /*legato*/) {
    // Unsmoothed values: a setting sent together with the note belongs to this note.
    unsigned held = 0;
    for (const Voice& other : voices_) held += other.env.active() && !other.env.releasing() ? 1u : 0u;
    Voice& voice = voices_[v];
    voice.cls = static_cast<unsigned>(note % 12);
    voice.octave = static_cast<unsigned>(note / 12);
    const float hz = classHz_[voice.cls] * 1.2f * static_cast<float>(1u << voice.octave); // margin for bend and drift
    for (unsigned f = 0; f < 3; ++f) voice.foot[f] = hz * static_cast<float>(1u << f) < 0.42f * sampleRate();
    const float amount = target(pVelocity);
    voice.level = kVoiceLevel * (1.0f - amount + amount * velocity * (0.4f + 0.6f * velocity) * 1.2f);
    voice.env.setAdsr(target(pAttack), target(pDecay), target(pSustain), target(pRelease));
    voice.env.noteOn(); // from the current level: a stolen key does not click
    voice.percEnv = 0.6f + 0.4f * velocity;
    voice.percAttack = 0.0f;
    if (held == 0) vibFade_ = 0.0f;
    if (held == 0 || pi(pFTrig) == 1) filterEnv_.noteOn();
}

void SolineEngine::voiceKill(unsigned v) {
    Voice& voice = voices_[v];
    voice.env.reset();
    voice.amp.snap(0.0f);
    voice.perc.snap(0.0f);
    voice.percEnv = 0.0f;
}

void SolineEngine::voiceControl(unsigned v) {
    Voice& voice = voices_[v];
    voice.env.setAdsr(p(pAttack), p(pDecay), p(pSustain), p(pRelease));
    voice.amp.to(voice.env.next() * voice.level, kInvTick);
    voice.percEnv *= percCoef_;
    voice.percAttack += (1.0f - voice.percAttack) * 0.4f; // soft key click: the sines run freely
    const float gate = voice.env.releasing() ? voice.env.value() : 1.0f;
    voice.perc.to(voice.percEnv > 1.0e-4f ? voice.percEnv * voice.percAttack * voice.level * gate : 0.0f, kInvTick);
}

void SolineEngine::voiceRender(unsigned v, float* /*l*/, float* /*r*/, unsigned n) {
    Voice& voice = voices_[v];
    const unsigned c = voice.cls;
    const float start = voice.amp.value, step = voice.amp.inc;
    for (unsigned f = 0; f < 3; ++f) {
        if (!foot_[f] || !voice.foot[f]) continue;
        const unsigned shift = voice.octave + f;
        float* bus = bus_[f];
        for (unsigned d = 0; d < (dual_ ? 2u : 1u); ++d) {
            std::uint32_t phase = div_[d].phase[c] << shift;
            PhaseInc inc;
            inc.inc = div_[d].inc[c] << shift;
            inc.rinc = div_[d].rinc[c] * kHalves[shift];
            float a = start * dualGain_;
            const float da = step * dualGain_;
            for (unsigned i = 0; i < n; ++i) {
                a += da;
                bus[i] += a * blepSaw(phase, inc);
                phase += inc.inc;
            }
        }
    }
    voice.amp.value = start + step * static_cast<float>(n);

    if (percOn_ && (voice.perc.value > 1.0e-6f || voice.perc.inc != 0.0f) && voice.foot[2]) {
        // Drawbar-style percussion: 4' and 2 2/3' sines from the same divider.
        const std::uint32_t phase8 = div_[0].phase[c] << (voice.octave + 1u);
        const std::uint32_t inc8 = div_[0].inc[c] << (voice.octave + 1u);
        std::uint32_t second = phase8 * 2u, third = phase8 * 3u;
        const float mix = p(pPercHarm);
        const float a = 3.2f * (1.0f - 0.6f * mix), b = 3.2f * mix;
        for (unsigned i = 0; i < n; ++i) {
            percBus_[i] += voice.perc.next() * (a * sinPhase(second) + b * sinPhase(third));
            second += inc8 * 2u;
            third += inc8 * 3u;
        }
    }
}

// --- bus --------------------------------------------------------------------------

void SolineEngine::onBus(float* l, float* r, unsigned n) {
    for (unsigned d = 0; d < 2; ++d)
        for (unsigned c = 0; c < 12; ++c) div_[d].phase[c] += div_[d].inc[c] * n;

    for (unsigned i = 0; i < n; ++i) {
        const float b16 = bus_[0][i], b8 = bus_[1][i], b4 = bus_[2][i];
        bus_[0][i] = bus_[1][i] = bus_[2][i] = 0.0f;
        float x = percBus_[i] * gain_[7].next();
        percBus_[i] = 0.0f;
        bassLp_.tick(b16);
        x += bassLp_.lp * gain_[0].next();
        celloLp_.tick(b8);
        x += celloLp_.lp * gain_[1].next();
        x += violaLp_.lp(violaHp_.hp(b8)) * gain_[2].next();
        x += violinLp_.lp(violinHp_.hp(b4)) * gain_[3].next();
        trumpetBp_.tick(b8);
        x += (trumpetBp_.bp + 0.25f * (trumpetBp_.x - trumpetBp_.k * trumpetBp_.bp - trumpetBp_.lp)) * gain_[4].next();
        hornLp_.tick(b8 + 0.25f * b16);
        x += hornLp_.lp * gain_[5].next();
        const float choir = gain_[6].next();
        if (choirOn_) {
            const float in = b8 + 0.55f * b16;
            float y = 0.0f;
            for (unsigned k = 0; k < 4; ++k) { formant_[k].tick(in); y += formant_[k].bp * formantGain_[k]; }
            x += y * choir;
        }
        x = ladder_.process(x * chordGain_.next());
        x = x * tremolo_.next() + hiss_.next() * rng_.next();

        float wl, wr;
        ensemble_.process(x, wl, wr);
        const float m = ensMix_.next();
        float a = x + (wl - x) * m, b = x + (wr - x) * m;
        if (phaserOn_) phaser_.process(a, b);
        const float mid = 0.5f * (a + b), side = 0.5f * (a - b) * width_.next();
        l[i] += mid + side;
        r[i] += mid - side;
    }
}

} // namespace zero
