// ZERO-OS — MUTANT macro-oscillator: twenty digital sound sources behind the
// same three knobs (WAVE, TIMBRE, SHAPE, each 0..1).
//
// One MutantOsc is one voice's oscillator. control() runs once per control tick
// (16 samples) and sets ramps; render() produces up to 16 samples from those
// ramps only, so the result does not depend on how the tick is split. Each
// model keeps its own small state struct: only the active one is touched, which
// keeps the 16 KB data cache free. Nothing here allocates after prepare().
#pragma once

#include "dsp/fast_math.h"
#include "dsp/va_filter.h"
#include "dsp/va_osc.h"

#include <cstdint>
#include <string>
#include <vector>

namespace zero {

enum class MutantModel : std::uint8_t {
    Super,     // 7 waves:            saw>square>pulse | detune      | side level
    Analog,    // 2 VCOs, hard sync:  tri>saw>sqr>pulse| sync        | osc 2 interval
    Folder,    // sine wavefolder:    fold             | bias        | tri input > 2nd fold
    Fm,        // 2 operators:        ratio            | index       | feedback
    Harmonic,  // 24 partials:        centre           | width       | all>odd>octaves
    Formant,   // sung vowels:        A-E-I-O-U        | throat size | bandwidth
    Speech,    // talking words:      word             | speed       | child / whisper
    Chord,     // 4-note chords:      chord type       | wave        | voicing
    String,    // plucked string:     finger>pick>bow  | brightness  | stiffness
    Modal,     // struck bodies:      material         | brightness  | decay
    LoFi,      // chip sampler:       wave             | sample rate | bits
    Noise,     // particles:          density          | resonance   | 2nd resonator
    PhaseDist, // phase distortion:   saw>square>pulse | amount      | resonant wave
    Bass,      // shaped sine:        growl            | drive       | sub
    Swarm,     // 6 saw grains:       pitch scatter    | grain rate  | octave jumps
    Glitch,    // bit logic:          operator         | ratio       | bit mask
    Pulsar,    // wave packets:       cycles > masking | packet pitch| window
    Growl,     // FM through a mouth: vowel path       | FM depth    | bite
    Metal,     // square cluster:     spread           | ring        | noise
    Drum       // swept body:         sweep depth      | sweep time  | drive > noise
};

class MutantOsc {
public:
    static constexpr unsigned kModels = 20;
    static constexpr unsigned kBlock = 16;
    static const std::vector<std::string>& modelNames();

    struct Control {
        float hz = 220.0f;
        float wave = 0.0f, timbre = 0.0f, shape = 0.0f; // 0..1
        float aim = 0.0f;                               // where WAVE is heading: SPEECH picks its word by it
        float width = 0.5f;                             // stereo width of the stereo models
    };

    void prepare(float sampleRate, std::uint32_t seed); // allocates the string's delay line
    void setModel(MutantModel m);                       // starts the new model from silence
    MutantModel model() const { return model_; }
    // New note. From silence every phase and ramp starts fresh; otherwise the
    // sound continues and only the struck models receive new energy.
    void strike(float velocity, bool fromSilence);
    void control(const Control& c);
    // Writes (does not add) n <= 16 samples; returns true if r was written too.
    bool render(float* l, float* r, unsigned n);
    bool stereo() const {
        return model_ == MutantModel::Super || model_ == MutantModel::Chord || model_ == MutantModel::Swarm ||
               model_ == MutantModel::Noise;
    }
    // Models that cost more than about 5 % of the Pi Zero per voice.
    static bool heavy(MutantModel m) {
        return m == MutantModel::Super || m == MutantModel::Harmonic || m == MutantModel::Formant ||
               m == MutantModel::Chord || m == MutantModel::Modal || m == MutantModel::Noise ||
               m == MutantModel::Swarm || m == MutantModel::Growl;
    }
    // Loudness match between the models.
    float level() const;

private:
    void aim(dsp::Ramp& r, float target) {
        if (snap_) r.snap(target);
        else r.to(target, 1.0f / static_cast<float>(kBlock));
    }
    // Largest phase-modulation depth (turns) that keeps the sidebands of a
    // modulator at `hz` below ~0.4 fs.
    float indexLimit(float hz) const { return 0.40f * sr_ / (dsp::kTwoPi * (hz > 20.0f ? hz : 20.0f)); }

    void superControl(const Control&);     void superRender(float*, float*, unsigned);
    void analogControl(const Control&);    void analogRender(float*, unsigned);
    void folderControl(const Control&);    void folderRender(float*, unsigned);
    void fmControl(const Control&);        void fmRender(float*, unsigned);
    void harmonicControl(const Control&);  void harmonicRender(float*, unsigned);
    void formantControl(const Control&);   void formantRender(float*, unsigned);
    void speechControl(const Control&);    void speechRender(float*, unsigned);
    void chordControl(const Control&);     void chordRender(float*, float*, unsigned);
    void stringControl(const Control&);    void stringRender(float*, unsigned);
    void modalControl(const Control&);     void modalRender(float*, unsigned);
    void lofiControl(const Control&);      void lofiRender(float*, unsigned);
    void noiseControl(const Control&);     void noiseRender(float*, float*, unsigned);
    void phaseDistControl(const Control&); void phaseDistRender(float*, unsigned);
    void bassControl(const Control&);      void bassRender(float*, unsigned);
    void swarmControl(const Control&);     void swarmRender(float*, float*, unsigned);
    void glitchControl(const Control&);    void glitchRender(float*, unsigned);
    void pulsarControl(const Control&);    void pulsarRender(float*, unsigned);
    void growlControl(const Control&);     void growlRender(float*, unsigned);
    void metalControl(const Control&);     void metalRender(float*, unsigned);
    void drumControl(const Control&);      void drumRender(float*, unsigned);

