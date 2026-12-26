#include "engines/padsynth_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

namespace {

float hump(float hz, float centre, float width) {
    const float d = (hz - centre) / width;
    return 1.0f / (1.0f + d * d);
}

// One profile: level and position of harmonic h, and the width of its band.
struct Partial { float ratio, amp; };
struct Profile {
    float cents;      // band width of the first harmonic
    float scale;      // how the width grows with the harmonic (1 = constant in cents)
    unsigned count;
    Partial (*at)(unsigned h);
};

constexpr float kC4 = 261.6256f;

const Profile kProfiles[14] = {
    /* STEADY  */ {14.0f, 1.0f, 40, [](unsigned h) { const float f = static_cast<float>(h); return Partial{f, 1.0f / (f * (1.0f + 0.02f * f))}; }},
    /* WIDE    */ {48.0f, 1.0f, 40, [](unsigned h) { const float f = static_cast<float>(h); return Partial{f, 1.0f / f}; }},
    /* SPARSE  */ {16.0f, 0.9f, 9, [](unsigned h) {
                      static constexpr float r[9] = {1, 2, 3, 4, 6, 8, 12, 16, 24};
                      return Partial{r[h - 1], 1.0f / (0.6f + 0.4f * r[h - 1])}; }},
    /* VOCAL   */ {22.0f, 0.9f, 30, [](unsigned h) {
                      const float f = static_cast<float>(h), hz = f * kC4;
                      return Partial{f, (hump(hz, 560.0f, 150.0f) + 0.55f * hump(hz, 1050.0f, 170.0f) + 0.35f * hump(hz, 2700.0f, 300.0f) + 0.02f) / std::sqrt(f)}; }},
    /* BELLISH */ {9.0f, 0.6f, 9, [](unsigned h) {
                      static constexpr Partial r[9] = {{1.0f, 1.0f}, {2.0f, 0.5f}, {2.76f, 0.55f}, {4.07f, 0.3f}, {5.4f, 0.4f}, {6.8f, 0.2f}, {8.93f, 0.25f}, {13.3f, 0.12f}, {18.6f, 0.07f}};
                      return r[h - 1]; }},
    /* DARK    */ {26.0f, 1.0f, 14, [](unsigned h) { const float f = static_cast<float>(h); return Partial{f, 1.0f / (f * f)}; }},
    /* STRINGS */ {18.0f, 1.0f, 46, [](unsigned h) {
                      const float f = static_cast<float>(h), hz = f * kC4;
                      return Partial{f, (0.4f + hump(hz, 300.0f, 90.0f) + 0.8f * hump(hz, 1100.0f, 300.0f) + 1.3f * hump(hz, 2900.0f, 800.0f)) / f}; }},
    /* CHOIR   */ {30.0f, 0.8f, 30, [](unsigned h) {
                      const float f = static_cast<float>(h), hz = f * kC4;
                      return Partial{f, (hump(hz, 720.0f, 160.0f) + 0.7f * hump(hz, 1180.0f, 160.0f) + 0.55f * hump(hz, 2900.0f, 320.0f) + 0.015f) / std::sqrt(f)}; }},
    /* GLASS   */ {6.0f, 0.7f, 8, [](unsigned h) {
                      static constexpr Partial r[8] = {{1.0f, 1.0f}, {2.32f, 0.4f}, {4.25f, 0.5f}, {6.63f, 0.3f}, {9.38f, 0.3f}, {12.7f, 0.2f}, {16.4f, 0.12f}, {21.0f, 0.08f}};
                      return r[h - 1]; }},
    /* HOLLOW  */ {20.0f, 1.0f, 15, [](unsigned h) { const float f = static_cast<float>(2 * h - 1); return Partial{f, 1.0f / f}; }},
    /* AIR     */ {90.0f, 1.0f, 24, [](unsigned h) { const float f = static_cast<float>(h); return Partial{f, 1.0f / std::sqrt(f) * (h == 1 ? 1.4f : 0.6f)}; }},
    /* SWARM   */ {60.0f, 1.0f, 40, [](unsigned h) { const float f = static_cast<float>(h); return Partial{f, 1.0f / std::pow(f, 0.8f)}; }},
    /* ORGAN   */ {8.0f, 0.8f, 9, [](unsigned h) {
                      static constexpr Partial r[9] = {{0.5f, 0.7f}, {1.0f, 1.0f}, {1.5f, 0.45f}, {2.0f, 0.8f}, {3.0f, 0.5f}, {4.0f, 0.55f}, {5.0f, 0.2f}, {6.0f, 0.25f}, {8.0f, 0.35f}};
                      return r[h - 1]; }},
    /* METAL   */ {12.0f, 0.5f, 12, [](unsigned h) {
                      static constexpr Partial r[12] = {{1.0f, 0.9f}, {1.41f, 0.5f}, {2.09f, 0.6f}, {2.83f, 0.5f}, {3.56f, 0.4f}, {4.71f, 0.45f}, {5.87f, 0.32f}, {7.32f, 0.34f}, {9.14f, 0.24f}, {11.9f, 0.2f}, {15.7f, 0.16f}, {22.3f, 0.1f}};
                      return r[h - 1]; }},
};

} // namespace

