#include "engines/westcoast_engine.h"

namespace zero {

using namespace dsp;

namespace {
constexpr float kGain = 0.44f; // full-velocity strike at VOLUME 0.8: about 0.35 peak
// DEEP folder: how the drive is shared between its two stages.
constexpr float kDeepA0 = 0.14f, kDeepA1 = 0.44f, kDeepB0 = 0.17f, kDeepB1 = 0.32f;
constexpr float kGateFloor = 2.0e-4f;

inline float vocal(float s, float s3) { return 1.4f * s * (s < 0.0f ? -s : s) - 0.4f * s3; } // s3 = third harmonic
inline float modShape(unsigned wave, std::uint32_t p) {
    switch (wave) {
    case 1: return triTurn32(p);
    case 2: return satCubic(3.0f * sinTurn32(p));
    case 3: return vocal(sinTurn32(p), sinTurn32(3u * p));
    default: return sinTurn32(p);
    }
}
void modShape4(unsigned wave, const std::uint32_t* q, float* out) {
    if (wave == 1u) {
        for (unsigned j = 0; j < 4u; ++j) out[j] = triTurn32(q[j]);
        return;
    }
    sinTurn32x4(q, out);
    if (wave == 2u) for (unsigned j = 0; j < 4u; ++j) out[j] = satCubic(3.0f * out[j]);
    if (wave == 3u) {
        const std::uint32_t q3[4] = {3u * q[0], 3u * q[1], 3u * q[2], 3u * q[3]};
        float s3[4];
        sinTurn32x4(q3, s3);
        for (unsigned j = 0; j < 4u; ++j) out[j] = vocal(out[j], s3[j]);
    }
}
} // namespace

WestCoastEngine::WestCoastEngine() : VaEngineBase("westcoast", "COMPLEX OSCILLATOR", EngineCategory::Other, 6) {
    using namespace wc_param;
    info_.version = "1.0.0";
    info_.tagline = "Wavefolder + LPG";

    section("OSC");
    waveP_ = addEnum(kWave, "WAVE", {"SINE", "HALF", "TRI", "SQUARE", "SAW"}, 0);
    sub_ = add(kSub, "SUB", 0.0f, 1.0f, 0.0f);
    noise_ = add(kNoise, "NOISE", 0.0f, 1.0f, 0.0f);
    glide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");
    mode_ = addEnum(kMode, "MODE", {"POLY", "MONO", "LEGATO"}, 0);
    drift_ = add(kDrift, "DRIFT", 0.0f, 1.0f, 0.15f);
    section("MOD OSC");
    ratio_ = add(kMacroRatio, "RATIO", 0.25f, 8.0f, 1.0f, "x");
    fine_ = add(kModFine, "MOD FINE", -100.0f, 100.0f, 0.0f, "ct");
    modWaveP_ = addEnum(kModWave, "MOD WAVE", {"SINE", "TRI", "SQUARE", "VOCAL"}, 0);
    index_ = add(kModIndex, "MOD INDEX", 0.0f, 8.0f, 1.0f);
    ring_ = add(kRing, "AM/RING", 0.0f, 1.0f, 0.0f);
    cross_ = add(kCross, "CROSS FB", 0.0f, 1.0f, 0.0f);
    section("FOLDER");
    fold_ = add(kMacroFold, "FOLD", 1.0f, 8.0f, 2.0f, "x");
    folderP_ = addEnum(kFolder, "FOLDER", {"SINE", "TRI", "DEEP"}, 0);
    symmetry_ = add(kSymmetry, "SYMMETRY", -1.0f, 1.0f, 0.0f);
    lfoRate_ = add(kLfoRate, "LFO RATE", 0.1f, 12.0f, 4.0f, "Hz");
    lfoDepth_ = add(kLfoDepth, "LFO DEPTH", 0.0f, 1.0f, 0.0f);
    section("GATE");
    cutoff_ = add(kCutoff, "CUTOFF", 100.0f, 8000.0f, 1700.0f, "Hz");
    resonance_ = add(kResonance, "RESONANCE", 0.0f, 1.0f, 0.08f);
    gateModeP_ = addEnum(kGateMode, "GATE MODE", {"BOTH", "FILTER", "VCA"}, 0);
    strike_ = add(kMacroStrike, "STRIKE", 0.0f, 1.0f, 0.3f);
    attack_ = addExp(kAttack, "ATTACK", 0.001f, 4.0f, 0.001f, "s");
    decay_ = add(kMacroDecay, "DECAY", 0.01f, 2.0f, 0.4f, "s");
    sustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.0f);
    release_ = addExp(kRelease, "RELEASE", 0.01f, 8.0f, 0.08f, "s");
    section("FUNCTION");
    fgRise_ = addExp(kFgRise, "RISE", 0.001f, 4.0f, 0.002f, "s");
    fgFall_ = addExp(kFgFall, "FALL", 0.005f, 8.0f, 0.3f, "s");
    fgMode_ = addEnum(kFgMode, "FG MODE", {"ONCE", "HOLD", "CYCLE"}, 0);
    fgFold_ = add(kFgFold, "FG>FOLD", -1.0f, 1.0f, 0.0f);
    fgIndex_ = add(kFgIndex, "FG>INDEX", -1.0f, 1.0f, 0.0f);
    fgPitch_ = add(kFgPitch, "FG>PITCH", -36.0f, 36.0f, 0.0f, "st");
    section("OUT");
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    width_ = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.0f);
}

