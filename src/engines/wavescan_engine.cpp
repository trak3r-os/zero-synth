#include "engines/wavescan_engine.h"

#include "dsp/fixed_point.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace zero {

using namespace dsp;

namespace {

constexpr unsigned kBlock = VaEngineBase::kTick;

inline std::uint32_t turns(float t) { // |t| < 2048, wraps for free
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(t * 1048576.0f)) << 12;
}
// 0 <= t <= 1. The conversion stays below 2^30: results near 2^31 send the Pi
// Zero's float unit to the kernel's emulation (thousands of cycles).
inline std::uint32_t phaseOf(float t) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(t * 1073741760.0f)) << 2;
}
inline std::uint32_t fixed16(float x) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(x * 65536.0f)); }

inline std::uint32_t scale16(std::uint32_t phase, std::uint32_t slope) { // phase * 16.16 slope, modulo a turn
    return static_cast<std::uint32_t>((static_cast<std::uint64_t>(phase) * slope) >> 16);
}

constexpr float kFromInt = 1.0f / 268435456.0f; // wave samples carry 28 fractional bits

// Linear read in two neighbouring frames `stride` apart, then a crossfade g
// (14 bits). `at` is the table position with 14 fractional bits.
inline std::int32_t readWave(const std::int16_t* frame, unsigned stride, std::uint32_t at, std::int32_t g) {
    const std::int16_t* w = frame + (at >> 14);
    const std::int32_t f = static_cast<std::int32_t>(at & 0x3FFFu);
    const std::int32_t a0 = w[0], a1 = w[1];
    w += stride;
    const std::int32_t b0 = w[0], b1 = w[1];
    const std::int32_t a = mulAdd16(a1 - a0, f, a0 * 16384), b = mulAdd16(b1 - b0, f, b0 * 16384);
    return mulAdd16((b - a) >> 14, g, a);
}

// The same for a single full-length cycle and a 32-bit phase.
inline std::int32_t readCycle(const std::int16_t* cycle, std::uint32_t phase) {
    static_assert(WaveTableBank::kLongest == 1024, "ten index bits");
    const std::int16_t* w = cycle + (phase >> 22);
    const std::int32_t a = w[0];
    return mulAdd16(w[1] - a, static_cast<std::int32_t>((phase >> 8) & 0x3FFFu), a * 16384);
}

constexpr float kDetune[5] = {0.0f, -0.56f, 0.60f, -1.0f, 0.95f};

} // namespace