    static constexpr unsigned kPartials = 24, kFormants = 3, kModes = 10, kGrains = 6;

    float sr_ = 44100.0f, invSr_ = 1.0f / 44100.0f;
    MutantModel model_ = MutantModel::Super;
    bool snap_ = true;        // next control() sets the ramps without sliding
    bool struck_ = false;     // a strike the model has not consumed yet
    bool clear_ = false;      // ... and it came from silence
    float vel_ = 1.0f;
    dsp::NoiseGen rng_;
    float dcX_ = 0.0f, dcY_ = 0.0f, dcR_ = 0.997f; // removes the offset of the asymmetric models

    struct SuperState { dsp::SuperSaw<7> saws; dsp::Ramp second; std::uint32_t width = 0x80000000u; } super_;

    struct AnalogState {
        std::uint32_t master = 0, slave = 0, other = 0, width = 0x80000000u;
        dsp::PhaseInc fm, fs, fo;
        dsp::Ramp tri, saw, sq, otherLevel;
        float held = 0.0f; // previous sample, waiting for its half of the BLEP
        bool sync = false;
    } analog_;

    struct FolderState { std::uint32_t phase = 0, inc = 0; dsp::Ramp tri, gain, bias, second; } folder_;

    struct FmState { std::uint32_t car = 0, mod = 0, cInc = 0, mInc = 0; dsp::Ramp index, feedback; float y1 = 0.0f, y2 = 0.0f; } fm_;

    struct HarmonicState {
        std::uint32_t phase = 0, inc = 0;
        dsp::Ramp amp[kPartials];
        unsigned top = 0; // number of partials worth computing
    } harmonic_;

    struct FormantState {
        std::uint32_t phase = 0, inc = 0;
        std::uint32_t harm[kFormants][2] = {};  // an even and an odd harmonic next to each formant
        dsp::Ramp amp[kFormants][2];
        dsp::Ramp window;                       // 0..7: log2 of the window power
    } formant_;

    struct SpeechState {
        std::uint32_t phase = 0;
        dsp::PhaseInc f;
        std::uint32_t width = 0x30000000u;
        dsp::SvfFilter tract[3];
        dsp::Ramp voiced, noise, gain[3];
        float time = 0.0f;                      // position in the word, in phonemes
        unsigned word = 0;
    } speech_;

    struct ChordState {
        std::uint32_t phase[4] = {};
        dsp::PhaseInc f[4];
        float semis[4] = {};                    // slewed chord intervals
        dsp::Ramp second;
        std::uint32_t width = 0x80000000u;
        float gl[4] = {}, gr[4] = {};
    } chord_;

    struct StringState {
        std::uint32_t pos = 0, mask = 0;
        dsp::Ramp delay, damp, loop, stiff, bow;
        float lp = 0.0f, x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
        dsp::NoiseGen pick, pickBack;           // the same noise twice: direct and reflected
        unsigned pickLeft = 0, backWait = 0, backLeft = 0;
        float pickLp = 0.0f, pickCoef = 1.0f, pickGain = 0.0f;
    } string_;
    std::vector<float> line_;

    struct ModalState {
        float s[kModes] = {}, q[kModes] = {}, c[kModes] = {}, d[kModes] = {};
        dsp::Ramp weight[kModes];
    } modal_;

    struct LofiState { std::uint32_t phase = 0, inc = 0, clock = 0, clockInc = 0; dsp::Ramp wave; float steps = 128.0f, invSteps = 1.0f / 128.0f, y = 0.0f; } lofi_;

    struct NoiseState {
        dsp::SvfFilter a, b;
        std::uint32_t density = 0;
        float ratio = 1.0f, target = 1.0f;
        dsp::Ramp white, dust, direct, gain;
    } noise_;

    struct PdState {
        std::uint32_t phase = 0, inc = 0;
        dsp::Ramp morph, reso, ratio;
        float knee = 0.5f, up = 1.0f, down = 1.0f, fast = 1.0f, burst = 1.0f;
    } pd_;

    struct BassState { std::uint32_t phase = 0, sub = 0, inc = 0; dsp::Ramp feedback, fold, bias, drive, comp, subLevel; float y1 = 0.0f, y2 = 0.0f; } bass_;

    struct SwarmState {
        std::uint32_t phase[kGrains] = {}, env[kGrains] = {}, envInc[kGrains] = {};
        dsp::PhaseInc f[kGrains];
        dsp::Ramp amp[kGrains];
        float offset[kGrains] = {}, pan[kGrains] = {};
        float width = 0.5f;
    } swarm_;

    struct GlitchState { std::uint32_t a = 0, b = 0, slow = 0, aInc = 0, bInc = 0, slowInc = 0, mask = 0; dsp::Ramp morph; float lp = 0.0f; } glitch_;

    struct PulsarState { std::uint32_t phase = 0, inc = 0; unsigned count = 0; dsp::Ramp ratio, invCycles, window, mask[4], gain; } pulsar_;

    struct GrowlState { std::uint32_t phase = 0, half = 0, inc = 0; dsp::SvfFilter a, b; dsp::Ramp depth, drive, bite, low, ga, gb; float y1 = 0.0f; } growl_;

    struct MetalState { std::uint32_t phase[6] = {}, inc[6] = {}; dsp::Ramp ring, noise; } metal_;

    struct DrumState { std::uint32_t phase = 0; dsp::Ramp freq, drive, noise, body; float sweep = 0.0f, burst = 0.0f, hp = 0.0f; } drum_;
};

} // namespace zero
