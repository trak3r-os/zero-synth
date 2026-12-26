// ZERO-OS — analog-style percussion voice, driven by a small patch.
// One hit is the sum of three layers, each skipped once it has decayed:
//
//   tone   two sine oscillators with a two-stage pitch envelope, a hold stage,
//          third-harmonic shaping and optional FM (kicks, toms, blocks, zaps)
//   noise  white noise, six detuned square oscillators or two band-limited
//          squares into a state-variable filter with two decays and an optional
//          multi-burst trigger (snare wires, claps, hats, cymbals, cowbells)
//   click  a millisecond-long filtered pulse with grit: the beater
//
// Tone and noise pass a saturator; a tone filter closes the voice. start() copies the patch, so the
// kit code can bend it per hit; control() runs every kTick samples.
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_filter.h"
#include "dsp/va_osc.h"

#include <algorithm>
#include <cstdint>

namespace zero::dsp {

enum class DrumSource : std::uint8_t {
    Noise,     // white
    Metal,     // six detuned squares, the classic analog cymbal bank
    Dense,     // the same bank plus the products of its pairs: closer to brass
    Squares    // two band-limited squares (cowbell, agogo)
};

struct DrumPatch {
    // Tone. Levels are peak amplitudes, `t60` the time to fall 60 dB.
    float hz = 100.0f, level = 0.0f, t60 = 0.2f, hold = 0.0f;
    float ratio2 = 1.5f, level2 = 0.0f, t60b = 0.1f;
    float h3 = 0.0f;                    // third harmonic: < 0 towards triangle, > 0 towards square
    float fm = 0.0f;                    // oscillator 2 -> phase of 1, in turns
    float sweepA = 0.0f, tcA = 0.01f;   // pitch envelopes: semitones above `hz`, time constant
    float sweepB = 0.0f, tcB = 0.06f;
    // Noise.
    DrumSource source = DrumSource::Noise;
    float sourceHz = 205.0f, sourceRatio = 1.5f; // lowest square of the bank; ratio of the pair (Squares)
    float filterHz = 3000.0f, res = 0.2f;
    float filterSweep = 0.0f, filterTc = 0.03f;
    float bp = 0.0f, lp = 0.0f, nT60 = 0.1f;     // short envelope
    float bpTail = 0.0f, hp = 0.0f, tailT60 = 0.2f; // long envelope
    float cutHz = 0.0f;                          // extra low cut after the filter, 0 = off
    float attack = 0.0f;                         // fade-in of the layer in seconds
    unsigned bursts = 0;                         // extra triggers of the short envelope
    float burstGap = 0.01f;
    // Click.
    float click = 0.0f, clickHz = 4000.0f, clickT60 = 0.006f;
    // Output.
    float drive = 0.0f;                          // 0..1
    float toneHz = 0.0f;                         // low-pass after the drive, 0 = off
    float gain = 1.0f, pan = 0.0f, wide = 0.0f;

    // Builder helpers: patches read as one line per layer.
    DrumPatch& body(float f, float l, float t, float h = 0.0f) { hz = f; level = l; t60 = t; hold = h; return *this; }
    DrumPatch& second(float r, float l, float t) { ratio2 = r; level2 = l; t60b = t; return *this; }
    DrumPatch& sweep(float a, float ta, float b = 0.0f, float tb = 0.06f) { sweepA = a; tcA = ta; sweepB = b; tcB = tb; return *this; }
    DrumPatch& shape(float third, float index = 0.0f) { h3 = third; fm = index; return *this; }
    DrumPatch& noise(DrumSource s, float f, float q, float b, float l, float t) { source = s; filterHz = f; res = q; bp = b; lp = l; nT60 = t; return *this; }
    DrumPatch& tail(float b, float h, float t) { bpTail = b; hp = h; tailT60 = t; return *this; }
    DrumPatch& bank(float f, float r = 1.5f) { sourceHz = f; sourceRatio = r; return *this; }
    DrumPatch& bright(float st, float tc) { filterSweep = st; filterTc = tc; return *this; }
    DrumPatch& lowCut(float f) { cutHz = f; return *this; }
    DrumPatch& fade(float a) { attack = a; return *this; }
    DrumPatch& burst(unsigned n, float gap) { bursts = n; burstGap = gap; return *this; }
    DrumPatch& beater(float l, float f, float t) { click = l; clickHz = f; clickT60 = t; return *this; }
    DrumPatch& out(float g, float p = 0.0f, float w = 0.0f) { gain = g; pan = p; wide = w; return *this; }
    DrumPatch& dirt(float d, float f = 0.0f) { drive = d; toneHz = f; return *this; }
};

class DrumVoice {
public:
    static constexpr unsigned kTick = 16;