WavescanEngine::WavescanEngine() : VaEngineBase("wavescan", "WAVESCAN", EngineCategory::Wavetable, kVoices) {
    info_.tagline = "24 moving wavetables";
    section("WAVE A");
    pTableA_ = addEnum(1, "TABLE A", WaveTableBank::names(), 1);
    pScan_ = add(2, "SCAN", 0.0f, 1.0f, 0.35f);
    pWarpMode_ = addEnum(3, "WARP TYPE", {"OFF", "BEND", "SYNC", "MIRROR", "SQUEEZE", "FM B>A", "CRUSH", "FOLD"}, 1);
    pWarp_ = add(4, "WARP", 0.0f, 1.0f, 0.0f);
    pOctave_ = addEnum(5, "OCTAVE", {"-2", "-1", "0", "+1", "+2"}, 2);
    pTune_ = add(6, "TUNE", -12.0f, 12.0f, 0.0f, "st");
    section("WAVE B");
    pTableB_ = addEnum(7, "TABLE B", WaveTableBank::names(), 4);
    pScanB_ = add(8, "B SCAN", -1.0f, 1.0f, 0.0f);
    pSemiB_ = add(9, "B SEMI", -24.0f, 24.0f, 0.0f, "st");
    pFineB_ = add(10, "B FINE", -50.0f, 50.0f, 7.0f, "ct");
    pMix_ = add(11, "A/B MIX", 0.0f, 1.0f, 0.4f);
    pWarpB_ = addEnum(12, "B WARP", {"OFF", "ON"}, 1);
    pSub_ = add(13, "SUB", 0.0f, 1.0f, 0.0f);
    pNoise_ = add(14, "NOISE", 0.0f, 1.0f, 0.0f);
    section("VOICE");
    pUnison_ = addEnum(15, "UNISON", {"1", "3", "5"}, 1);
    pDetune_ = add(16, "DETUNE", 0.0f, 1.0f, 0.35f);
    pSpread_ = add(17, "SPREAD", 0.0f, 1.0f, 0.7f);
    pVoice_ = addEnum(18, "VOICES", {"POLY", "MONO", "LEGATO"}, 0);
    pGlide_ = addExp(19, "GLIDE", 0.001f, 3.0f, 0.001f, "s");
    pWheel_ = addEnum(20, "WHEEL", {"VIBRATO", "SCAN", "WARP", "CUTOFF"}, 0);
    pVolume_ = add(25, "VOLUME", 0.0f, 1.0f, 0.85f);
    section("MOTION");
    pMove_ = add(26, "MOVE", 0.0f, 1.0f, 0.3f);
    pLfoRate_ = addExp(27, "LFO RATE", 0.02f, 40.0f, 0.35f, "Hz");
    pLfoShape_ = addEnum(28, "LFO SHAPE", {"SINE", "TRI", "SAW UP", "SAW DN", "SQUARE", "S+H", "RANDOM"}, 1);
    pLfoTrig_ = addEnum(29, "LFO TRIG", {"FREE", "NOTE"}, 0);
    pLfoWarp_ = add(30, "LFO>WARP", -1.0f, 1.0f, 0.0f);
    pLfoCut_ = add(31, "LFO>CUT", -1.0f, 1.0f, 0.0f);
    pLfoPitch_ = add(32, "LFO>PITCH", -1.0f, 1.0f, 0.0f);
    section("WAVE ENV");
    pWAttack_ = addExp(33, "W ATTACK", 0.0005f, 10.0f, 0.001f, "s");
    pWDecay_ = addExp(34, "W DECAY", 0.005f, 20.0f, 1.2f, "s");
    pWSustain_ = add(35, "W SUSTAIN", 0.0f, 1.0f, 0.2f);
    pWScan_ = add(36, "W>SCAN", -1.0f, 1.0f, 0.3f);
    pWWarp_ = add(37, "W>WARP", -1.0f, 1.0f, 0.0f);
    pWPitch_ = add(38, "W>PITCH", -1.0f, 1.0f, 0.0f);
    section("FILTER");
    pType_ = addEnum(39, "TYPE", VoiceFilter::typeNames(), 4);
    pCutoff_ = addExp(40, "CUTOFF", 20.0f, 20000.0f, 3000.0f, "Hz");
    pReso_ = add(41, "RESO", 0.0f, 1.0f, 0.2f);
    pDrive_ = add(42, "DRIVE", 0.0f, 1.0f, 0.1f);
    pKeyTrack_ = add(43, "KEY TRACK", 0.0f, 1.0f, 0.4f);
    pEnvCut_ = add(44, "ENV>CUT", -1.0f, 1.0f, 0.25f);
    pVelCut_ = add(45, "VEL>CUT", 0.0f, 1.0f, 0.4f);
    section("FILTER ENV");
    pFAttack_ = addExp(46, "F ATTACK", 0.0005f, 10.0f, 0.004f, "s");
    pFDecay_ = addExp(47, "F DECAY", 0.005f, 20.0f, 0.9f, "s");
    pFSustain_ = add(48, "F SUSTAIN", 0.0f, 1.0f, 0.4f);
    pFRelease_ = addExp(49, "F RELEASE", 0.005f, 20.0f, 0.5f, "s");
    section("AMP ENV");
    pAAttack_ = addExp(50, "ATTACK", 0.0005f, 10.0f, 0.006f, "s");
    pADecay_ = addExp(51, "DECAY", 0.005f, 20.0f, 1.0f, "s");
    pASustain_ = add(52, "SUSTAIN", 0.0f, 1.0f, 0.75f);
    pARelease_ = addExp(53, "RELEASE", 0.005f, 20.0f, 0.45f, "s");
    pVelo_ = add(54, "VELOCITY", 0.0f, 1.0f, 0.5f);

    aliasMacro(21, "SCAN", 2);
    aliasMacro(22, "WARP", 4);
    aliasMacro(23, "CUTOFF", 40);
    aliasMacro(24, "MOVE", 26);
}

bool WavescanEngine::onInitialize() {
    bank_ = &WaveTableBank::instance();
    std::uint32_t seed = 31;
    for (Voice& v : voices_) {
        for (AnalogEnv* e : {&v.amp, &v.mod, &v.wave}) e->setSampleRate(sampleRate() / static_cast<float>(kTick));
        v.lfo.seed(seed);
        v.noise.seed(seed++);
    }
    lfo_.seed(5);
    return true;
}