bool WestCoastEngine::onInitialize() {
    for (std::size_t v = 0; v < voices_.size(); ++v) {
        voices_[v].rng.seed(static_cast<std::uint32_t>(v) + 101u);
        for (DcBlocker& d : voices_[v].dc) d.setSampleRate(sampleRate() * 0.6f); // ~17 Hz
    }
    lfoGen_.seed(5);
    strikeCoef_ = decayCoef(0.046f, tickSeconds()); // the 8 ms time constant of the strike pulse
    return true;
}

void WestCoastEngine::onReset() {
    lfoGen_.reset();
    lastNote_ = -1.0f;
}

void WestCoastEngine::onParameter(unsigned index) {
    if (index == mode_) setVoiceMode(static_cast<VoiceMode>(pi(mode_)));
}

void WestCoastEngine::onControl() {
    const float dt = tickSeconds();
    wave_ = static_cast<unsigned>(pi(waveP_));
    modWave_ = static_cast<unsigned>(pi(modWaveP_));
    folder_ = static_cast<unsigned>(pi(folderP_));
    gateMode_ = static_cast<unsigned>(pi(gateModeP_));
    stereo_ = p(width_) > 0.001f;
    glideCoef_ = glideCoef(p(glide_), dt);
    fgUp_ = dt / p(fgRise_);
    fgDown_ = dt / p(fgFall_);
    decayRate_ = dt / (0.45f * p(decay_));
    releaseRate_ = dt / (0.24f * p(release_));
    attackCoef_ = 1.0f - exp2Fast(-2.1f * dt / p(attack_));
    lfo_ = lfoGen_.tick(p(lfoRate_), dt, LfoShape::Sine);
    modFine_ = exp2Fast(p(fine_) * (1.0f / 1200.0f));
}

void WestCoastEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    Voice& s = voices_[v];
    const float n = static_cast<float>(note);
    if (!s.active) {
        s.pitch.jump(lastNote_ >= 0.0f && target(glide_) > 0.002f ? lastNote_ : n);
        s.carrier = s.modulator = s.sub = 0;
        s.gate = s.fg = s.crossState = 0.0f;
        s.fgStage = Fg::Idle;
        for (auto& side : s.history)
            for (float& h : side) h = 0.0f;
        for (unsigned side = 0; side < 2; ++side) { s.dc[side].reset(); s.filter[side].reset(); }
        s.fresh = true;
    } else if (target(glide_) <= 0.002f) {
        s.pitch.jump(n);
    }
    s.pitch.goal = lastNote_ = n;
    s.velocity = velocity;
    s.active = s.held = true;
    s.ending = false;
    if (legato) return;
    // No two strikes on a real gate are the same.
    const float d = target(drift_);
    s.driftPitch = 0.09f * d * s.rng.next();
    s.driftTone = 1.0f + 0.22f * d * s.rng.next();
    s.lighting = true;
    s.strike.trigger();
    s.fgStage = Fg::Rise;
}