PadsynthEngine::PadsynthEngine() : VaEngineBase("padsynth", "SPECTRAL PAD", EngineCategory::Wavetable, kVoices) {
    using namespace pad_param;
    info_.tagline = "SPECTRAL CLOUDS";

    section("MACRO");
    morph_ = add(kMacroMorph, "MORPH", 0.0f, 1.0f, 0.0f);
    bright_ = add(kMacroBright, "BRIGHT", 0.0f, 1.0f, 0.8f);
    spread_ = add(kMacroSpread, "SPREAD", 0.0f, 1.0f, 0.5f);

    section("SPECTRUM");
    const std::vector<std::string> classics = {"STEADY", "WIDE", "SPARSE", "VOCAL", "BELLISH", "DARK"};
    const std::vector<std::string> tables = {"PROFILE", "STRINGS", "CHOIR", "GLASS", "HOLLOW", "AIR", "SWARM", "ORGAN", "METAL"};
    seedA_ = addEnum(kSeedA, "PROFILE A", classics, 0);
    seedB_ = addEnum(kSeedB, "PROFILE B", classics, 3);
    tableA_ = addEnum(kTableA, "TABLE A", tables, 0);
    tableB_ = addEnum(kTableB, "TABLE B", tables, 0);
    rolloff_ = add(kRolloff, "ROLLOFF", 0.0f, 1.0f, 0.6f);
    shimmer_ = add(kShimmer, "SHIMMER", 0.0f, 1.0f, 0.0f);
    sub_ = add(kSub, "SUB", 0.0f, 1.0f, 0.0f);

    section("FILTER");
    filterType_ = addEnum(kFilterType, "FLT TYPE", {"LP12", "LP24", "BP", "HP"}, 0);
    cutoff_ = addExp(kCutoff, "CUTOFF", 60.0f, 20000.0f, 20000.0f, "Hz");
    reso_ = add(kReso, "RESO", 0.0f, 1.0f, 0.0f);
    filterEnv_ = add(kFilterEnv, "FLT ENV", -1.0f, 1.0f, 0.0f);
    keyTrack_ = add(kKeyTrack, "KEY TRACK", 0.0f, 1.0f, 0.0f);
    velFilter_ = add(kVelFilter, "VEL>FLT", 0.0f, 1.0f, 0.0f);

    section("ENV");
    attack_ = add(kAttack, "ATTACK", 0.005f, 4.0f, 0.4f, "s");
    decay_ = add(kDecay, "DECAY", 0.05f, 4.0f, 1.0f, "s");
    sustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.9f);
    release_ = add(kRelease, "RELEASE", 0.05f, 4.0f, 1.2f, "s");

    section("MOTION");
    detune_ = add(kDetune, "DETUNE", 0.0f, 20.0f, 6.0f, "ct");
    drift_ = add(kDrift, "DRIFT", 0.0f, 1.0f, 0.2f);
    lfoRate_ = addExp(kLfoRate, "LFO RATE", 0.02f, 10.0f, 0.15f, "Hz");
    lfoMorph_ = add(kLfoMorph, "LFO>MORPH", 0.0f, 1.0f, 0.0f);
    lfoFilter_ = add(kLfoFilter, "LFO>FLT", 0.0f, 1.0f, 0.0f);
    morphEnv_ = add(kMorphEnv, "MORPH ENV", -1.0f, 1.0f, 0.0f);
    morphTime_ = addExp(kMorphTime, "MORPH TIME", 0.05f, 12.0f, 2.0f, "s");
    vibrato_ = add(kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);

    section("OUT");
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    aliasMacro(kMacroRelease, "RELEASE", kRelease);
}