    void init(float sampleRate, std::uint32_t seed) {
        sr_ = sampleRate;
        invSr_ = 1.0f / sampleRate;
        rng_.seed(seed);
        clickRng_.seed(seed + 0x9E3779B9u);
        kill();
    }
    void kill() {
        active_ = choked_ = false;
        e1_ = e2_ = eN_ = eT_ = eC_ = 0.0f;
        last_ = residue_ = lpZ_ = cutZ_ = clickZ_ = 0.0f;
        burstsLeft_ = 0;
        svf_.reset();
    }
    bool active() const { return active_; }
    const DrumPatch& patch() const { return p_; }

    // `semis` transposes the hit for its whole life (note position in the kit).
    void start(const DrumPatch& patch, float semis) {
        // A voice that is still ringing jumps to the new hit: what it was
        // playing fades out over ~2 ms instead of being cut.
        residue_ = active_ ? last_ : 0.0f;
        p_ = patch;
        semis_ = semis;
        active_ = true;
        choked_ = false;
        e1_ = p_.level;
        e2_ = p_.level2;
        eN_ = eT_ = 1.0f;
        if (p_.bp <= 0.0f && p_.lp <= 0.0f) eN_ = 0.0f;
        if (p_.bpTail <= 0.0f && p_.hp <= 0.0f) eT_ = 0.0f;
        eC_ = p_.click;
        clickZ_ = 0.0f;
        env_[0] = env_[1] = env_[2] = 1.0f;
        envC_[0] = tcCoef(p_.tcA);
        envC_[1] = tcCoef(p_.tcB);
        envC_[2] = tcCoef(p_.filterTc);
        ph1_ = ph2_ = 0;
        hold_ = static_cast<unsigned>(p_.hold * sr_ * kInvTick + 0.5f);
        burstsLeft_ = p_.bursts;
        burstTicks_ = std::max(1u, static_cast<unsigned>(p_.burstGap * sr_ * kInvTick + 0.5f));
        burstCount_ = burstTicks_;
        fadeInc_ = p_.attack > 0.0f ? static_cast<float>(kTick) * invSr_ / p_.attack : 1.0f;
        fade_.snap(p_.attack > 0.0f ? 0.0f : 1.0f);
        fadeTarget_ = fade_.value;
        cC_ = t60Coef(p_.clickT60);
        clickA_ = lpCoef(p_.clickHz);
        toneA_ = p_.toneHz > 0.0f ? lpCoef(p_.toneHz) : 1.0f;
        cutA_ = p_.cutHz > 0.0f ? hpCoef(p_.cutHz) : 0.0f;
        const float d = clampf(p_.drive, 0.0f, 1.0f);
        driveGain_ = 0.55f + 2.6f * d + 15.0f * d * d * d; // 0.2 warms, 0.5 is loud, 1 is square
        driveComp_ = 0.9f / tanhFast(driveGain_ * 0.9f);
        floor_ = 1.0e-4f / driveGain_;
        if (p_.source != DrumSource::Noise)
            for (auto& ph : bank_) ph = rng_.nextU32(); // free-running oscillators: every hit differs
        svf_.reset();
        cutZ_ = lpZ_ = 0.0f; // the residue already carries the old output
        lastDecay_ = -1.0f;
        lastTune_ = 1.0e9f;
        first_ = true;
    }
    // Fast fade: closed hat on open hat, or a voice that must leave.
    void choke() { if (active_) { choked_ = true; lastDecay_ = -1.0f; burstsLeft_ = 0; } }