void WestCoastEngine::voiceKill(unsigned v) {
    voices_[v].active = false;
    voices_[v].gate = 0.0f;
}

// Linear segments bent towards an exponential feel; advances one tick.
float WestCoastEngine::runFunction(Voice& s) const {
    const int mode = pi(fgMode_);
    switch (s.fgStage) {
    case Fg::Rise:
        s.fg += fgUp_;
        if (s.fg >= 1.0f) { s.fg = 1.0f; s.fgStage = mode == 1 ? Fg::Hold : Fg::Fall; }
        break;
    case Fg::Hold:
        if (!s.held || mode != 1) s.fgStage = Fg::Fall;
        break;
    case Fg::Fall:
        s.fg -= fgDown_;
        if (s.fg <= 0.0f) { s.fg = 0.0f; s.fgStage = mode == 2 ? Fg::Rise : Fg::Idle; }
        break;
    case Fg::Idle:
        if (mode == 2) s.fgStage = Fg::Rise;
        break;
    }
    return s.fg * (0.35f + 0.65f * s.fg);
}

void WestCoastEngine::voiceControl(unsigned v) {
    Voice& s = voices_[v];
    if (s.ending) { s.active = false; return; }

    // Vactrol: the lamp lights the cell in a millisecond; dark recovery slows
    // down as the cell gets darker, so the tail is long but quiet.
    const float hold = s.held ? p(sustain_) : 0.0f;
    if (s.lighting) {
        s.gate += (1.06f - s.gate) * attackCoef_;
        if (s.gate >= 1.0f) { s.gate = 1.0f; s.lighting = false; }
    } else if (s.gate > hold) {
        const float rate = s.held ? decayRate_ : releaseRate_;
        s.gate -= (s.gate - hold) * rate / (0.75f + 1.5f * (1.0f - s.gate) + rate);
    } else {
        s.gate += (hold - s.gate) * 0.05f;
    }
    if (!s.lighting && s.gate < kGateFloor && (!s.held || hold <= 0.0f)) { s.gate = 0.0f; s.ending = true; }

    const float strike = p(strike_) * s.strike.tick(strikeCoef_);
    const float fg = runFunction(s);
    const float key = s.pitch.tick(glideCoef_);
    const float hz = noteToHz(key + bend() + s.driftPitch + p(fgPitch_) * fg);
    const float modHz = hz * p(ratio_) * modFine_;
    const float half = 0.5f * invSampleRate();
    s.carrierInc = hzToInc(hz, half);
    s.modulatorInc = hzToInc(modHz, half);

    // Two nearly equal frequencies (MOD FINE, a ratio of 1.01) leave a subsonic
    // difference tone that only eats headroom: the DC blocker follows the key.
    s.dc[0].r = s.dc[1].r = 1.0f - kTwoPi * (hz > 100.0f ? 0.1f * hz : 10.0f) * invSampleRate();

    // Depth in turns; the top of the range bends over instead of turning to noise.
    float depth = 0.25f * (p(index_) + 8.0f * p(fgIndex_) * fg) * (0.25f + 1.5f * s.velocity);
    depth = depth < 0.0f ? 0.0f : depth / (1.0f + 0.4f * depth);
    float fold = p(fold_) * (1.0f + 0.5f * p(lfoDepth_) * lfo_) + 7.0f * p(fgFold_) * fg + 3.0f * modWheel();
    fold = clampf(fold, 1.0f, 9.0f);
    // Keep the folded side bands inside the 2x band: high keys get less of both.
    const float band = (1.0f + 1.57f * fold) * (hz + kTwoPi * depth * modHz);
    const float limit = 0.9f * sampleRate();
    if (band > limit) {
        const float k = limit / band;
        depth *= k;
        fold = 1.0f + (fold - 1.0f) * k;
    }

    const auto set = [&s](Ramp& ramp, float value) {
        if (s.fresh) ramp.snap(value);
        else ramp.to(value, kInvTick);
    };
    set(s.depth, depth);
    set(s.ring, p(ring_));
    set(s.subLevel, 0.8f * p(sub_));
    set(s.fold, 0.25f * fold);                         // turns per unit of input
    set(s.bias, 0.22f * p(symmetry_));
    set(s.spread, 0.16f * p(width_));
    set(s.cross, 0.22f * p(cross_) * p(cross_));
    set(s.noise, 0.5f * p(noise_));

    const float open = clampf(s.gate + 0.35f * strike, 0.0f, 1.2f);
    const float gain = kGain * p(volume_) * s.velocity * (gateMode_ == 1u ? (s.gate < 0.08f ? s.gate * 12.5f : 1.0f) : open);
    if (s.fresh) s.amp.snap(0.0f);
    s.amp.to(s.ending ? 0.0f : gain, kInvTick);
    const float tone = p(cutoff_) * s.driftTone * (0.6f + 0.5f * s.velocity) * (1.0f + 1.5f * pressure());
    const float hzCut = gateMode_ == 2u ? 3.0f * tone : tone * (0.03f + 3.0f * open * (0.3f + 0.7f * open)) * (1.0f + 2.0f * strike);
    s.filter[0].set(hzCut, 0.95f * p(resonance_), invSampleRate(), kInvTick);
    if (stereo_) s.filter[1].set(hzCut, 0.95f * p(resonance_), invSampleRate(), kInvTick);

    static constexpr float kSlotPan[6] = {-0.35f, 0.35f, -0.6f, 0.6f, -0.15f, 0.15f};
    const float pan = p(width_) * kSlotPan[v];
    s.panL = pan > 0.0f ? 1.0f - pan : 1.0f;
    s.panR = pan < 0.0f ? 1.0f + pan : 1.0f;
    s.fresh = false;
}