void WavescanEngine::onReset() {
    lfo_.reset();
    counterLfo_.reset(0x60000000u);
    vibrato_.reset();
    playedBefore_ = false;
    panStep_ = 0;
    std::uint32_t seed = 31;
    for (Voice& v : voices_) v.noise.seed(seed++);
}

void WavescanEngine::onParameter(unsigned index) {
    if (index >= pAAttack_ && index <= pARelease_) {
        for (Voice& v : voices_) v.amp.setAdsr(target(pAAttack_), target(pADecay_), target(pASustain_), target(pARelease_));
    } else if (index >= pFAttack_ && index <= pFRelease_) {
        for (Voice& v : voices_) v.mod.setAdsr(target(pFAttack_), target(pFDecay_), target(pFSustain_), target(pFRelease_));
    } else if (index >= pWAttack_ && index <= pWSustain_) { // on release the wave stays where it is heading
        for (Voice& v : voices_) v.wave.setAdsr(target(pWAttack_), target(pWDecay_), target(pWSustain_), 10.0f);
    } else if (index == pVoice_) {
        const int kind = pi(pVoice_);
        setVoiceMode(kind == kPoly ? VoiceMode::Poly : kind == kMono ? VoiceMode::Mono : VoiceMode::Legato);
    } else {
        setup_.tableA = static_cast<std::uint8_t>(pi(pTableA_));
        setup_.tableB = static_cast<std::uint8_t>(pi(pTableB_));
        setup_.unison = static_cast<std::uint8_t>(1 + 2 * pi(pUnison_));
        setup_.warp = static_cast<Warp>(pi(pWarpMode_));
        setup_.warpB = pi(pWarpB_) == 1;
        setup_.filter = static_cast<VoiceFilter::Type>(pi(pType_));
        // Same CPU budget for every setup (60 % of a Pi Zero, measured): the
        // dearest ones, three waves through the stereo acid filter or crushed
        // through anything but the cheapest filter, give up one more voice.
        const bool dear = setup_.filter == VoiceFilter::Acid || (setup_.warp == kCrush && setup_.filter != VoiceFilter::Lp12);
        setVoiceLimit(setup_.unison == 5 ? 4u : setup_.unison == 3 ? (dear ? 5u : 6u) : kVoices);
    }
}

void WavescanEngine::onControl() {
    const float dt = tickSeconds(), rate = p(pLfoRate_);
    const LfoShape shape = static_cast<LfoShape>(pi(pLfoShape_));
    lfoValue_ = lfo_.tick(rate, dt, shape);
    counterValue_ = counterLfo_.tick(0.77f * rate, dt, LfoShape::Triangle); // osc B drifts against osc A
    vibratoValue_ = vibrato_.tick(5.3f, dt, LfoShape::Sine);
    const float glide = p(pGlide_);
    glideCoef_ = glide <= 0.0015f ? 1.0f : 1.0f - exp2Fast(-6.0f * dt / glide);
    setOutputGain(p(pVolume_) * p(pVolume_) * 1.6f);
}

void WavescanEngine::adopt(Voice& v, bool fresh) {
    v.setup = setup_;
    v.filter.reset(setup_.filter);
    v.snap = true;
    for (Osc* o : {&v.a, &v.b})
        for (std::int32_t& h : o->held) h = 0;
    if (!fresh) return;
    // The centre wave starts at its zero crossing for a tight attack; the
    // unison waves start anywhere, or they would all peak together.
    v.a.phase[0] = v.b.phase[0] = v.subPhase = 0;
    for (unsigned u = 1; u < kUnison; ++u) { v.a.phase[u] = v.noise.nextU32(); v.b.phase[u] = v.noise.nextU32(); }
}

void WavescanEngine::voiceStart(unsigned i, int note, float velocity, bool legato) {
    Voice& v = voices_[i];
    const bool fresh = !v.on;
    const int kind = pi(pVoice_);
    v.note = static_cast<float>(note);
    v.glides = playedBefore_ && (legato || kind != kLegato); // LEGATO only slides between tied notes
    if (!v.glides) v.pitch = v.note;
    else if (fresh) v.pitch = lastPitch_;
    playedBefore_ = true;
    lastPitch_ = v.note;
    v.held = true;
    v.ending = false;
    if (legato && !fresh) return;
    v.velocity = velocity;
    if (fresh) {
        static constexpr float kSeats[6] = {-0.3f, 0.3f, -0.6f, 0.6f, 0.1f, -0.1f}; // places in the stereo field, in turn
        v.pan = kind == kPoly ? kSeats[panStep_++ % 6] : 0.0f;
        v.duck = 1.0f;
        v.ampL.snap(0.0f);
        v.ampR.snap(0.0f);
        v.amp.reset();
        v.mod.reset();
        v.wave.reset();
        adopt(v, true);
    }
    v.on = true;
    v.amp.noteOn();
    v.mod.noteOn();
    v.wave.noteOn();
    if (pi(pLfoTrig_) == 1) v.lfo.retrigger();
}