    // `tune` in semitones, `decay` multiplies every length.
    void control(float tune, float decay, float gl, float gr, float gs) {
        if (first_) { gl_.snap(gl); gr_.snap(gr); gs_.snap(gs); }
        else { gl_.to(gl, kInvTick); gr_.to(gr, kInvTick); gs_.to(gs, kInvTick); }

        const float st = tune + semis_;
        // Which layers run is decided here, once per tick, so the result does not
        // depend on how the host splits its blocks.
        toneOn_ = e1_ > floor_ || e2_ > floor_;
        secondOn_ = e2_ > floor_;
        noiseOn_ = eN_ > floor_ || eT_ > floor_ || burstsLeft_ > 0;
        clickOn_ = eC_ > floor_;
        if (toneOn_) {
            if (first_) inc_ = toneInc(st);
            env_[0] *= envC_[0];
            env_[1] *= envC_[1];
            const std::uint32_t to = toneInc(st);
            dInc_ = (static_cast<std::int32_t>(to) - static_cast<std::int32_t>(inc_)) / static_cast<std::int32_t>(kTick);
            if (secondOn_) inc2_ = static_cast<std::uint32_t>(std::min(static_cast<float>(inc_) * p_.ratio2, 1.9e9f));
        }
        if (decay != lastDecay_) {
            lastDecay_ = decay;
            if (choked_) c1_ = c2_ = cN_ = cT_ = t60Coef(0.018f);
            else {
                c1Run_ = t60Coef(p_.t60 * decay);
                c2_ = t60Coef(p_.t60b * decay);
                cN_ = t60Coef(p_.nT60 * decay);
                cT_ = t60Coef(p_.tailT60 * decay);
            }
        }
        if (!choked_) {
            if (hold_ > 0) { --hold_; c1_ = 1.0f; }
            else c1_ = c1Run_;
        }
        if (burstsLeft_ > 0 && --burstCount_ == 0) {
            --burstsLeft_;
            burstCount_ = burstTicks_;
            eN_ = 1.0f;
        }
        if (noiseOn_) {
            const float f = p_.filterHz * semisToRatio(p_.filterSweep * env_[2]);
            if (first_ || p_.filterSweep != 0.0f) svf_.set(f, p_.res, invSr_, kInvTick);
            else if (settle_ > 0) svf_.set(f, p_.res, invSr_, kInvTick);
            settle_ = p_.filterSweep != 0.0f ? 1 : 0;
            env_[2] *= envC_[2];
            if (p_.source != DrumSource::Noise && st != lastTune_) {
                lastTune_ = st;
                tuneBank(p_.sourceHz * semisToRatio(st));
            }
            fadeTarget_ = std::min(1.0f, fadeTarget_ + fadeInc_);
            fade_.to(fadeTarget_, kInvTick);
        }
        first_ = false;
        if (residue_ * residue_ < 1.0e-10f) residue_ = 0.0f;
        if (e1_ < floor_ && e2_ < floor_ && eN_ < floor_ && eT_ < floor_ && eC_ < floor_ && burstsLeft_ == 0 && residue_ == 0.0f)
            active_ = false;
    }

    // Adds into the buses; `side` feeds the kit's stereo widener.
    void render(float* l, float* r, float* side, unsigned n) {
        float x[kTick] = {};
        if (toneOn_) renderTone(x, n);
        if (noiseOn_) renderNoise(x, n);
        if (p_.drive > 0.0f)
            for (unsigned i = 0; i < n; ++i) x[i] = tanhFast(x[i] * driveGain_) * driveComp_;
        if (clickOn_) // after the drive: a saturated body must not swallow the beater
            for (unsigned i = 0; i < n; ++i) { // pulse + grit, low-passed
                clickZ_ += (eC_ * (0.55f + 0.9f * clickRng_.next()) - clickZ_) * clickA_;
                x[i] += clickZ_;
                eC_ *= cC_;
            }
        if (p_.toneHz > 0.0f)
            for (unsigned i = 0; i < n; ++i) x[i] = lpZ_ += (x[i] - lpZ_) * toneA_;
        if (residue_ != 0.0f)
            for (unsigned i = 0; i < n; ++i) { x[i] += residue_; residue_ *= 0.985f; }
        last_ = x[n - 1];
        for (unsigned i = 0; i < n; ++i) {
            l[i] += x[i] * gl_.next();
            r[i] += x[i] * gr_.next();
            side[i] += x[i] * gs_.next();
        }
    }

private:
    static constexpr float kInvTick = 1.0f / static_cast<float>(kTick);