float WestCoastEngine::carrierWave(std::uint32_t phase, const PhaseInc& f) const {
    switch (wave_) {
    case 1: return opShape<OpWave::Half>(sinTurn32(phase));
    case 2: return triTurn32(phase);
    case 3: return satCubic(4.0f * sinTurn32(phase));
    case 4: return blepSaw(phase + 0x80000000u, f); // starts at zero like the others
    default: return sinTurn32(phase);
    }
}

void WestCoastEngine::carrierWave4(const std::uint32_t* q, const PhaseInc& f, float* out) const {
    if (wave_ == 2u || wave_ == 4u) {
        for (unsigned j = 0; j < 4u; ++j) out[j] = carrierWave(q[j], f);
        return;
    }
    sinTurn32x4(q, out);
    if (wave_ == 1u) for (unsigned j = 0; j < 4u; ++j) out[j] = opShape<OpWave::Half>(out[j]);
    if (wave_ == 3u) for (unsigned j = 0; j < 4u; ++j) out[j] = satCubic(4.0f * out[j]);
}

inline float WestCoastEngine::foldOne(float x, float drive, float bias) const {
    const std::uint32_t p = turnsToPhase(x * drive + bias);
    switch (folder_) {
    case 1: { const float t = triTurn32(p); return 1.2f * (t - 0.22f * t * t * t); }
    case 2: { // the first folder drives a second, gentler one
        const float y = sinTurn32(turnsToPhase(x * (kDeepA0 + kDeepA1 * drive) + bias));
        return sinTurn32(turnsToPhase(y * (kDeepB0 + kDeepB1 * drive) + 0.5f * bias));
    }
    default: return sinTurn32(p);
    }
}

