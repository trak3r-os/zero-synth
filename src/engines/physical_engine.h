// ZERO-OS — PHYSICAL engine: struck, plucked, bowed and blown objects.
// Three resonators:
//   MODAL   a bar with 20 partials; STRUCTURE goes from compressed to widely
//           stretched partials, the fundamental always stays in tune
//   MEMB    a circular head with 16 modes, from ideal to centre-loaded (HARM)
//   STRING  a delay-loop string: STRUCTURE below 0.24 bends its bridge (it
//           buzzes), above 0.26 makes it stiff (stretched partials)
// The parameter laws of the first version, a port of DaisySP's resonator and
// string, are kept; the DSP is now float and original (dsp/modal_bank.h,
// dsp/string_loop.h).
// One exciter section serves all of them: classic strike, mallet with a
// contact time, noise pick, bow and breath, each driven by velocity. RELEASE
// is a damper: after note-off every partial gets a new, shorter decay (high
// ones shorter still). The sum goes through a resonant BODY. 6 voices.
// Macros (stable IDs 21..24): BRIGHTNESS / DECAY / STRUCTURE / STRIKE.
#pragma once

#include "dsp/modal_bank.h"
#include "dsp/pluck_noise.h"
#include "dsp/string_loop.h"
#include "engines/va_engine_base.h"

#include <array>

namespace zero {

namespace phys_param {
constexpr ParameterId kBase = 0x20000;
constexpr ParameterId kModel = kBase + 0;      // enum: 0 MODAL, 1 MEMB, 2 STRING
constexpr ParameterId kStructure = kBase + 1;  // 0..1
constexpr ParameterId kBrightness = kBase + 2; // 0..1
constexpr ParameterId kDecay = kBase + 3;      // 0..1 (damping, 1 = short)
constexpr ParameterId kAccent = kBase + 4;     // 0..1 (strike)
constexpr ParameterId kPosition = kBase + 5;   // 0..1 strike/pluck position
constexpr ParameterId kBow = kBase + 6;        // 0..1 sustained excitation while held
constexpr ParameterId kHarm = kBase + 7;       // 0..1 MEMB head blend
constexpr ParameterId kVolume = kBase + 8;     // 0..1
constexpr ParameterId kMacroBrightness = 21;   // alias of BRIGHTNESS
constexpr ParameterId kMacroDecay = 22;        // alias of DECAY
constexpr ParameterId kMacroStructure = 23;    // alias of STRUCTURE
constexpr ParameterId kMacroAccent = 24;       // alias of ACCENT
constexpr ParameterId kExciter = 30;  // enum: STRIKE, MALLET, PICK, BOW, BREATH
constexpr ParameterId kHardness = 31;
constexpr ParameterId kNoise = 32;    // noise in the attack
constexpr ParameterId kAttack = 33;   // of the sustained exciters
constexpr ParameterId kBend = 34;     // pitch drop after the strike, semitones
constexpr ParameterId kBendTime = 35;
constexpr ParameterId kRelease = 40;  // damper after note-off, s
constexpr ParameterId kTune = 41;
constexpr ParameterId kBody = 50;     // enum: OFF, BOX, GUITAR, SHELL, PLATE, TUBE
constexpr ParameterId kBodyAmount = 51;
constexpr ParameterId kBodySize = 52;
constexpr ParameterId kWidth = 53;
constexpr ParameterId kMotor = 60;    // rotating-vane tremolo
constexpr ParameterId kMotorRate = 61;
constexpr ParameterId kVibrato = 62;
} // namespace phys_param

class PhysicalEngine final : public VaEngineBase {
public:
    PhysicalEngine();

private:
    static constexpr unsigned kVoices = 6;
    static constexpr unsigned kBarModes = 20;
    static constexpr unsigned kHeadModes = 16;
    static constexpr unsigned kBodyModes = 12;

    struct Voice {
        dsp::ModalBank<kBarModes> bank;
        dsp::StringLoop string;
        float note = 60.0f, vel = 1.0f;
        std::uint32_t inc = 0, sawPh = 0;  // the note as a phase increment
        bool used = false, gate = false, fresh = true;
        unsigned age = 0;                  // control ticks since the strike
        float bend = 0.0f, vibFade = 0.0f;
        // Exciter
        float impulse = 0.0f;              // pending one-sample strike
        float pulsePh = 1.0f, pulseInc = 0.0f, pulseAmp = 0.0f; // mallet contact, raised cosine
        float noiseEnv = 0.0f, noiseFall = 0.0f;
        float bowEnv = 0.0f, lastSaw = 0.0f;
        dsp::Ramp bow;
        dsp::SvfFilter tone;
        float toneHz = 1000.0f, toneRes = 0.0f;
        bool exciting = false;
        // Release and level
        dsp::Ramp gain;
        float level = 0.0f, gather = 0.0f; // measured output level, for the bow and for ending the voice
        dsp::PluckNoise::Burst pluck;
        float norm = 1.0f;
        float pan[2] = {1.0f, 1.0f};
        dsp::NoiseGen rng;
    };

    std::array<Voice, kVoices> v_;
    dsp::ModalBank<kBodyModes> body_;
    dsp::PluckNoise pluckNoise_;
    dsp::Lfo motor_, vib_;
    float vibValue_ = 0.0f;
    dsp::Ramp motorL_, motorR_, dry_, wet_;
    unsigned tick_ = 0;
    int bodyType_ = -1;
    float bodySize_ = -1.0f;

    unsigned model_, structure_, brightness_, decay_, accent_, position_, bow_, harm_, volume_, exciter_, hardness_, noise_,
        attack_, bend_, bendTime_, release_, tune_, bodyP_, bodyAmount_, bodySizeP_, width_, motorP_, motorRate_, vibrato_;

    void setModes(Voice& v, float f, bool strike);
    void setString(Voice& v, float f, bool strike);
    float strikeTone(const Voice& v) const;
    void updateBody();
    bool renderExciter(Voice& v, float* x, unsigned n);

    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override { v_[v].gate = false; }
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned v) const override { return v_[v].used; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;
    void onBus(float* l, float* r, unsigned n) override;
};

} // namespace zero