void WavescanEngine::voiceRelease(unsigned i) {
    Voice& v = voices_[i];
    v.held = false;
    v.amp.noteOff();
    v.mod.noteOff();
}

void WavescanEngine::voiceKill(unsigned i) {
    Voice& v = voices_[i];
    v.on = v.held = v.ending = false;
    v.amp.reset();
    v.mod.reset();
    v.wave.reset();
    v.ampL.snap(0.0f);
    v.ampR.snap(0.0f);
}

// Phase warp: BEND and SQUEEZE are the same two-segment map with different
// corners; the corners ramp, so sweeps are free of zipper noise.
void WavescanEngine::setWarp(Voice& v, float amount) {
    WarpState& w = v.warp;
    // At zero these warps are the straight line: skip their cost once the ramps
    // of the previous tick have arrived there.
    const bool zero = amount <= 0.0f && (v.setup.warp == kBend || v.setup.warp == kSqueeze || v.setup.warp == kFm);
    w.idle = zero && (v.snap || w.amount <= 0.0f);
    w.amount = amount;
    const auto corners = [&](float knee, float up, std::uint32_t middle, float down) {
        w.knee.to(phaseOf(knee), v.snap);
        w.up.to(fixed16(up), v.snap);
        w.middle = middle;
        w.down.to(fixed16(down), v.snap);
    };
    switch (v.setup.warp) {
    case kBend: {
        const float knee = 0.5f - 0.465f * amount;
        corners(knee, 0.5f / knee, 0x80000000u, 0.5f / (1.0f - knee));
        break;
    }
    case kMirror: w.knee.to(phaseOf(1.0f - 0.5f * amount), v.snap); break; // the turning point
    case kSqueeze: {
        const float up = exp2Fast(3.5f * amount);
        corners(1.0f / up, up, 0u, 0.0f);
        break;
    }
    case kSync: w.ratio.to(fixed16(exp2Fast(3.0f * amount)), v.snap); break;
    case kFm: w.depth.to(fixed16(0.25f * (0.55f * amount * amount + 0.05f * amount)), v.snap); break;
    case kCrush: {
        const float steps = exp2Fast(7.0f - 5.6f * amount);
        w.steps = fixed16(steps);
        w.stepSize = phaseOf(1.0f / steps);
        break;
    }
    case kFold: if (v.snap) v.foldGain.snap(0.16f + 0.95f * amount); else v.foldGain.to(0.16f + 0.95f * amount, kInvTick); break;
    case kOff: break;
    }
}

void WavescanEngine::setOsc(Voice& v, Osc& o, unsigned table, float hz, float scan, float shimmer, float stretch, float level) {
    // The brightest version whose harmonics fold back no lower than ~15 kHz.
    unsigned mip = 0;
    const float limit = 0.65f * sampleRate();
    while (mip + 1 < WaveTableBank::kMips && static_cast<float>(WaveTableBank::harmonics(mip)) * hz * stretch > limit) ++mip;
    o.mip = mip;
    o.wave = bank_->data(table, mip);
    // The render loop walks the table with 14 fractional bits; rounding the
    // phase to that grid here (0.1 cent) keeps it exact however a tick is split.
    const std::uint32_t grid = ~(((WaveTableBank::kLongest / WaveTableBank::size(mip)) << 8) - 1u);
    const float detune = p(pDetune_);
    const float semis = 0.55f * detune * detune + 0.05f * detune; // of the outer pair
    const bool retune = v.snap || hz != o.hz || detune != o.detune;
    o.hz = hz;
    o.detune = detune;
    for (unsigned u = 0; u < v.setup.unison; ++u) {
        if (retune) o.exactInc[u] = hzToInc(u == 0 ? hz : hz * semisToRatio(semis * kDetune[u]), invSampleRate());
        o.inc[u] = o.exactInc[u] & grid;
        o.phase[u] &= grid;
        const float at = clampf(scan + shimmer * kDetune[u], 0.0f, 1.0f) * static_cast<float>(WaveTableBank::kFrames - 1);
        const std::int32_t pos = std::min(static_cast<std::int32_t>(at * 65536.0f),
                                          static_cast<std::int32_t>(((WaveTableBank::kFrames - 1) << 16) - 1));
        if (v.snap) o.pos[u] = pos;
        o.step[u] = (pos - o.pos[u]) / static_cast<std::int32_t>(kTick);
    }
    if (v.snap) o.level.snap(level);
    else o.level.to(level, kInvTick);
}