    float t60Coef(float s) const { return exp2Fast(-9.965784f * invSr_ / std::max(s, 0.001f)); }
    float tcCoef(float s) const { return exp2Fast(-1.442695f * static_cast<float>(kTick) * invSr_ / std::max(s, 0.0003f)); }
    float lpCoef(float hz) const { const float g = tanPi(hz * invSr_); return std::min(1.0f, 2.0f * g / (1.0f + g)); }
    float hpCoef(float hz) const { const float g = tanPi(clampf(hz * invSr_, 0.0f, 0.45f)); return g / (1.0f + g); }
    std::uint32_t toneInc(float st) const {
        return hzToInc(p_.hz * semisToRatio(st + p_.sweepA * env_[0] + p_.sweepB * env_[1]), invSr_);
    }
    void tuneBank(float hz) {
        if (p_.source == DrumSource::Squares) {
            bankInc_[0].setHz(hz, invSr_);
            bankInc_[1].setHz(hz * p_.sourceRatio, invSr_);
            return;
        }
        // Inharmonic spread of the analog cymbal circuit (205..800 Hz).
        static constexpr float kRatio[6] = {1.0f, 1.483f, 1.801f, 2.546f, 2.631f, 3.897f};
        for (unsigned i = 0; i < 6; ++i) bankInc_[i].setHz(hz * kRatio[i], invSr_);
    }

    void renderTone(float* x, unsigned n) {
        const float h3 = p_.h3;
        const float fmScale = p_.fm * 1073741824.0f; // quarter turns, so +-2 turns fit an int32
        const bool two = secondOn_;
        for (unsigned i = 0; i < n; ++i) {
            std::uint32_t ph = ph1_;
            float add = 0.0f;
            if (two) {
                const float s2 = sinPhase(ph2_) * e2_;
                ph2_ += inc2_;
                e2_ *= c2_;
                if (p_.fm > 0.0f) ph += static_cast<std::uint32_t>(static_cast<std::int32_t>(clampf(s2 * fmScale, -2.1e9f, 2.1e9f))) << 2u;
                else add = s2;
            }
            float s = sinPhase(ph);
            s += h3 * s * (3.0f - 4.0f * s * s); // sin(3x) from sin(x)
            x[i] += s * e1_ + add;
            e1_ *= c1_;
            ph1_ += inc_;
            inc_ += static_cast<std::uint32_t>(dInc_);
        }
    }