// Both oscillators at twice the sample rate, before the folder.
void WestCoastEngine::renderOscillators(Voice& s, float* x, unsigned m) {
    const std::uint32_t ci = s.carrierInc, mi = s.modulatorInc;
    PhaseInc f;
    f.inc = ci < 16u ? 16u : ci;
    if (wave_ == 4u) f.rinc = 1.0f / static_cast<float>(f.inc);
    // Ramps are per output sample; these loops take two steps in each.
    const float dDepth = 0.5f * s.depth.inc, dRing = 0.5f * s.ring.inc, dSub = 0.5f * s.subLevel.inc;
    float depth = s.depth.value, ring = s.ring.value, sub = s.subLevel.value;
    if (s.cross.value < 1.0e-5f && s.cross.inc <= 0.0f) {
        // No feedback path: four samples at a time.
        for (unsigned i = 0; i < m; i += 2) {
            const unsigned k = m - i >= 4u ? 4u : 2u;
            std::uint32_t q[4] = {s.modulator, s.modulator + mi, s.modulator + 2u * mi, s.modulator + 3u * mi};
            float mod[4], car[4];
            modShape4(modWave_, q, mod);
            for (unsigned j = 0; j < 4u; ++j)
                q[j] = s.carrier + j * ci + turnsToPhase(mod[j] * (depth + static_cast<float>(j + 1u) * dDepth));
            carrierWave4(q, f, car);
            for (unsigned j = 0; j < k; ++j) {
                ring += dRing;
                x[i + j] = car[j] * (1.0f + ring * (mod[j] - 1.0f));
            }
            depth += static_cast<float>(k) * dDepth;
            s.modulator += k * mi;
            s.carrier += k * ci;
            if (k == 4u) i += 2;
        }
    } else {
        float cross = s.cross.value;
        const float dCross = 0.5f * s.cross.inc;
        float fold = s.fold.value, bias = s.bias.value;
        const float dFold = 0.5f * s.fold.inc, dBias = 0.5f * s.bias.inc;
        for (unsigned i = 0; i < m; ++i) {
            depth += dDepth; ring += dRing; cross += dCross;
            const float mod = modShape(modWave_, s.modulator + turnsToPhase(cross * s.crossState));
            const float car = carrierWave(s.carrier + turnsToPhase(mod * depth), f);
            const float y = car * (1.0f + ring * (mod - 1.0f));
            x[i] = y;
            fold += dFold; bias += dBias;
            s.crossState += (foldOne(y, fold, bias) - s.crossState) * 0.6f; // tames the loop near fs
            s.modulator += mi;
            s.carrier += ci;
        }
        s.cross.value = cross;
    }
    s.depth.value = depth;
    s.ring.value = ring;
    if (sub > 1.0e-5f || dSub > 0.0f) {
        const std::uint32_t si = ci >> 1;
        for (unsigned i = 0; i < m; ++i) {
            sub += dSub;
            x[i] += sub * sinTurn32(s.sub);
            s.sub += si;
        }
    } else {
        s.sub += (ci >> 1) * m;
    }
    s.subLevel.value = sub;
}