// 64 cycles of the note in 8192 samples for the four bright profiles, 4096
// (31 harmonics) for the rest. Each partial becomes a Gaussian band
// of random complex bins (its phase is random anyway), so a table costs a few
// thousand additions plus one inverse FFT per octave level, shared by two.
void PadsynthEngine::buildTables() {
    constexpr unsigned kLog2 = 13;
    // Pairs that share a transform, long ones first.
    static constexpr std::uint8_t kPairs[7][2] = {{0, 1}, {6, 11}, {3, 7}, {9, 10}, {2, 4}, {5, 8}, {12, 13}};
    constexpr float kCycles = 64.0f;
    constexpr unsigned kGauss = 96;
    float gauss[kGauss];
    for (unsigned i = 0; i < kGauss; ++i) {
        const float x = 3.0f * static_cast<float>(i) / kGauss;
        gauss[i] = std::exp(-0.5f * x * x);
    }
    TablePairSynth synth(kLog2);
    NoiseGen rng;
    for (unsigned t = 0; t < 7; ++t) {
        const unsigned log2n = t < 2 ? kLog2 : kLog2 - 1;
        const int topBin = (1 << (log2n - 1)) - 1;
        synth.begin(log2n);
        for (unsigned w = 0; w < 2; ++w) {
            const Profile& pr = kProfiles[kPairs[t][w]];
            rng.seed(0x5EED + kPairs[t][w]);
            for (unsigned h = 1; h <= pr.count; ++h) {
                const Partial part = pr.at(h);
                const float centre = part.ratio * kCycles;
                const float sigma = std::max(0.4f, kCycles * pr.cents * 0.000578f * std::pow(part.ratio, pr.scale));
                const float amp = part.amp * 0.75f / std::sqrt(sigma), step = static_cast<float>(kGauss) / (3.0f * sigma);
                const int lo = std::max(1, static_cast<int>(centre - 3.0f * sigma)), hi = std::min(topBin, static_cast<int>(centre + 3.0f * sigma) + 1);
                for (int k = lo; k <= hi; ++k) {
                    const unsigned g = static_cast<unsigned>(std::fabs(static_cast<float>(k) - centre) * step);
                    if (g < kGauss) synth.bin(w, static_cast<unsigned>(k), amp * gauss[g] * rng.next(), amp * gauss[g] * rng.next());
                }
            }
        }
        synth.finish(tables_[kPairs[t][0]], tables_[kPairs[t][1]], t < 2 ? 5 : 4, kCycles, kCycles, 0.5f);
    }
}

bool PadsynthEngine::onInitialize() {
    if (tables_[0].data.empty()) buildTables(); // independent of the sample rate
    return true;
}

void PadsynthEngine::onReset() {
    lfo_.reset();
    wander_.reset();
    lfoValue_ = 0.0f;
}

const LoopTable& PadsynthEngine::tableOf(unsigned which) const {
    const int newer = pi(which == 0 ? tableA_ : tableB_);
    return tables_[newer > 0 ? kClassics + static_cast<unsigned>(newer) - 1u : static_cast<unsigned>(pi(which == 0 ? seedA_ : seedB_))];
}

void PadsynthEngine::voiceKill(unsigned i) {
    Voice& v = v_[i];
    v.env = Swell{};
    v.rng.seed(400 + i * 13);
    v.fresh = true;
}

void PadsynthEngine::voiceStart(unsigned i, int note, float velocity, bool) {
    Voice& v = v_[i];
    const bool sounding = v.env.stage != Swell::Stage::Idle;
    v.note = static_cast<float>(note);
    v.vel = velocity;
    v.age = 0.0f;
    v.env.stage = Swell::Stage::Attack; // from the current level: no click on steal
    if (sounding) return;
    for (unsigned r = 0; r < kReaders; ++r) {
        v.phase[r] = v.rng.nextU32();
        v.drift[r] = v.driftTo[r] = v.rng.next();
    }
    v.subPhase = v.vibPhase = 0;
    v.tilt[0] = v.tilt[1] = 0.0f;
    for (unsigned c = 0; c < 2; ++c) { v.svf[c].reset(); v.ladder[c].reset(); }
    v.fresh = true;
}

void PadsynthEngine::voiceRelease(unsigned i) {
    if (v_[i].env.stage != Swell::Stage::Idle) v_[i].env.stage = Swell::Stage::Release;
}

void PadsynthEngine::onControl() {
    lfoValue_ = lfo_.tick(p(lfoRate_), tickSeconds(), LfoShape::Sine);
    const float s = p(spread_);
    width_ = s * (2.0f - s); // half way is already wide
}

