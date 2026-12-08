#include "engines/physical_engine.h"

#include <algorithm>
#include <cstring>

namespace zero {

namespace {
// The DSP output is Q20 (PX_ONE = 1<<20 per unit). One struck voice peaks
// around 2^19..2^20; six voices sum safely below 2^23, so this scale keeps a
// max chord under full scale with a single strike around 0.1..0.5.
constexpr float kOutScale = 1.0f / (1u << 21);
constexpr float kClip = 0.995f;
} // namespace

PhysicalEngine::PhysicalEngine() : voices_(PHYS_NVOICE) {
    info_.id = "physical";
    info_.name = "PHYSICAL";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors (DSP: Electrosmith DaisySP, MIT)";
    info_.license = "MIT (ZERO-OS adapter); DSP MIT (DaisySP)";
    info_.category = EngineCategory::Physical;
    info_.maxVoices = PHYS_NVOICE;
    info_.minSampleRate = 44100.0; // the vendored DSP is fixed at 44.1 kHz
    info_.maxSampleRate = 44100.0;

    params_.define({phys_param::kModel, "MODEL", ParameterType::Enumerated, 0.0f, 2.0f, 0.0f, "",
                    {"MODAL", "MEMB", "STRING"}});
    params_.define({phys_param::kStructure, "STRUCTURE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({phys_param::kBrightness, "BRIGHTNESS", ParameterType::Continuous, 0.0f, 1.0f, 0.6f, "", {}});
    params_.define({phys_param::kDecay, "DECAY", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({phys_param::kAccent, "STRIKE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({phys_param::kPosition, "POSITION", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({phys_param::kBow, "BOW", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, "", {}});
    params_.define({phys_param::kHarm, "HARM", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({phys_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, "", {}});
    params_.define({phys_param::kMacroBrightness, "BRIGHTNESS", ParameterType::Continuous, 0.0f, 1.0f, 0.6f, "", {}});
    params_.define({phys_param::kMacroDecay, "DECAY", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({phys_param::kMacroStructure, "STRUCTURE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({phys_param::kMacroAccent, "STRIKE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
}

PhysicalEngine::~PhysicalEngine() {
    if (inst_) phys_destroy(inst_);
}

ParameterId PhysicalEngine::canonicalOf(ParameterId id) {
    switch (id) {
    case phys_param::kMacroBrightness: return phys_param::kBrightness;
    case phys_param::kMacroDecay: return phys_param::kDecay;
    case phys_param::kMacroStructure: return phys_param::kStructure;
    case phys_param::kMacroAccent: return phys_param::kAccent;
    default: return id;
    }
}

bool PhysicalEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate != 44100.0) return false; // vendored DSP is 44.1 kHz only
    voices_.setMaxVoices(PHYS_NVOICE);
    if (inst_) phys_destroy(inst_); // initialize() may be called again (rate/block change)
    inst_ = phys_create();
    if (!inst_) return false;
    intBuf_.assign(maxBlockSize, 0);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    for (const auto& d : params_.descriptors()) applyParam(d.id);
    masterVolume_ = params_.getReal(phys_param::kVolume);
    return true;
}

void PhysicalEngine::reset() {
    voices_.allSoundOff();
    if (inst_) phys_panic(inst_);
}

void PhysicalEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (!inst_ || note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot < 0) return;
    phys_note_on(inst_, slot, note * 16,
                 static_cast<std::uint8_t>(std::clamp(velocity, 0.0f, 1.0f) * 127.0f));
}

void PhysicalEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    if (!inst_) return;
    int slot = voices_.noteOff(note);
    if (slot >= 0) {
        phys_set_bow(inst_, slot, voices_.sustain() ? 1 : 0);
        if (!voices_.sustain()) phys_note_off(inst_, slot);
    }
}

void PhysicalEngine::handleEvent(const MidiEvent& event) {
    switch (event.type) {
    case MidiEventType::NoteOn:
        if (event.data2 > 0) noteOn(event.data1, event.data2 / 127.0f, event.sampleOffset);
        else noteOff(event.data1, event.sampleOffset);
        break;
    case MidiEventType::NoteOff:
        noteOff(event.data1, event.sampleOffset);
        break;
    case MidiEventType::PitchBend:
        pitchBend_ = event.pitchBend;
        break;
    case MidiEventType::ControlChange:
        if (event.data1 == 64) {
            voices_.setSustain(event.data2 >= 64);
            // apply the pedal to every live voice
            for (unsigned int s = 0; s < voices_.maxVoices(); ++s)
                if (voices_.slot(s).active || voices_.slot(s).sustaining)
                    phys_set_bow(inst_, static_cast<int>(s), event.data2 >= 64 ? 1 : 0);
        } else if (event.data1 == 123 || event.data1 == 120) reset();
        else if (event.data1 >= 21 && event.data1 <= 24)
            setParameter(event.data1, event.data2 / 127.0f);
        break;
    default:
        break;
    }
}

void PhysicalEngine::applyParam(ParameterId id) {
    if (!inst_ || !params_.has(id)) return;
    const float n = params_.getNormalized(id);
    const int32_t q16 = static_cast<int32_t>(n * 65536.0f + 0.5f);
    switch (id) {
    case phys_param::kModel:
        phys_set_model(inst_, static_cast<int>(params_.getReal(id)));
        break;
    case phys_param::kStructure: phys_set_param(inst_, PHYS_P_STRUCTURE, q16); break;
    case phys_param::kBrightness: phys_set_param(inst_, PHYS_P_BRIGHTNESS, q16); break;
    case phys_param::kDecay:
        // UI: DECAY 1 = fast decay. The DSP's damping param is the Q of the
        // lowest mode (higher = longer ring), so invert the mapping.
        phys_set_param(inst_, PHYS_P_DECAY, 65536 - q16);
        break;
    case phys_param::kAccent: phys_set_param(inst_, PHYS_P_ACCENT, q16); break;
    case phys_param::kPosition: phys_set_param(inst_, PHYS_P_POS, q16); break;
    case phys_param::kBow: phys_set_param(inst_, PHYS_P_BOW, q16); break;
    case phys_param::kHarm: phys_set_param(inst_, PHYS_P_HARM, q16); break;
    default: break;
    }
}

void PhysicalEngine::setParameter(ParameterId id, float normalizedValue) {
    if (!params_.has(id)) return;
    params_.setNormalized(id, normalizedValue);
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical))
        params_.setNormalized(canonical, normalizedValue);
    applyParam(id);
    if (canonical != id) applyParam(canonical);
    if (canonical == phys_param::kVolume) masterVolume_ = params_.getReal(phys_param::kVolume);
}

float PhysicalEngine::getParameter(ParameterId id) const {
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical)) return params_.getNormalized(canonical);
    return params_.getNormalized(id);
}

void PhysicalEngine::process(float* left, float* right, unsigned int frames) {
    if (!inst_ || !left || !right) return;
    if (frames > intBuf_.size()) frames = static_cast<unsigned int>(intBuf_.size());
    std::memset(intBuf_.data(), 0, frames * sizeof(int32_t));
    const int32_t bend16 = (pitchBend_ * 2 * 16 + 8191) / 8192; // +-2 st in 1/16 st
    phys_render(inst_, intBuf_.data(), frames, bend16);
    for (unsigned int i = 0; i < frames; ++i) {
        float v = static_cast<float>(intBuf_[i]) * kOutScale * masterVolume_;
        if (v > kClip) v = kClip;
        else if (v < -kClip) v = -kClip;
        blockBuffer_[i] = v;
    }
    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += blockBuffer_[i];
        right[i] += blockBuffer_[i];
    }
}

unsigned int PhysicalEngine::activeVoiceCount() const {
    return inst_ ? phys_active_voices(inst_) : 0;
}

} // namespace zero