// Wavefolder at 2x, then an 11-tap half-band decimator (-33 dB above 0.64 fs).
void WestCoastEngine::foldAndDecimate(Voice& s, const float* x, unsigned side, Ramp fold, Ramp bias, float* out, unsigned n) {
    float y[kHistory + kOver];
    float* h = s.history[side];
    for (unsigned i = 0; i < kHistory; ++i) y[i] = h[i];
    const unsigned m = 2u * n;
    float* w = y + kHistory;
    float d = fold.value, b = bias.value;
    const float dd = 0.5f * fold.inc, db = 0.5f * bias.inc;
    unsigned i = 0;
    if (folder_ != 1u) { // the sine folders, four samples at a time
        for (; i + 4u <= m; i += 4u) {
            std::uint32_t q[4];
            for (unsigned j = 0; j < 4u; ++j) {
                const float t = static_cast<float>(j + 1u), dj = d + t * dd;
                q[j] = turnsToPhase(x[i + j] * (folder_ == 2u ? kDeepA0 + kDeepA1 * dj : dj) + b + t * db);
            }
            sinTurn32x4(q, w + i);
            if (folder_ == 2u) {
                for (unsigned j = 0; j < 4u; ++j) {
                    const float t = static_cast<float>(j + 1u);
                    q[j] = turnsToPhase(w[i + j] * (kDeepB0 + kDeepB1 * (d + t * dd)) + 0.5f * (b + t * db));
                }
                sinTurn32x4(q, w + i);
            }
            d += 4.0f * dd;
            b += 4.0f * db;
        }
    }
    for (; i < m; ++i) {
        d += dd;
        b += db;
        w[i] = foldOne(x[i], d, b);
    }
    for (unsigned k = 0; k < n; ++k) {
        const float* c = y + 2u * k + 6u; // centre tap; needs 5 samples on both sides
        out[k] = 0.4894f * c[0] + 0.3034f * (c[-1] + c[1]) - 0.0809f * (c[-3] + c[3]) + 0.0329f * (c[-5] + c[5]);
    }
    for (unsigned k = 0; k < kHistory; ++k) h[k] = y[m + k];
}

void WestCoastEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    Voice& s = voices_[v];
    float x[kOver + 4], a[2][kTick];
    renderOscillators(s, x, 2u * n);
    Ramp left = s.bias, right = s.bias; // opposite bias: even harmonics in antiphase
    if (stereo_) {
        left.value += s.spread.value; left.inc += s.spread.inc;
        right.value -= s.spread.value; right.inc -= s.spread.inc;
        foldAndDecimate(s, x, 1, s.fold, right, a[1], n);
    }
    foldAndDecimate(s, x, 0, s.fold, left, a[0], n);
    const float steps = static_cast<float>(n);
    for (Ramp* ramp : {&s.fold, &s.bias, &s.spread}) ramp->value += ramp->inc * steps;

    // Local copies: through the members every sample would go to memory and back.
    const bool noisy = s.noise.value > 1.0e-5f || s.noise.inc > 0.0f;
    float hiss[kTick] = {};
    if (noisy) {
        Ramp level = s.noise;
        for (unsigned i = 0; i < n; ++i) hiss[i] = s.rng.next() * level.next();
        s.noise = level;
    }
    Ramp amp = s.amp;
    SvfFilter f0 = s.filter[0];
    DcBlocker d0 = s.dc[0];
    if (stereo_) {
        SvfFilter f1 = s.filter[1];
        DcBlocker d1 = s.dc[1];
        const float pl = s.panL, pr = s.panR;
        for (unsigned i = 0; i < n; ++i) {
            const float g = amp.next();
            f0.tick(d0.process(a[0][i]) + hiss[i]);
            f1.tick(d1.process(a[1][i]) + hiss[i]);
            l[i] += f0.lp * g * pl;
            r[i] += f1.lp * g * pr;
        }
        s.filter[1] = f1;
        s.dc[1] = d1;
    } else {
        for (unsigned i = 0; i < n; ++i) {
            f0.tick(d0.process(a[0][i]) + hiss[i]);
            const float y = f0.lp * amp.next();
            l[i] += y;
            r[i] += y;
        }
    }
    s.amp = amp;
    s.filter[0] = f0;
    s.dc[0] = d0;
    if (!stereo_) {
        s.filter[1] = s.filter[0]; // ready if WIDTH comes in
        s.dc[1] = s.dc[0];
        for (unsigned k = 0; k < kHistory; ++k) s.history[1][k] = s.history[0][k];
    }
}

} // namespace zero