void WavescanEngine::voiceControl(unsigned i) {
    Voice& v = voices_[i];
    const float env = v.amp.next();
    const bool alive = v.amp.active();
    if (!alive && v.ending) { v.on = false; return; } // the last ramp already reached zero
    v.ending = !alive;
    if (!(v.setup == setup_)) {
        if (v.duck <= 0.0f) adopt(v, false);
        else v.duck -= 0.125f;
    } else if (v.duck < 1.0f) {
        v.duck += 0.125f;
    }

    const float dt = tickSeconds();
    const float lfo = pi(pLfoTrig_) == 1 ? v.lfo.tick(p(pLfoRate_), dt, static_cast<LfoShape>(pi(pLfoShape_))) : lfoValue_;
    const float filterEnv = v.mod.next(), waveEnv = v.wave.next();
    const int wheel = pi(pWheel_);
    const auto cube = [](float x) { return 24.0f * x * x * x; }; // fine near zero, two octaves at the end

    v.pitch += (v.note - v.pitch) * (v.glides ? glideCoef_ : 1.0f);
    const float pitch = v.pitch + 12.0f * static_cast<float>(pi(pOctave_) - 2) + p(pTune_) + bend() +
                        cube(p(pWPitch_)) * waveEnv + cube(p(pLfoPitch_)) * lfo +
                        (wheel == 0 ? 0.6f * modWheel() * vibratoValue_ : 0.0f);
    const float hz = noteToHz(pitch);
    const float hzB = noteToHz(pitch + std::floor(target(pSemiB_) + 0.5f) + 0.01f * p(pFineB_));

    // --- waves
    const float amount = clampf(p(pWarp_) + p(pWWarp_) * waveEnv + p(pLfoWarp_) * lfo + (wheel == 2 ? modWheel() : 0.0f), 0.0f, 1.0f);
    setWarp(v, amount);
    float stretch = 1.0f; // how much the warp speeds the table up at most
    switch (v.setup.warp) {
    case kBend: {
        const float root = std::sqrt(0.5f / (0.5f - 0.465f * amount)); // the slope of the fast half ...
        stretch = root * std::sqrt(root);                              // ... to the 3/4: a little air for a little alias
        break;
    }
    case kSync: stretch = exp2Fast(3.0f * amount); break;
    case kSqueeze: stretch = exp2Fast(3.5f * amount); break;
    case kFm: stretch = 1.0f + 3.0f * amount * amount; break;
    default: break;
    }
    const bool fm = v.setup.warp == kFm;
    const float move = p(pMove_);
    const float scan = p(pScan_) + p(pWScan_) * waveEnv + 0.25f * pressure() + (wheel == 1 ? modWheel() : 0.0f);
    const float mix = p(pMix_);
    // SQUEEZE leaves gaps in the wave: make up for half of what they cost.
    const float fill = v.setup.warp == kSqueeze ? 0.75f * exp2Fast(amount) : 0.75f;
    const float levelA = fill * std::min(1.0f, 2.0f - 2.0f * mix);
    const float levelB = (v.setup.warpB ? fill : 0.75f) * std::min(1.0f, 2.0f * mix);
    setOsc(v, v.a, v.setup.tableA, hz, scan + 0.5f * move * lfo, 0.05f * move, stretch, levelA);
    // As an FM source osc B gets fewer harmonics, or the sidebands turn to noise.
    setOsc(v, v.b, v.setup.tableB, hzB, scan + p(pScanB_) + 0.4f * move * counterValue_, -0.05f * move,
           fm ? 4.0f : (v.setup.warpB ? stretch : 1.0f), levelB);
    v.sub.setHz(0.5f * hz, invSampleRate());
    const auto aim = [&](Ramp& r, float target) { if (v.snap) r.snap(target); else r.to(target, kInvTick); };
    aim(v.subLevel, 0.75f * p(pSub_));
    aim(v.noiseLevel, 0.5f / 2147483648.0f * p(pNoise_) * p(pNoise_));

    // --- filter
    const float soft = 1.0f - v.velocity;
    const float octaves = 6.0f * p(pEnvCut_) * filterEnv + 3.0f * p(pLfoCut_) * lfo - 3.0f * p(pVelCut_) * soft +
                          p(pKeyTrack_) * (v.pitch - 60.0f) * (1.0f / 12.0f) + 1.2f * pressure() +
                          (wheel == 3 ? 5.0f * modWheel() : 0.0f);
    v.filter.set(clampf(p(pCutoff_) * exp2Fast(octaves), 18.0f, 20000.0f), p(pReso_), p(pDrive_), v.setup.unison > 1,
                 invSampleRate(), kInvTick);

    // --- amplifier
    const float a = 1.0f - p(pVelo_) * soft;
    const float amp = 0.43f * a * a * env * v.duck * (alive ? 1.0f : 0.0f);
    const float pan = v.pan * p(pSpread_);
    v.ampL.to(amp * (1.0f - pan), kInvTick);
    v.ampR.to(amp * (1.0f + pan), kInvTick);
    v.snap = false;
}