    void renderSource(float* y, unsigned n) {
        if (p_.source == DrumSource::Noise) {
            for (unsigned i = 0; i < n; ++i) y[i] = rng_.next();
            return;
        }
        if (p_.source == DrumSource::Squares) {
            for (unsigned i = 0; i < n; ++i) {
                y[i] = 0.5f * (blepPulse(bank_[0], 0x80000000u, bankInc_[0]) + blepPulse(bank_[1], 0x80000000u, bankInc_[1]));
                bank_[0] += bankInc_[0].inc;
                bank_[1] += bankInc_[1].inc;
            }
            return;
        }
        // Squares step at both half turns; the BLEP branch is only taken near a
        // step. Without it a third of what the hat filter lets through is alias.
        std::uint32_t sum[kTick] = {};
        for (unsigned i = 0; i < n; ++i) y[i] = -1.0f;
        for (unsigned k = 0; k < 6; ++k) {
            const std::uint32_t inc = bankInc_[k].inc;
            const float rinc = bankInc_[k].rinc * (1.0f / 6.0f);
            std::uint32_t ph = bank_[k];
            for (unsigned i = 0; i < n; ++i) {
                ph += inc;
                const std::uint32_t up = ph >> 31;
                sum[i] += up;
                const std::uint32_t after = ph & 0x7FFFFFFFu;
                const std::uint32_t distance = std::min(after, 0x80000000u - after); // to the nearest step
                if (distance < inc) {
                    // polyBLEP residual scaled by 1/6 (t is a sixth of the usual one).
                    const float t = static_cast<float>(static_cast<std::int32_t>(distance)) * rinc;
                    const float r = 2.0f * t - 6.0f * t * t - (1.0f / 6.0f);
                    y[i] += up != 0u ? r : -r;
                }
            }
            bank_[k] = ph;
        }
        for (unsigned i = 0; i < n; ++i) y[i] += static_cast<float>(static_cast<std::int32_t>(sum[i])) * (1.0f / 3.0f);
        if (p_.source != DrumSource::Dense) return;
        // Products of oscillator pairs (an XOR of the squares) plus some noise.
        std::uint32_t a[3], b[3];
        for (unsigned k = 0; k < 3; ++k) { a[k] = bank_[k] - bankInc_[k].inc * n; b[k] = bank_[k + 3] - bankInc_[k + 3].inc * n; }
        for (unsigned i = 0; i < n; ++i) {
            std::uint32_t ring = 0;
            for (unsigned k = 0; k < 3; ++k) { a[k] += bankInc_[k].inc; b[k] += bankInc_[k + 3].inc; ring += (a[k] ^ b[k]) >> 31; }
            y[i] = 0.6f * y[i] + 0.5f * (static_cast<float>(static_cast<std::int32_t>(ring)) * (2.0f / 3.0f) - 1.0f) + 0.45f * rng_.next();
        }
    }
    void renderNoise(float* x, unsigned n) {
        float src[kTick];
        renderSource(src, n);
        const float bp = p_.bp, tail = p_.bpTail, lp = p_.lp, hp = p_.hp;
        for (unsigned i = 0; i < n; ++i) {
            svf_.tick(src[i]);
            float y = svf_.bp * (bp * eN_ + tail * eT_) + svf_.lp * lp * eN_;
            if (hp > 0.0f) y += (svf_.x - svf_.k * svf_.bp - svf_.lp) * hp * eT_;
            eN_ *= cN_;
            eT_ *= cT_;
            if (cutA_ > 0.0f) { // trapezoidal one-pole: stays a high-pass up to Nyquist
                const float v = (y - cutZ_) * cutA_;
                y -= v + cutZ_;
                cutZ_ += v + v;
            }
            x[i] += y * fade_.next();
        }
    }

    DrumPatch p_;
    float sr_ = 44100.0f, invSr_ = 1.0f / 44100.0f, semis_ = 0.0f;
    float e1_ = 0.0f, e2_ = 0.0f, eN_ = 0.0f, eT_ = 0.0f, eC_ = 0.0f;      // layer envelopes
    float c1_ = 1.0f, c1Run_ = 1.0f, c2_ = 1.0f, cN_ = 1.0f, cT_ = 1.0f, cC_ = 1.0f;
    float env_[3] = {}, envC_[3] = {};                                       // pitch A/B, filter
    std::uint32_t ph1_ = 0, ph2_ = 0, inc_ = 0, inc2_ = 0;
    std::int32_t dInc_ = 0;
    std::uint32_t bank_[6] = {};
    PhaseInc bankInc_[6]; // the first two serve the Squares source
    SvfFilter svf_;
    Ramp fade_, gl_, gr_, gs_;
    float fadeInc_ = 1.0f, fadeTarget_ = 1.0f;
    float clickZ_ = 0.0f, clickA_ = 1.0f, toneA_ = 1.0f, lpZ_ = 0.0f, cutA_ = 0.0f, cutZ_ = 0.0f;
    float driveGain_ = 1.0f, driveComp_ = 1.0f, floor_ = 1.0e-4f;
    float last_ = 0.0f, residue_ = 0.0f, lastDecay_ = -1.0f, lastTune_ = 1.0e9f;
    unsigned hold_ = 0, burstsLeft_ = 0, burstTicks_ = 1, burstCount_ = 1;
    int settle_ = 0;
    bool active_ = false, choked_ = false, first_ = false;
    bool toneOn_ = false, secondOn_ = false, noiseOn_ = false, clickOn_ = false; // layers of this tick
    NoiseGen rng_, clickRng_; // one per layer: the draw order must not depend on the block size
};

} // namespace zero::dsp
