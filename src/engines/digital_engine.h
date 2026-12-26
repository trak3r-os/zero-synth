// ZERO-OS — DIGITAL engine: singing formants and morphing wavetables.
// MODEL picks the source of a voice:
//   FORMANT    a glottal pulse (or a talk-box saw / pulse) with breath noise,
//              through four vowel formants. VOWEL morphs between five vowels
//              of the chosen set, TALK sweeps them on every note.
//   WAVETABLE  eight-frame wavetables with band-limited octave levels; VOWEL
//              scans the frames, RESON drives a wavefolder, VOC MIX sends the
//              result through the same vowel formants.
// Both share unison (up to 7 sources, each with its own drift), the output
// filter, envelope, LFO, glide and voice modes. 4 voices.
// Macros (stable IDs 21..24): VOWEL / STRIKE / DECAY / RESON. DECAY (id 23) is
// latched at the next note, never applied to a held one.
#pragma once

#include "dsp/table_synth.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace dig_param {
constexpr ParameterId kModel = 1; // enum: 0 formant, 1 wavetable
constexpr ParameterId kVolume = 2;
constexpr ParameterId kExcitation = 3; // source brightness, Hz
constexpr ParameterId kWaves = 4;      // wavetable bank
constexpr ParameterId kSource = 5;     // formant source: saw / voice / pulse
constexpr ParameterId kGlottis = 6;    // open (soft) .. pressed (bright)
constexpr ParameterId kBreath = 7;
constexpr ParameterId kTune = 8;       // semitones
constexpr ParameterId kVowels = 10;    // vowel set
constexpr ParameterId kFormant = 11;   // formant shift, semitones
constexpr ParameterId kTalk = 12;      // vowel sweep on each note, -1..1
constexpr ParameterId kTalkTime = 13;
constexpr ParameterId kVocMix = 14;    // wavetable through the formants
constexpr ParameterId kUnison = 15;
constexpr ParameterId kDetune = 16;
constexpr ParameterId kWidth = 17;
constexpr ParameterId kHuman = 18;     // per-source pitch drift
constexpr ParameterId kSub = 19;
constexpr ParameterId kMacroVowel = 21;  // formant vowel morph / wavetable morph
constexpr ParameterId kMacroStrike = 22; // excitation punch
constexpr ParameterId kMacroDecay = 23;  // amplitude decay
constexpr ParameterId kMacroReson = 24;  // formant Q / wavetable drive
constexpr ParameterId kCutoff = 30;
constexpr ParameterId kReso = 31;
constexpr ParameterId kFilterEnv = 32;
constexpr ParameterId kDrive = 33;
constexpr ParameterId kAttack = 40;
constexpr ParameterId kSustain = 41;
constexpr ParameterId kRelease = 42;
constexpr ParameterId kLfoRate = 50;
constexpr ParameterId kLfoVowel = 51;
constexpr ParameterId kVibrato = 52;
constexpr ParameterId kVibRate = 53;
constexpr ParameterId kGlide = 54;
constexpr ParameterId kMode = 55;      // enum: poly, mono, legato
} // namespace dig_param

class DigitalEngine final : public VaEngineBase {
public:
    DigitalEngine();

private:
    static constexpr unsigned kVoices = 4;
    static constexpr unsigned kUni = 7;
    static constexpr unsigned kFormants = 4;
    static constexpr unsigned kFrames = 8;
    static constexpr unsigned kBanks = 9;

    struct Formant { float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, g = 0.0f; };
    struct Voice {
        dsp::AnalogEnv env;
        std::uint32_t ph[kUni] = {};
        dsp::PhaseInc inc[kUni];
        float drift[kUni] = {}, driftTo[kUni] = {};
        std::uint32_t subPh = 0, vibPh = 0;
        float note = 60.0f, pitch = 60.0f, vel = 1.0f, decay = 0.3f;
        float strike = 0.0f;                 // decays from 1 after the attack
        float talk = 0.0f;                   // decays from 1 after the attack
        float vibFade = 0.0f;
        float vowel = 0.0f;                  // smoothed vowel position
        float nz = 0.0f;                     // last noise sample (high-passed breath)
        dsp::Ramp amp, breath, fold, level, sub;
        float morph = 0.0f;
        float fIc[2][kFormants][2] = {};
        dsp::SvfFilter bright[2];
        dsp::LadderFilter filter[2];
        bool stereo = false, filterOn = false, vocal = false, fresh = true;
        dsp::NoiseGen rng;
        Formant f[kFormants];
        dsp::LoopReader read[2];
    };

    // Per-tick values shared by all voices.
    struct Shared {
        unsigned uni = 1;
        float panL[kUni] = {}, panR[kUni] = {}, detune[kUni] = {};
        std::uint32_t openQ = 0x80000000u;   // glottal open quotient as a phase
        float openInv = 0.0f, glottisGain = 1.0f;
        unsigned bank = 0;
        float driveGain = 1.0f, driveMix = 0.0f, driveComp = 1.0f;
    };

    std::array<Voice, kVoices> v_;
    Shared s_;
    std::array<dsp::LoopTable, kBanks * kFrames> tables_;
    dsp::Lfo lfo_;
    float lfoValue_ = 0.0f;

    unsigned model_, volume_, excitation_, waves_, source_, glottis_, breath_, tune_, vowels_, formant_, talk_, talkTime_,
        vocMix_, unison_, detune_, width_, human_, sub_, vowel_, strike_, decay_, reson_, cutoff_, reso_, filterEnv_,
        drive_, attack_, sustain_, release_, lfoRate_, lfoVowel_, vibrato_, vibRate_, glide_, mode_;

    void buildTables();
    void setFormants(Voice& v, float vowel, float hz);
    void renderFormantSource(Voice& v, float* l, float* r, unsigned n);
    void renderWavetable(Voice& v, float* l, float* r, unsigned n);

    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override { v_[v].env.noteOff(); }
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return v_[v].env.active(); }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
};

} // namespace zero