void WavescanEngine::trackWarp(WarpState& w, Warp warp, WarpTrack& t, unsigned n) {
    switch (warp) {
    case kBend: case kSqueeze:
        for (unsigned i = 0; i < n; ++i) { t.a[i] = w.knee.next(); t.b[i] = w.up.next(); t.c[i] = w.down.next(); }
        break;
    case kMirror: for (unsigned i = 0; i < n; ++i) t.a[i] = w.knee.next(); break;
    case kSync: for (unsigned i = 0; i < n; ++i) t.a[i] = w.ratio.next(); break;
    case kFm: for (unsigned i = 0; i < n; ++i) t.a[i] = w.depth.next(); break;
    case kOff: case kCrush: case kFold: break;
    }
}

// One wave, added to `out`. kCross: the scan passes a frame inside this tick,
// so the frame pointer has to follow the position sample by sample.
template <int W, bool kCross>
void WavescanEngine::renderWave(const WarpState& w, const WarpTrack& t, Osc& o, unsigned u, std::int32_t* out, unsigned n) {
    const unsigned size = WaveTableBank::size(o.mip), stride = size + 1;
    const unsigned shift = 8 + (o.mip < 5 ? o.mip : 5); // 32-bit phase -> table position
    const std::int16_t* const wave = o.wave;
    std::int32_t pos = o.pos[u];
    const std::int32_t step = o.step[u];
    const std::int16_t* const fixedFrame = wave + static_cast<unsigned>((pos + step) >> 16) * stride;
    const auto read = [&](std::uint32_t at) {
        const std::int16_t* frame = kCross ? wave + static_cast<unsigned>(pos >> 16) * stride : fixedFrame;
        return readWave(frame, stride, at, (pos >> 2) & 0x3FFF);
    };
    const std::int32_t* const end = out + n;
    std::uint32_t phase = o.phase[u];
    // Warps that make the wave jump run one sample late, so that a polyBLEP can
    // round the jump on both sides. `x`: how many samples ago it happened.
    std::int32_t held = o.held[u], fix = 0;
    const auto jump = [&](std::int32_t from, std::int32_t to, float x) {
        const float half = 0.5f * static_cast<float>(to - from);
        held += static_cast<std::int32_t>(half * x * x);
        fix = static_cast<std::int32_t>(half * (1.0f - x) * (1.0f - x));
    };
    if (W == kOff) {
        const std::uint32_t mask = (size << 14) - 1, inc = o.inc[u] >> shift;
        std::uint32_t at = phase >> shift;
        for (; out != end; ++out) {
            at = (at + inc) & mask;
            pos += step;
            *out += read(at);
        }
        phase = at << shift;
    } else if (W == kBend) {
        const std::uint32_t inc = o.inc[u], middle = w.middle;
        const std::uint32_t *knee = t.a, *up = t.b, *down = t.c;
        for (; out != end; ++out, ++knee, ++up, ++down) {
            phase += inc;
            pos += step;
            // Below the knee a rising line, above it the second one (its slope may be negative).
            const std::uint32_t q = phase < *knee ? scale16(phase, *up)
                : middle + static_cast<std::uint32_t>((static_cast<std::int64_t>(static_cast<std::int32_t>(*down)) * (phase - *knee)) >> 16);
            *out += read(q >> shift);
        }
    } else if (W == kSync || W == kMirror) {
        const std::uint32_t inc = o.inc[u];
        for (const std::uint32_t* a = t.a; out != end; ++out, ++a) {
            phase += inc;
            pos += step;
            // SYNC restarts a faster wave; MIRROR turns round at the knee.
            const std::uint32_t q = W == kSync ? scale16(phase, *a) : phase < *a ? phase : 2u * *a - phase;
            const std::int32_t now = read(q >> shift);
            fix = 0;
            if (phase < inc)
                jump(read((W == kSync ? *a << 16 : 2u * *a) >> shift), read(0u), static_cast<float>(phase) / static_cast<float>(inc));
            *out += held;
            held = now - fix;
        }
    } else if (W == kFm) {
        const std::uint32_t inc = o.inc[u];
        for (const std::uint32_t* bend = t.b; out != end; ++out, ++bend) {
            phase += inc;
            pos += step;
            *out += read((phase - *bend) >> shift); // minus: a saw pushes itself forwards instead of standing still
        }
    } else { // kCrush
        const std::uint32_t inc = o.inc[u], steps = w.steps, stepSize = w.stepSize;
        const std::uint32_t speed = static_cast<std::uint32_t>((static_cast<std::uint64_t>(inc) * steps) >> 32); // steps per sample, 0.16
        const bool fine = speed >= 0x10000u; // finer than the samples: nothing to hear
        const float late = 1.0f / static_cast<float>(std::max(speed, 1u));
        for (; out != end; ++out) {
            const std::uint64_t before = static_cast<std::uint64_t>(phase) * steps;
            phase += inc;
            pos += step;
            const std::uint64_t place = static_cast<std::uint64_t>(phase) * steps;
            const std::uint32_t k = static_cast<std::uint32_t>(place >> 48), was = static_cast<std::uint32_t>(before >> 48);
            const std::int32_t now = read((fine ? phase : k * stepSize) >> shift);
            fix = 0;
            if (k != was && !fine)
                jump(read((was * stepSize) >> shift), now, std::min(1.0f, static_cast<float>(static_cast<std::uint32_t>(place >> 32) & 0xFFFFu) * late));
            *out += held;
            held = now - fix;
        }
    }
    o.held[u] = held;
    o.phase[u] = phase;
    o.pos[u] = pos;
}

