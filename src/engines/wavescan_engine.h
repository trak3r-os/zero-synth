// ZERO-OS — WAVESCAN: a wavetable synthesizer from the glassy eighties to
// modern bass music. Two wavetable oscillators (24 tables of 32 frames, see
// wavescan_tables.h) with 1, 3 or 5 unison waves each, seven ways to bend the
// phase, a sub and noise, a resonant filter with drive, three envelopes and an
// LFO pair that keeps the wave moving. Original code and tables.
#pragma once

#include "engines/va_engine_base.h"
#include "engines/voice_filter.h"
#include "engines/wavescan_tables.h"

#include <array>

namespace zero {

class WavescanEngine final : public VaEngineBase {
public:
    static constexpr unsigned kVoices = 8; // 6 or 5 with three unison waves, 4 with five: same CPU budget
    WavescanEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return voices_[v].on; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    enum Warp : std::uint8_t { kOff, kBend, kSync, kMirror, kSqueeze, kFm, kCrush, kFold };
    enum VoiceKind { kPoly, kMono, kLegato };
    static constexpr unsigned kUnison = 5;

    // Everything that cannot change inside a sounding note without a click:
    // a voice fades out, takes the new set and fades in again.
    struct Setup {
        std::uint8_t tableA = 0, tableB = 0, unison = 1;
        Warp warp = kOff;
        VoiceFilter::Type filter = VoiceFilter::Lp24;
        bool warpB = true;
        bool operator==(const Setup& o) const {
            return tableA == o.tableA && tableB == o.tableB && unison == o.unison && warp == o.warp &&
                   filter == o.filter && warpB == o.warpB;
        }
    };
    struct Osc {
        std::uint32_t phase[kUnison] = {}, inc[kUnison] = {}, exactInc[kUnison] = {};
        float hz = 0.0f, detune = 0.0f;                     // what the increments were computed for
        std::int32_t pos[kUnison] = {}, step[kUnison] = {}; // scan position in frames, 16.16
        std::int32_t held[kUnison] = {};                    // jumping warps: sample waiting for its BLEP
        const std::int16_t* wave = nullptr;
        unsigned mip = 0;
        dsp::Ramp level;
    };
    struct IntRamp { // like dsp::Ramp, modulo 2^32
        std::uint32_t value = 0, inc = 0;
        void to(std::uint32_t target, bool snap) {
            if (snap) value = target;
            inc = static_cast<std::uint32_t>(static_cast<std::int32_t>(target - value) / static_cast<std::int32_t>(kTick));
        }
        std::uint32_t next() { return value += inc; }
    };
    struct WarpState {
        float amount = 0.0f;
        bool idle = true;               // the map is a straight line
        IntRamp knee, up, down;         // two-segment map: corner phase, slopes in 16.16
        std::uint32_t middle = 0;       // value above the corner
        IntRamp ratio;                  // hard sync, 16.16 (MIRROR only uses the knee)
        IntRamp depth;                  // FM, 14 fractional bits
        std::uint32_t steps = 65536;    // CRUSH: 16.16 phase steps per period ...
        std::uint32_t stepSize = 0;     // ... and the size of one
    };
    struct Voice {
        bool on = false, held = false, ending = false, glides = false, snap = true;
        Setup setup;
        float note = 60.0f, pitch = 60.0f, velocity = 1.0f, pan = 0.0f, duck = 1.0f;
        dsp::AnalogEnv amp, mod, wave;
        dsp::Lfo lfo;
        Osc a, b;
        WarpState warp;
        std::uint32_t subPhase = 0;
        dsp::PhaseInc sub;
        dsp::NoiseGen noise;
        dsp::Ramp subLevel, noiseLevel, foldGain;
        VoiceFilter filter;
        dsp::Ramp ampL, ampR;
    };

    void adopt(Voice& v, bool fresh);
    void setWarp(Voice& v, float amount);
    void setOsc(Voice& v, Osc& o, unsigned table, float hz, float scan, float shimmer, float stretch, float level);
    // The warp ramps of one render call, sample by sample: worked out once and
    // read by every wave of the voice.
    struct WarpTrack { std::uint32_t a[kTick], b[kTick], c[kTick]; };
    static void trackWarp(WarpState& w, Warp warp, WarpTrack& t, unsigned n);
    template <int W, bool kCross>
    static void renderWave(const WarpState& w, const WarpTrack& t, Osc& o, unsigned u, std::int32_t* out, unsigned n);
    static void renderWave(const Voice& v, const WarpTrack& t, Osc& o, unsigned u, bool warped, std::int32_t* out, unsigned n);
    // The whole unison stack, panned. `centre` keeps the first wave (FM source).
    void renderOsc(const Voice& v, const WarpTrack& t, Osc& o, bool warped, std::int32_t* centre, float* l, float* r, unsigned n) const;

    std::array<Voice, kVoices> voices_;
    const WaveTableBank* bank_ = nullptr;
    Setup setup_;

    unsigned pTableA_, pScan_, pWarpMode_, pWarp_, pOctave_, pTune_;
    unsigned pTableB_, pScanB_, pSemiB_, pFineB_, pMix_, pWarpB_, pSub_, pNoise_;
    unsigned pUnison_, pDetune_, pSpread_, pVoice_, pGlide_, pWheel_, pVolume_;
    unsigned pMove_, pLfoRate_, pLfoShape_, pLfoTrig_, pLfoWarp_, pLfoCut_, pLfoPitch_;
    unsigned pWAttack_, pWDecay_, pWSustain_, pWScan_, pWWarp_, pWPitch_;
    unsigned pType_, pCutoff_, pReso_, pDrive_, pKeyTrack_, pEnvCut_, pVelCut_;
    unsigned pFAttack_, pFDecay_, pFSustain_, pFRelease_;
    unsigned pAAttack_, pADecay_, pASustain_, pARelease_, pVelo_;

    dsp::Lfo lfo_, counterLfo_, vibrato_;
    float lfoValue_ = 0.0f, counterValue_ = 0.0f, vibratoValue_ = 0.0f;
    float glideCoef_ = 1.0f, lastPitch_ = 60.0f;
    bool playedBefore_ = false;
    unsigned panStep_ = 0;
};

} // namespace zero
