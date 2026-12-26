// ZERO-OS — SPECTRAL PAD engine: wide, slowly moving spectral pads.
// PADsynth-style (original implementation): every harmonic of a profile is a
// narrow band of noise instead of a line, so one loop sounds like many players.
// Fourteen profiles are rendered once at initialize(); patches only choose two
// of them, so changing a profile never computes anything on the audio thread.
// A voice reads both tables with two detuned readers per channel, crossfades
// them (MORPH, with its own envelope and LFO), tilts the spectrum (ROLLOFF),
// adds an octave shimmer and a sub, and ends in a multimode filter. 6 voices.
// Macros (stable IDs 21..24): MORPH / BRIGHT / SPREAD / RELEASE.
#pragma once

#include "dsp/table_synth.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace pad_param {
constexpr ParameterId kSeedA = 1;    // enum: 6 classic profiles
constexpr ParameterId kSeedB = 2;
constexpr ParameterId kRolloff = 3;  // spectral tilt 0 (bright) .. 1 (dark)
constexpr ParameterId kAttack = 4;   // s
constexpr ParameterId kDecay = 5;    // s
constexpr ParameterId kSustain = 6;
constexpr ParameterId kRelease = 7;  // s
constexpr ParameterId kVolume = 8;
constexpr ParameterId kDetune = 9;   // reader detune, cents 0..20
constexpr ParameterId kMacroMorph = 21;   // profile blend 0..1
constexpr ParameterId kMacroBright = 22;  // low-pass, 960 Hz .. 24 kHz
constexpr ParameterId kMacroSpread = 23;  // stereo width 0..1
constexpr ParameterId kMacroRelease = 24;
constexpr ParameterId kTableA = 30;  // enum: 0 = the classic PROFILE, else a newer table
constexpr ParameterId kTableB = 31;
constexpr ParameterId kShimmer = 32; // octave-up layer
constexpr ParameterId kSub = 33;     // sine one octave down
constexpr ParameterId kDrift = 34;   // slow pitch wander of each reader
constexpr ParameterId kFilterType = 40;
constexpr ParameterId kCutoff = 41;  // scales BRIGHT
constexpr ParameterId kReso = 42;
constexpr ParameterId kFilterEnv = 43;
constexpr ParameterId kKeyTrack = 44;
constexpr ParameterId kVelFilter = 45;
constexpr ParameterId kLfoRate = 50;
constexpr ParameterId kLfoMorph = 51;
constexpr ParameterId kLfoFilter = 52;
constexpr ParameterId kMorphEnv = 53;
constexpr ParameterId kMorphTime = 54;
constexpr ParameterId kVibrato = 55;
} // namespace pad_param

class PadsynthEngine final : public VaEngineBase {
public:
    PadsynthEngine();

private:
    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kClassics = 6;
    static constexpr unsigned kTables = 14;
    static constexpr unsigned kReaders = 4; // 0, 1 left; 2, 3 right

    // Straight-line segments at control rate; the output is an S-curve of the
    // level, which swells in and settles out without corners.
    struct Swell {
        enum class Stage : std::uint8_t { Idle, Attack, Decay, Release };
        Stage stage = Stage::Idle;
        float level = 0.0f;
        float shaped() const { return level * level * (3.0f - 2.0f * level); }
    };
    struct Voice {
        Swell env;
        std::uint32_t phase[kReaders] = {}, inc[kReaders] = {}, subPhase = 0, subInc = 0, vibPhase = 0;
        float drift[kReaders] = {}, driftTo[kReaders] = {};
        dsp::LoopReader read[2], shimmer[2]; // tables A and B
        bool useA = true, useB = true;
        dsp::Ramp gain, mixA, mixB, sub;
        float shim = 0.0f;
        float tilt[2] = {}, tiltCoef = 0.0f;
        dsp::Ramp tiltGain;
        dsp::SvfFilter svf[2];
        dsp::LadderFilter ladder[2];
        float note = 60.0f, vel = 1.0f, age = 0.0f;
        bool fresh = true;
        dsp::NoiseGen rng;
    };

    std::array<Voice, kVoices> v_;
    std::array<dsp::LoopTable, kTables> tables_;
    dsp::Lfo lfo_, wander_;
    float lfoValue_ = 0.0f, width_ = 0.7f;

    unsigned seedA_, seedB_, tableA_, tableB_, rolloff_, attack_, decay_, sustain_, release_, volume_, detune_, morph_,
        bright_, spread_, shimmer_, sub_, drift_, filterType_, cutoff_, reso_, filterEnv_, keyTrack_, velFilter_, lfoRate_,
        lfoMorph_, lfoFilter_, morphEnv_, morphTime_, vibrato_;

    void buildTables();
    const dsp::LoopTable& tableOf(unsigned which) const;

    bool onInitialize() override;
    void onReset() override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return v_[v].env.stage != Swell::Stage::Idle; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
};

} // namespace zero