void PadsynthEngine::voiceControl(unsigned i) {
    Voice& v = v_[i];
    const float dt = tickSeconds();
    Swell& e = v.env;
    switch (e.stage) {
    case Swell::Stage::Attack:
        e.level += dt / p(attack_);
        if (e.level >= 1.0f) { e.level = 1.0f; e.stage = Swell::Stage::Decay; }
        break;
    case Swell::Stage::Decay: {
        const float to = p(sustain_);
        e.level = std::max(to, e.level - dt / p(decay_));
        if (to <= 0.0f && e.level <= 0.0f && v.gain.value <= 1.0e-6f) e.stage = Swell::Stage::Idle;
        break;
    }
    case Swell::Stage::Release:
        // The voice ends one tick after the ramp has reached zero.
        if (e.level <= 0.0f) { e.level = 0.0f; e.stage = Swell::Stage::Idle; }
        else e.level = std::max(0.0f, e.level - dt / p(release_));
        break;
    case Swell::Stage::Idle: break;
    }
    v.age += dt;

    v.vibPhase += static_cast<std::uint32_t>(5.1f * dt * 4294967296.0f);
    const float fade = std::min(1.0f, v.age * 0.8f);
    const float base = v.note + bend() + (p(vibrato_) * fade * 0.4f + modWheel() * 0.35f) * sinPhase(v.vibPhase);

    // Morph position: knob, LFO, a rise (or fall) over the note, aftertouch.
    const float rise = 1.0f - exp2Fast(-3.0f * v.age / p(morphTime_));
    const float morph = clampf(p(morph_) + 0.5f * p(lfoMorph_) * lfoValue_ + p(morphEnv_) * rise, 0.0f, 1.0f);
    v.useA = morph < 0.9995f;
    v.useB = morph > 0.0005f;
    auto ramp = [&](Ramp& r, float to) { if (v.fresh) r.snap(to); else r.to(to, kInvTick); };
    ramp(v.mixA, v.useA ? sinTurnsBipolar(0.25f + 0.25f * morph) : 0.0f);
    ramp(v.mixB, v.useB ? sinTurnsBipolar(0.25f * morph) : 0.0f);

    // Readers: two per channel, spread around the note, each wandering a little.
    static constexpr float kOffset[kReaders] = {1.0f, -0.62f, -1.0f, 0.71f};
    const float detune = p(detune_) * (0.5f + p(spread_)) * 0.01f, wander = p(drift_) * 0.09f;
    for (unsigned r = 0; r < kReaders; ++r) {
        if ((v.rng.nextU32() >> 23) == 0) v.driftTo[r] = v.rng.next(); // new goal every ~0.2 s
        v.drift[r] += (v.driftTo[r] - v.drift[r]) * 0.0015f;
        v.inc[r] = hzToInc(noteToHz(base + kOffset[r] * detune + v.drift[r] * wander) * (1.0f / 64.0f), invSampleRate());
    }
    const float hz = noteToHz(base), loops = hz * (1.0f / 64.0f) * invSampleRate() * 1.012f;
    const LoopTable& a = tableOf(0);
    const LoopTable& b = tableOf(1);
    v.read[0].set(a, loops);
    v.read[1].set(b, loops);
    v.shimmer[0].set(a, loops * 2.0f);
    v.shimmer[1].set(b, loops * 2.0f);
    v.shim = p(shimmer_) * p(shimmer_) * 1.2f;
    v.subInc = hzToInc(hz * 0.5f, invSampleRate());
    ramp(v.sub, p(sub_) * 0.6f);

    // ROLLOFF: a shelf above ~3 f0, flat at 0.6 (the exponent the tables were
    // drawn with), +11 dB at 0 and -15 dB at 1.
    v.tiltCoef = clampf(kTwoPi * 3.0f * hz * invSampleRate(), 0.0f, 0.6f);
    const float roll = p(rolloff_) - 0.6f;
    ramp(v.tiltGain, exp2Fast(roll > 0.0f ? -6.2f * roll : -3.1f * roll));

    const float env = e.shaped();
    const float cut = clampf(p(cutoff_) * 0.6f * (0.08f + 1.92f * p(bright_)) *
                                 exp2Fast(5.0f * p(filterEnv_) * env + p(keyTrack_) * (v.note - 60.0f) * (1.0f / 12.0f) +
                                          2.5f * p(velFilter_) * (v.vel - 0.8f) + 2.0f * p(lfoFilter_) * lfoValue_ + 1.5f * pressure()),
                             40.0f, 19000.0f);
    const bool ladder = pi(filterType_) == 1;
    for (unsigned c = 0; c < 2; ++c) {
        if (ladder) v.ladder[c].set(cut, p(reso_), invSampleRate(), kInvTick);
        else v.svf[c].set(cut, p(reso_), invSampleRate(), kInvTick);
    }
    const float touch = 0.3f + 0.7f * v.vel; // pads keep some body at low velocity
    const float trim = roll < 0.0f ? exp2Fast(1.2f * roll) : 1.0f; // a brighter tilt is also louder
    if (v.fresh) v.gain.snap(0.0f);
    v.gain.to(env * touch * trim * p(volume_) * 0.29f, kInvTick);
    v.fresh = false;
}