void WavescanEngine::renderWave(const Voice& v, const WarpTrack& t, Osc& o, unsigned u, bool warped, std::int32_t* out, unsigned n) {
    // Every sample of this call has to sit in the same frame pair.
    const std::int32_t first = (o.pos[u] + o.step[u]) >> 16, last = (o.pos[u] + static_cast<std::int32_t>(n) * o.step[u]) >> 16;
    const bool cross = first != last;
    const auto run = [&](auto warp) {
        constexpr int kW = decltype(warp)::value;
        if (cross) renderWave<kW, true>(v.warp, t, o, u, out, n);
        else renderWave<kW, false>(v.warp, t, o, u, out, n);
    };
    switch (warped && !v.warp.idle ? v.setup.warp : kOff) {
    case kBend: case kSqueeze: run(std::integral_constant<int, kBend>{}); break;
    case kSync: run(std::integral_constant<int, kSync>{}); break;
    case kMirror: run(std::integral_constant<int, kMirror>{}); break;
    case kFm: run(std::integral_constant<int, kFm>{}); break;
    case kCrush: run(std::integral_constant<int, kCrush>{}); break;
    case kOff: case kFold: run(std::integral_constant<int, kOff>{}); break;
    }
}

void WavescanEngine::renderOsc(const Voice& v, const WarpTrack& t, Osc& o, bool warped, std::int32_t* centre, float* l,
                               float* r, unsigned n) const {
    std::memset(centre, 0, n * sizeof(std::int32_t));
    renderWave(v, t, o, 0, warped, centre, n);
    if (v.setup.unison == 1) {
        for (unsigned i = 0; i < n; ++i) l[i] = static_cast<float>(centre[i]) * kFromInt;
        return;
    }
    // Waves 1 and 4 lean left, 2 and 3 right, by the same amount: two sums.
    std::int32_t left[kBlock] = {}, right[kBlock] = {};
    for (unsigned u = 1; u < v.setup.unison; ++u) renderWave(v, t, o, u, warped, (u == 1 || u == 4) ? left : right, n);
    const float power = v.setup.unison == 3 ? 0.62f : 0.48f, lean = 0.9f * target(pSpread_);
    const std::int32_t c = static_cast<std::int32_t>(16384.0f * power);
    const std::int32_t near = static_cast<std::int32_t>(16384.0f * power * (1.0f + lean));
    const std::int32_t far = static_cast<std::int32_t>(16384.0f * power * (1.0f - lean));
    for (unsigned i = 0; i < n; ++i) {
        const std::int32_t m = mulHigh(centre[i], c), a = left[i], b = right[i];
        l[i] = static_cast<float>(mulAddHigh(b, far, mulAddHigh(a, near, m))) * (4.0f * kFromInt);
        r[i] = static_cast<float>(mulAddHigh(b, near, mulAddHigh(a, far, m))) * (4.0f * kFromInt);
    }
}

