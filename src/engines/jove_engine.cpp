#include "engines/jove_engine.h"

namespace zero {

using namespace dsp;

namespace {
enum Wave { kSaw, kPulse, kTri, kSine };
enum Mode { kPoly, kDual, kUnison, kSolo };
constexpr float kOutput = 1.6f;
// Boards in pairs around the centre: chords of any size stay balanced.
constexpr float kPan[8] = {-0.3f, 0.3f, -0.75f, 0.75f, -0.5f, 0.5f, -1.0f, 1.0f};
// Fixed component spread of each board: VCO tuning (relative) and filter (octaves).
constexpr float kTune[8] = {0.35f, -0.6f, 0.8f, -0.25f, -0.9f, 0.55f, 0.1f, -0.45f};
constexpr float kVcf[8] = {0.05f, -0.07f, 0.03f, 0.09f, -0.04f, -0.10f, 0.07f, -0.02f};

// Triangle from -1 at phase 0 to +1 half way: folded as an integer, which on
// the ARM11 is much cheaper than comparing floats.
inline float foldedTriangle(std::uint32_t phase) {
    const std::uint32_t mirror = static_cast<std::uint32_t>(static_cast<std::int32_t>(phase) >> 31);
    return static_cast<float>(static_cast<std::int32_t>(phase ^ mirror)) * (1.0f / 1073741824.0f) - 1.0f;
}
// Sine shaped from that triangle, a quarter turn earlier (same polynomial as sinTurnsBipolar).
inline float foldedSine(std::uint32_t phase) {
    const float t = 0.25f * foldedTriangle(phase + 0x40000000u), t2 = t * t;
    return t * (6.28316405f + t2 * (-41.33714338f + t2 * (81.34080683f - t2 * 70.9938293f)));
}

// Wave value at a phase; `w` = 2 * pulse width as a fraction.
template <int kWave> inline float wave(std::uint32_t phase, std::uint32_t width, float w) {
    if (kWave == kSaw) return rawSaw(phase);
    if (kWave == kPulse) return phase - width <= phase ? w : w - 2.0f; // two ramps apart: no DC
    if (kWave == kTri) return foldedTriangle(phase);
    return foldedSine(phase);
}
// 2^(8 x) for the FM input, where it runs per sample: no range reduction, no
// integer moves. Within 5e-5 up to |x| = 0.6, 3e-3 at the largest swing (0.95).
inline float exp2Of8(float x) {
    float y = 0.99999781f + x * (0.69309519f + x * (0.24026983f + x * (0.05609811f + x * 0.00954904f)));
    y *= y;
    y *= y;
    return y * y;
}
// Loudness match of the waves in the mixer.
constexpr float kWaveGain[4] = {0.62f, 0.46f, 0.72f, 0.62f};
} // namespace

JoveEngine::JoveEngine() : VaEngineBase("jove", "JOVE 8", EngineCategory::VirtualAnalog, kVoices) {
    info_.tagline = "TWIN VCO FLAGSHIP";

    section("OSC 1");
    iWave1_ = addEnum(1, "O1 WAVE", {"SAW", "PULSE", "TRI", "SQUARE"}, 0);
    iRange1_ = addEnum(2, "O1 RANGE", {"16'", "8'", "4'", "2'"}, 1);
    iLevel1_ = add(3, "O1 LEVEL", 0.0f, 1.0f, 0.8f);
    iXmod_ = add(4, "X-MOD", 0.0f, 1.0f, 0.0f);
    iPw_ = add(5, "PW", 0.05f, 0.95f, 0.5f);
    iPwm_ = add(6, "PWM", 0.0f, 1.0f, 0.0f);
    iPwmSrc_ = addEnum(7, "PWM SRC", {"LFO", "ENV 1"}, 0);

    section("OSC 2");
    iWave2_ = addEnum(8, "O2 WAVE", {"SAW", "PULSE", "TRI", "SINE"}, 0);
    iRange2_ = addEnum(9, "O2 RANGE", {"16'", "8'", "4'", "2'"}, 1);
    iSemi2_ = add(10, "O2 SEMI", -12.0f, 12.0f, 0.0f, "st");
    iFine2_ = add(11, "O2 FINE", -50.0f, 50.0f, 7.0f, "ct");
    iLevel2_ = add(12, "O2 LEVEL", 0.0f, 1.0f, 0.8f);
    iSync_ = addEnum(13, "SYNC", {"OFF", "ON"}, 0);
    iEnvPitch_ = add(14, "ENV1>O2", 0.0f, 1.0f, 0.0f);
    iNoise_ = add(15, "NOISE", 0.0f, 1.0f, 0.0f);

    section("FILTER");
    iHpf_ = addExp(16, "HPF", 10.0f, 4000.0f, 10.0f, "Hz");
    iCutoff_ = addExp(17, "CUTOFF", 40.0f, 16000.0f, 1100.0f, "Hz");
    iReson_ = add(18, "RESON", 0.0f, 1.0f, 0.18f);
    iSlope_ = addEnum(19, "SLOPE", {"24 DB", "12 DB"}, 0);
    iEnvAmt_ = add(20, "ENV AMT", -1.0f, 1.0f, 0.4f);
    iKeyTrack_ = add(25, "KEY TRACK", 0.0f, 1.0f, 0.4f);
    iLfoVcf_ = add(26, "LFO>VCF", 0.0f, 1.0f, 0.0f);
    iDrive_ = add(27, "DRIVE", 0.0f, 1.0f, 0.15f);

    section("ENV 1");
    iA1_ = addExp(28, "ATTACK 1", 0.001f, 6.0f, 0.03f, "s");
    iD1_ = addExp(29, "DECAY 1", 0.01f, 10.0f, 0.9f, "s");
    iS1_ = add(30, "SUSTAIN 1", 0.0f, 1.0f, 0.45f);
    iR1_ = addExp(31, "RELEASE 1", 0.005f, 10.0f, 0.5f, "s");
    iVelVcf_ = add(32, "VEL>VCF", 0.0f, 1.0f, 0.35f);

    section("ENV 2");
    iA2_ = addExp(33, "ATTACK 2", 0.001f, 6.0f, 0.01f, "s");
    iD2_ = addExp(34, "DECAY 2", 0.01f, 10.0f, 1.0f, "s");
    iS2_ = add(35, "SUSTAIN 2", 0.0f, 1.0f, 0.85f);
    iR2_ = addExp(36, "RELEASE 2", 0.005f, 10.0f, 0.4f, "s");
    iVelocity_ = add(37, "VELOCITY", 0.0f, 1.0f, 0.5f);
    iVolume_ = add(38, "VOLUME", 0.0f, 1.0f, 0.6f);

    section("LFO");
    iLfoRate_ = addExp(39, "LFO RATE", 0.05f, 30.0f, 4.5f, "Hz");
    iLfoWave_ = addEnum(40, "LFO WAVE", {"TRI", "SAW", "SQUARE", "RANDOM", "SMOOTH"}, 0);
    iLfoDelay_ = add(41, "LFO DELAY", 0.0f, 4.0f, 0.0f, "s");
    iVibrato_ = add(42, "VIBRATO", 0.0f, 1.0f, 0.0f);
    iLfoDest_ = addEnum(43, "VIB DEST", {"BOTH", "VCO 1", "VCO 2"}, 0);
    iLfoSync_ = addEnum(44, "LFO SYNC", {"FREE", "KEY"}, 0);

    section("VOICE");
    iMode_ = addEnum(45, "MODE", {"POLY", "DUAL", "UNISON", "SOLO"}, kPoly);
    iGlide_ = add(46, "GLIDE", 0.0f, 2.0f, 0.0f, "s");
    iDetune_ = add(47, "UNI DTUNE", 0.0f, 1.0f, 0.4f);
    iSpread_ = add(48, "SPREAD", 0.0f, 1.0f, 0.5f);
    iDrift_ = add(49, "DRIFT", 0.0f, 1.0f, 0.3f);

    aliasMacro(21, "CUTOFF", 17);
    aliasMacro(22, "RESON", 18);
    aliasMacro(23, "ENV AMT", 20);
    aliasMacro(24, "RELEASE", 36);
}

bool JoveEngine::onInitialize() {
    for (unsigned i = 0; i < kVoices; ++i) {
        Board& b = boards_[i];
        b.env1.setSampleRate(sampleRate() * kInvTick);
        b.env2.setSampleRate(sampleRate() * kInvTick);
        b.lfo.seed(100u + i);
        b.drift.seed(200u + i);
        b.noise.seed(300u + i);
        // Free-running VCOs: every voice starts anywhere in its cycle.
        b.osc1.phase = b.noise.nextU32();
        b.osc2.phase = b.noise.nextU32();
    }
    lfo_.seed(17);
    invInner_ = invSampleRate() / static_cast<float>(kOver);
    return true;
}

void JoveEngine::onReset() {
    decimL_.reset();
    decimR_.reset();
}

unsigned JoveEngine::stack() const {
    static constexpr unsigned kStack[4] = {1, 2, 8, 1};
    return kStack[pi(iMode_)];
}

void JoveEngine::onParameter(unsigned index) {
    if (index == iMode_) {
        // Old notes release on the boards they own; new ones use the new layout.
        const int m = pi(iMode_);
        setVoiceMode(m == kUnison ? VoiceMode::Mono : (m == kSolo ? VoiceMode::Legato : VoiceMode::Poly));
        setVoiceLimit(m == kDual ? 4u : (m == kPoly ? 8u : 1u));
    } else if (index >= iA1_ && index <= iR1_) {
        for (Board& b : boards_) b.env1.setAdsr(target(iA1_), target(iD1_), target(iS1_), target(iR1_));
    } else if (index >= iA2_ && index <= iR2_) {
        for (Board& b : boards_) b.env2.setAdsr(target(iA2_), target(iD2_), target(iS2_), target(iR2_));
    }
}

void JoveEngine::onControl() {
    offset_ = 0;
    static constexpr LfoShape kShapes[5] = {LfoShape::Triangle, LfoShape::SawDown, LfoShape::Square, LfoShape::SampleHold,
                                            LfoShape::SmoothRandom};
    lfoValue_ = lfo_.tick(p(iLfoRate_), tickSeconds(), kShapes[pi(iLfoWave_)], p(iLfoDelay_));
    const float noise = p(iNoise_), drive = p(iDrive_);
    g1_.to(p(iLevel1_) * kWaveGain[pi(iWave1_) == 3 ? static_cast<int>(kPulse) : pi(iWave1_)]);
    g2_.to(p(iLevel2_) * kWaveGain[pi(iWave2_)]);
    gNoise_.to(0.85f * noise * noise);
    push_.to(0.75f + 3.0f * drive * drive + 0.6f * drive);
    volume_.to(kOutput * p(iVolume_) * (1.0f - 0.45f * drive));
}

void JoveEngine::Vco::to(float hz, float invSr, bool snap) {
    PhaseInc f;
    f.setHz(hz, invSr);
    if (snap) inc = f.inc;
    dInc = static_cast<std::int32_t>(f.inc - inc) / static_cast<std::int32_t>(kSteps);
    rinc = f.rinc;
    if (dInc != 0) rinc = 2.0f / (static_cast<float>(inc) + static_cast<float>(f.inc));
}

void JoveEngine::voiceStart(unsigned v, int note, float velocity, bool legato) {
    const unsigned count = stack();
    if (held_ == 0 && target(iLfoDelay_) > 0.0f) lfo_.startFade();
    held_ |= 1u << v;
    for (unsigned k = 0; k < count; ++k) {
        const unsigned index = v * count + k;
        Board& b = boards_[index];
        for (auto& o : owned_) o = static_cast<std::uint8_t>(o & ~(1u << index)); // a mode change may leave it elsewhere
        owned_[v] = static_cast<std::uint8_t>(owned_[v] | (1u << index));
        b.target = static_cast<float>(note);
        if (!b.sounding || target(iGlide_) <= 0.001f) b.note = b.target;
        if (count == 1) {
            b.place = 0.0f;
            b.pan = kPan[index];
        } else {
            // Spread the stack evenly in pitch; neighbours in pitch sit on opposite sides.
            b.place = 2.0f * static_cast<float>(k) / static_cast<float>(count - 1u) - 1.0f;
            b.pan = (k & 1u) != 0 ? 1.0f - 0.12f * static_cast<float>(k / 2u) : -1.0f + 0.12f * static_cast<float>(k / 2u);
        }
        if (legato && b.sounding) continue;
        b.velocity = velocity;
        b.share = count == 8 ? 0.42f : (count == 2 ? 0.75f : 1.0f);
        if (!b.sounding) { // stolen boards keep their state: no click
            b.filter.reset();
            b.hpf.reset();
            b.osc1.line.reset();
            b.osc2.line.reset();
            for (float& x : b.xmod) x = 0.0f;
            b.amp.snap(0.0f);
            b.level = b.share;
            b.sounding = true;
            b.fresh = true;
        }
        if (pi(iLfoSync_) == 1) {
            b.lfo.retrigger();
            b.lfo.startFade();
        }
        b.env1.noteOn();
        b.env2.noteOn();
    }
}

void JoveEngine::voiceRelease(unsigned v) {
    held_ &= ~(1u << v);
    for (unsigned i = 0; i < kVoices; ++i)
        if (owned_[v] & (1u << i)) {
            boards_[i].env1.noteOff();
            boards_[i].env2.noteOff();
        }
}

void JoveEngine::voiceKill(unsigned v) {
    held_ &= ~(1u << v);
    for (unsigned i = 0; i < kVoices; ++i)
        if (owned_[v] & (1u << i)) {
            Board& b = boards_[i];
            b.sounding = false;
            b.env1.reset();
            b.env2.reset();
            b.amp.snap(0.0f);
        }
    owned_[v] = 0;
}

void JoveEngine::voiceControl(unsigned v) {
    for (unsigned i = 0; i < kVoices; ++i)
        if (owned_[v] & (1u << i)) {
            controlBoard(i);
            if (!boards_[i].sounding) owned_[v] = static_cast<std::uint8_t>(owned_[v] & ~(1u << i));
        }
}

void JoveEngine::controlBoard(unsigned index) {
    Board& b = boards_[index];
    const float env1 = b.env1.next(), env2 = b.env2.next();
    if (!b.env2.active()) {
        if (b.amp.value <= 0.0f) { b.sounding = false; return; }
        b.amp.to(-1.0e-9f, kInvSteps); // one more interval down to silence, then stop
        return;
    }
    const float sens = p(iVelocity_);
    b.level += (b.share - b.level) * 0.05f;
    b.amp.to(b.level * env2 * (1.0f - sens + sens * b.velocity), kInvSteps);

    static constexpr LfoShape kShapes[5] = {LfoShape::Triangle, LfoShape::SawDown, LfoShape::Square, LfoShape::SampleHold,
                                            LfoShape::SmoothRandom};
    const float own = b.lfo.tick(p(iLfoRate_), tickSeconds(), kShapes[pi(iLfoWave_)], p(iLfoDelay_));
    const float lfo = pi(iLfoSync_) == 1 ? own : lfoValue_;

    // Pitch: glide, bend, vibrato, unison detune and the tuning errors.
    const float glide = p(iGlide_);
    b.note += (b.target - b.note) * (glide > 0.001f ? clampf(4.0f * tickSeconds() / glide, 0.0f, 1.0f) : 1.0f);
    static constexpr float kOctave[4] = {-12.0f, 0.0f, 12.0f, 24.0f};
    const float drift = p(iDrift_), wander = b.drift.tick(0.45f + 0.05f * static_cast<float>(index), tickSeconds(), LfoShape::SmoothRandom);
    const float detune = p(iDetune_);
    const float base = b.note + bend() + (0.05f * detune + 0.45f * detune * detune) * b.place;
    const float vib = p(iVibrato_), wheel = modWheel();
    const float shake = lfo * (4.0f * vib * vib + 0.5f * wheel * wheel + 0.2f * pressure());
    const int dest = pi(iLfoDest_);
    const float key1 = base + drift * (0.07f * kTune[index] + 0.06f * wander) + (dest != 2 ? shake : 0.0f);
    const float key2 = base + drift * (0.07f * kTune[7u - index] - 0.05f * wander) + (dest != 1 ? shake : 0.0f);
    const float semi = p(iSemi2_);
    const float sweep = p(iEnvPitch_);
    const float offset2 = static_cast<float>(static_cast<int>(semi + (semi < 0.0f ? -0.5f : 0.5f))) + 0.01f * p(iFine2_) +
                          48.0f * sweep * sweep * env1;
    b.osc1.to(noteToHz(key1 + kOctave[pi(iRange1_)]), invInner_, b.fresh);
    b.osc2.to(noteToHz(key2 + kOctave[pi(iRange2_)] + offset2), invInner_, b.fresh);
    b.fresh = false;

    // Cross-modulation. Exponential FM raises the average pitch; divide it out
    // (mean of 2^(depth * wave)), so the clang stays in tune with the key.
    const float x = p(iXmod_), a2 = 0.480453f * 16.0f * x * x * x * x; // (4 x^2 ln 2)^2
    const int w2 = pi(iWave2_);
    float mean;
    if (w2 == kSine) mean = 1.0f + 0.25f * a2 * (1.0f + a2 * (1.0f / 16.0f) * (1.0f + a2 * (1.0f / 36.0f)));
    else if (w2 == kPulse) mean = 1.0f + 0.5f * a2 * (1.0f + a2 * (1.0f / 12.0f) * (1.0f + a2 * (1.0f / 30.0f)));
    else mean = 1.0f + a2 * (1.0f / 6.0f) * (1.0f + a2 * (1.0f / 20.0f) * (1.0f + a2 * (1.0f / 42.0f)));
    b.xmodComp = 1.0f / mean;

    // Filter: envelope +-7 octaves, velocity, key, LFO, tolerance.
    const float oct = 7.0f * p(iEnvAmt_) * env1 + 3.0f * p(iVelVcf_) * (b.velocity - 0.75f) +
                      p(iKeyTrack_) * (b.note - 60.0f) * (1.0f / 12.0f) + 3.0f * p(iLfoVcf_) * lfo + drift * kVcf[index] +
                      1.5f * pressure() + wheel * wheel;
    b.filter.set(p(iCutoff_) * exp2Fast(oct), p(iReson_), invInner_, kInvSteps);
    b.hpf.setHz(p(iHpf_), invInner_);

    const float turn = 0.125f * b.pan * p(iSpread_);
    b.gainL = sinTurnsBipolar(0.125f - turn);
    b.gainR = sinTurnsBipolar(0.125f + turn);

    // Pulse width. The two VCOs move in opposite directions: wider and livelier.
    const float mod = 0.45f * p(iPwm_) * (pi(iPwmSrc_) == 0 ? lfo : env1), pw = p(iPw_);
    b.width1.to(pi(iWave1_) == 3 ? 0.5f : clampf(pw + mod, 0.05f, 0.95f), b.osc1.inc);
    b.width2.to(clampf(pw - mod, 0.05f, 0.95f), b.osc2.inc);
}

void JoveEngine::Width::to(float w, std::uint32_t oscInc) {
    // The edge must never move faster than the ramp it is compared with.
    const std::int32_t limit = static_cast<std::int32_t>(oscInc >> 1u);
    const std::int32_t step = static_cast<std::int32_t>(pulseWidth(w) - value) / static_cast<std::int32_t>(kSteps);
    inc = step > limit ? limit : (step < -limit ? -limit : step);
}

// VCO 1: free-running, optionally frequency-modulated per sample. Records its
// resets for the synced VCO 2.
template <int kWave, bool kFm>
void JoveEngine::renderMaster(Board& b, float* out, unsigned n, SyncList& sync) const {
    Vco& o = b.osc1;
    std::uint32_t phase = o.phase, inc = o.inc, width = b.width1.value;
    const std::uint32_t dInc = static_cast<std::uint32_t>(o.dInc), dWidth = static_cast<std::uint32_t>(b.width1.inc);
    const float x = p(iXmod_), depth = (4.0f / 8.0f) * x * x;
    float w = static_cast<float>(width) * (1.0f / 2147483648.0f); // the width as a level
    const float dw = static_cast<float>(b.width1.inc) * (1.0f / 2147483648.0f);
    float hz = static_cast<float>(inc) * b.xmodComp; // the increment as a float, for FM
    const float dHz = static_cast<float>(o.dInc) * b.xmodComp;
    const float* mod = b.xmod + offset_;
    float rinc = o.rinc;
    o.line.begin(out);
    for (unsigned i = 0; i < n; ++i) {
        out[i + 3] = 0.0f;
        inc += dInc;
        width += dWidth;
        std::uint32_t step = inc;
        if (kFm) {
            hz += dHz;
            const float f = hz * exp2Of8(depth * mod[i]);
            step = f < 1.8e9f ? static_cast<std::uint32_t>(f) : 1800000000u;
        }
        phase += step;
        w += dw;
        out[i + 2] += wave<kWave>(phase, width, w);
        const bool reset = phase < step;
        const std::uint32_t late = phase - (kWave == kPulse ? width : 0x80000000u);
        const bool second = (kWave == kPulse && late < step - dWidth) || (kWave == kTri && late < step);
        if (!reset && !second) continue;
        if (kFm) rinc = 1.0f / static_cast<float>(step);
        const float slope = static_cast<float>(step) * (8.0f / 4294967296.0f); // triangle: +4 to -4 per cycle
        if (reset) {
            float t = static_cast<float>(phase) * rinc;
            if (t > 1.0f) t = 1.0f;
            if (kWave == kTri) addCorner(out + i, t, slope);
            else addStep(out + i, t, -2.0f);
            sync.at[sync.count] = static_cast<std::uint8_t>(i);
            sync.t[sync.count++] = t;
        }
        if (second) {
            float t = static_cast<float>(late) * rinc;
            if (t > 1.0f) t = 1.0f;
            if (kWave == kTri) addCorner(out + i, t, -slope);
            else addStep(out + i, t, 2.0f);
        }
    }
    o.phase = phase;
    o.inc = inc;
    b.width1.value = width;
    o.line.end(out, n);
}

// VCO 2: resets at the instants in `sync`. The jump the reset causes has the
// exact height and time, so even wide sync sweeps stay clean.
template <int kWave>
void JoveEngine::renderSlave(Board& b, float* out, unsigned n, const SyncList& sync) const {
    Vco& o = b.osc2;
    std::uint32_t phase = o.phase, inc = o.inc, width = b.width2.value;
    const std::uint32_t dInc = static_cast<std::uint32_t>(o.dInc), dWidth = static_cast<std::uint32_t>(b.width2.inc);
    const float rinc = o.rinc;
    float w = static_cast<float>(width) * (1.0f / 2147483648.0f); // the width as a level
    const float dw = static_cast<float>(b.width2.inc) * (1.0f / 2147483648.0f);
    unsigned next = 0;
    o.line.begin(out);
    for (unsigned i = 0; i < n; ++i) {
        out[i + 3] = 0.0f;
        inc += dInc;
        width += dWidth;
        phase += inc;
        w += dw;
        std::uint32_t ahead = 0;   // phase travelled after the reset, if any
        std::uint32_t span = inc;  // phase travelled before it
        float after = 0.0f;        // the same in samples
        const bool hit = next < sync.count && sync.at[next] == i;
        if (hit) {
            after = sync.t[next++];
            ahead = static_cast<std::uint32_t>(after * static_cast<float>(inc));
            phase -= ahead;
            span -= ahead;
        }
        // The oscillator's own edges, up to the reset.
        if (kWave != kSine) {
            const std::uint32_t late = phase - (kWave == kPulse ? width : 0x80000000u);
            const bool wrap = phase < span;
            const bool second = (kWave == kPulse && late < span - dWidth && span > dWidth) || (kWave == kTri && late < span);
            const auto slope = [inc] { return static_cast<float>(inc) * (8.0f / 4294967296.0f); };
            if (wrap) {
                const float t = clampf(after + static_cast<float>(phase) * rinc, 0.0f, 1.0f);
                if (kWave == kTri) addCorner(out + i, t, slope());
                else addStep(out + i, t, -2.0f);
            }
            if (second) {
                const float t = clampf(after + static_cast<float>(late) * rinc, 0.0f, 1.0f);
                if (kWave == kTri) addCorner(out + i, t, -slope());
                else addStep(out + i, t, 2.0f);
            }
        }
        if (hit) {
            addStep(out + i, after, wave<kWave>(0u, width, w) - wave<kWave>(phase, width, w));
            if (kWave == kTri && phase >= 0x80000000u) // it was falling and starts to rise
                addCorner(out + i, after, static_cast<float>(inc) * (8.0f / 4294967296.0f));
            phase = ahead;
        }
        out[i + 2] += wave<kWave>(phase, width, w);
    }
    o.phase = phase;
    o.inc = inc;
    b.width2.value = width;
    o.line.end(out, n);
}

void JoveEngine::renderBoard(Board& b, unsigned n) {
    float one[kSteps + 4], two[kSteps + 4];
    SyncList sync;
    const bool fm = p(iXmod_) > 1.0e-3f, synced = pi(iSync_) == 1;
    float g1 = g1_.at(offset_), g2 = g2_.at(offset_), push = push_.at(offset_);
    const bool use1 = synced || g1 > 0.0f || g1_.inc > 0.0f, use2 = fm || g2 > 0.0f || g2_.inc > 0.0f;
    if (use1) {
        switch (pi(iWave1_)) {
        case 0: fm ? renderMaster<kSaw, true>(b, one, n, sync) : renderMaster<kSaw, false>(b, one, n, sync); break;
        case 2: fm ? renderMaster<kTri, true>(b, one, n, sync) : renderMaster<kTri, false>(b, one, n, sync); break;
        default: fm ? renderMaster<kPulse, true>(b, one, n, sync) : renderMaster<kPulse, false>(b, one, n, sync); break;
        }
    }
    if (!synced) sync.count = 0;
    if (use2) {
        switch (pi(iWave2_)) {
        case kSaw: renderSlave<kSaw>(b, two, n, sync); break;
        case kPulse: renderSlave<kPulse>(b, two, n, sync); break;
        case kTri: renderSlave<kTri>(b, two, n, sync); break;
        default: renderSlave<kSine>(b, two, n, sync); break;
        }
        // VCO 2 reaches the FM input of VCO 1 exactly one control interval
        // later: the two may modulate each other, for any host block size.
        if (fm)
            for (unsigned i = 0; i < n; ++i) b.xmod[(offset_ + i) & (kSteps - 1u)] = two[i];
    }

    float x[kSteps];
    if (use1 && use2) {
        for (unsigned i = 0; i < n; ++i) x[i] = one[i] * (g1 += g1_.inc) + two[i] * (g2 += g2_.inc);
    } else if (use1 || use2) {
        const float* only = use1 ? one : two;
        float g = use1 ? g1 : g2;
        const float dg = use1 ? g1_.inc : g2_.inc;
        for (unsigned i = 0; i < n; ++i) x[i] = only[i] * (g += dg);
    } else {
        for (unsigned i = 0; i < n; ++i) x[i] = 0.0f;
    }
    if (gNoise_.value > 0.0f || gNoise_.inc > 0.0f) {
        float g = gNoise_.at(offset_);
        for (unsigned i = 0; i < n; ++i) x[i] += b.noise.next() * (g += gNoise_.inc);
    }

    OnePole hpf = b.hpf;
    LadderFilter filter = b.filter; // local copies: the loop runs from registers
    Ramp amp = b.amp;
    const float gl = b.gainL, gr = b.gainR, dPush = push_.inc;
    float* l = busL_ + offset_;
    float* r = busR_ + offset_;
    if (pi(iSlope_) == 0) {
        for (unsigned i = 0; i < n; ++i) {
            const float y = filter.process(hpf.hp(x[i]) * (push += dPush)) * amp.next();
            l[i] += y * gl;
            r[i] += y * gr;
        }
    } else {
        for (unsigned i = 0; i < n; ++i) {
            const float y = 0.8f * filter.process(hpf.hp(x[i]) * (push += dPush), LadderMode::Lp12) * amp.next();
            l[i] += y * gl;
            r[i] += y * gr;
        }
    }
    b.hpf = hpf;
    b.filter = filter;
    b.amp = amp;
}

void JoveEngine::voiceRender(unsigned v, float*, float*, unsigned n) {
    for (unsigned i = 0; i < kVoices; ++i)
        if (owned_[v] & (1u << i)) renderBoard(boards_[i], n * kOver);
}

void JoveEngine::onBus(float* l, float* r, unsigned n) {
    float* bl = busL_ + offset_;
    float* br = busR_ + offset_;
    decimL_.process(bl, l, n);
    decimR_.process(br, r, n);
    float g = volume_.at(offset_);
    const float dg = volume_.inc * static_cast<float>(kOver);
    for (unsigned i = 0; i < n; ++i) {
        g += dg;
        l[i] *= g;
        r[i] *= g;
    }
    for (unsigned i = 0; i < n * kOver; ++i) bl[i] = br[i] = 0.0f;
    offset_ += n * kOver;
}

} // namespace zero