void PadsynthEngine::voiceRender(unsigned i, float* outL, float* outR, unsigned n) {
    Voice& v = v_[i];
    float x[2][kTick] = {};
    const LoopReader* read = v.read;
    const float shim = v.shim;
    for (unsigned t = 0; t < 2; ++t) {
        if (!(t == 0 ? v.useA : v.useB) && (t == 0 ? v.mixA : v.mixB).value <= 1.0e-5f) continue;
        const Ramp mix0 = t == 0 ? v.mixA : v.mixB;
        const LoopReader r = read[t], s = v.shimmer[t];
        for (unsigned c = 0; c < 2; ++c) {
            std::uint32_t p0 = v.phase[2 * c], p1 = v.phase[2 * c + 1];
            const std::uint32_t i0 = v.inc[2 * c], i1 = v.inc[2 * c + 1];
            Ramp mix = mix0;
            float* y = x[c];
            if (shim > 1.0e-4f) {
                for (unsigned k = 0; k < n; ++k) {
                    y[k] += (r.hermite(p0) + r.hermite(p1) + s.hermite(p0 + p0) * shim) * mix.next();
                    p0 += i0;
                    p1 += i1;
                }
            } else {
                for (unsigned k = 0; k < n; ++k) { y[k] += (r.hermite(p0) + r.hermite(p1)) * mix.next(); p0 += i0; p1 += i1; }
            }
        }
    }
    for (unsigned r = 0; r < kReaders; ++r) v.phase[r] += v.inc[r] * n;
    for (unsigned k = 0; k < n; ++k) { v.mixA.next(); v.mixB.next(); }

    // Stereo width, tilt and sub.
    const float side = width_;
    const bool subOn = v.sub.value > 1.0e-4f || v.sub.inc > 0.0f;
    const float ca = v.tiltCoef;
    for (unsigned k = 0; k < n; ++k) {
        const float mid = 0.5f * (x[0][k] + x[1][k]), s = 0.5f * (x[0][k] - x[1][k]) * side;
        const float g = v.tiltGain.next();
        const float l = mid + s, r = mid - s;
        v.tilt[0] += (l - v.tilt[0]) * ca;
        v.tilt[1] += (r - v.tilt[1]) * ca;
        x[0][k] = v.tilt[0] + (l - v.tilt[0]) * g;
        x[1][k] = v.tilt[1] + (r - v.tilt[1]) * g;
    }
    if (subOn) {
        for (unsigned k = 0; k < n; ++k) {
            const float s = sinPhase(v.subPhase) * v.sub.next();
            v.subPhase += v.subInc;
            x[0][k] += s;
            x[1][k] += s;
        }
    } else v.subPhase += v.subInc * n;

    const Ramp gain = v.gain;
    float* out[2] = {outL, outR};
    const int type = pi(filterType_);
    for (unsigned c = 0; c < 2; ++c) {
        v.gain = gain;
        float* y = x[c];
        SvfFilter& f = v.svf[c];
        switch (type) {
        case 0: for (unsigned k = 0; k < n; ++k) { f.tick(y[k]); out[c][k] += f.lp * v.gain.next(); } break;
        case 1: for (unsigned k = 0; k < n; ++k) out[c][k] += v.ladder[c].process(y[k]) * v.gain.next(); break;
        case 2: for (unsigned k = 0; k < n; ++k) { f.tick(y[k]); out[c][k] += 2.4f * f.bp * v.gain.next(); } break;
        default: for (unsigned k = 0; k < n; ++k) { f.tick(y[k]); out[c][k] += (f.x - f.k * f.bp - f.lp) * v.gain.next(); } break;
        }
    }
}

} // namespace zero