void WavescanEngine::voiceRender(unsigned i, float* l, float* r, unsigned n) {
    Voice& v = voices_[i];
    const bool stereo = v.setup.unison > 1, fm = v.setup.warp == kFm;
    float al[kBlock], ar[kBlock], bl[kBlock], br[kBlock];
    std::int32_t centreA[kBlock], centreB[kBlock];
    // A silent oscillator only keeps its phase (unless it is the FM source).
    const bool playA = v.a.level.value > 1.0e-4f || v.a.level.inc > 0.0f;
    const bool playB = v.b.level.value > 1.0e-4f || v.b.level.inc > 0.0f || fm;
    const auto skip = [n, &v](Osc& o) {
        for (unsigned u = 0; u < v.setup.unison; ++u) {
            o.phase[u] += n * o.inc[u];
            o.pos[u] += static_cast<std::int32_t>(n) * o.step[u];
        }
        o.level.value += static_cast<float>(n) * o.level.inc;
    };
    WarpTrack track; // only read by the warps that fill it
    track.a[0] = track.b[0] = track.c[0] = 0;
    if (!v.warp.idle) trackWarp(v.warp, v.setup.warp, track, n);
    if (playB) renderOsc(v, track, v.b, v.setup.warpB && !fm, centreB, bl, br, n);
    if (fm && !v.warp.idle)
        for (unsigned s = 0; s < n; ++s)
            track.b[s] = static_cast<std::uint32_t>(mulHigh(centreB[s], static_cast<std::int32_t>(track.a[s]))) << 6;
    if (playA) renderOsc(v, track, v.a, true, centreA, al, ar, n);
    float x[kBlock] = {}, y[kBlock] = {};
    const auto add = [&](Osc& o, const float* pl, const float* pr) {
        for (unsigned s = 0; s < n; ++s) {
            const float g = o.level.next();
            x[s] += g * pl[s];
            if (stereo) y[s] += g * pr[s];
        }
    };
    if (playA) add(v.a, al, ar); else skip(v.a);
    if (playB) add(v.b, bl, br); else skip(v.b);
    if (v.setup.warp == kFold)
        for (unsigned s = 0; s < n; ++s) {
            const float g = v.foldGain.next();
            x[s] = 0.62f * kFromInt * static_cast<float>(readCycle(bank_->sine(), turns(x[s] * g)));
            if (stereo) y[s] = 0.62f * kFromInt * static_cast<float>(readCycle(bank_->sine(), turns(y[s] * g)));
        }
    // Sub (a warm sine an octave down) and noise.
    if (v.subLevel.value > 1.0e-4f || v.subLevel.inc > 0.0f) {
        for (unsigned s = 0; s < n; ++s) {
            const float q = v.subLevel.next() * kFromInt * static_cast<float>(readCycle(bank_->sub(), v.subPhase));
            v.subPhase += v.sub.inc;
            x[s] += q;
            if (stereo) y[s] += q;
        }
    } else {
        v.subLevel.value += static_cast<float>(n) * v.subLevel.inc;
        v.subPhase += n * v.sub.inc;
    }
    if (v.noiseLevel.value > 1.0e-14f || v.noiseLevel.inc > 0.0f)
        for (unsigned s = 0; s < n; ++s) {
            const float g = v.noiseLevel.next();
            const std::uint32_t white = v.noise.nextU32();
            x[s] += g * static_cast<float>(static_cast<std::int32_t>(white));
            if (stereo) y[s] += g * static_cast<float>(static_cast<std::int32_t>(white << 11)); // other bits: wide
        }
    v.filter.process(x, stereo ? y : nullptr, n);
    const float* right = stereo ? y : x;
    for (unsigned s = 0; s < n; ++s) {
        l[s] += x[s] * v.ampL.next();
        r[s] += right[s] * v.ampR.next();
    }
}

} // namespace zero
