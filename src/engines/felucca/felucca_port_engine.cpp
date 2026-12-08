#include "engines/felucca/felucca_port_engine.h"

#include "engines/felucca/felucca_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace zero {

namespace felucca_param {
// 1..8 mirror the upstream EDIT params E0..E7.
constexpr ParameterId kE0 = 1, kE1 = 2, kE2 = 3, kE3 = 4, kE4 = 5, kE5 = 6, kE6 = 7, kE7 = 8;
constexpr ParameterId kAtk = 9, kDec = 10, kSus = 11, kRel = 12;
constexpr ParameterId kFtype = 13; // analog filter type 0..2
constexpr ParameterId kVolume = 14;
// Macro targets (CC 21..24). ANALOG: CUT / RES / DRV / MIX.
// PHASE: DCW / FOLD / WAVE2 / DTN (phase distortion + second wave live).
constexpr ParameterId kMacro21 = 21, kMacro22 = 22, kMacro23 = 23, kMacro24 = 24;
} // namespace felucca_param

// Bridge track index for a ZERO-OS parameter id.
static int bridgeIndexFor(int engineIndex, ParameterId id) {
    using namespace felucca_param;
    if (id >= kE0 && id <= kE7) return FE_P_E0 + (id - kE0);
    switch (id) {
    case kAtk: return FE_P_ATK;
    case kDec: return FE_P_DEC;
    case kSus: return FE_P_SUS;
    case kRel: return FE_P_REL;
    case kFtype: return FE_P_FTYPE;
    default: return -1;
    }
}

// Macro id -> EDIT param id, per engine (CC 21..24 targets).
static ParameterId macroTarget(int engineIndex, ParameterId macroId) {
    using namespace felucca_param;
    switch (engineIndex) {
    case FE_ENGINE_PHASE:
        switch (macroId) {
        case 21: return kE2;  // DCW
        case 22: return kE7;  // FOLD
        case 23: return kE1;  // WAVE2
        default: return kE4;  // DTN
        }
    case FE_ENGINE_LOFI:
        switch (macroId) {
        case 21: return kE7;  // TONE
        case 22: return kE3;  // CRSH
        case 23: return kE4;  // SWP
        default: return kE5;  // VIB
        }
    case FE_ENGINE_TRIO:
        switch (macroId) {
        case 21: return kE5;  // CUT
        case 22: return kE6;  // RES
        case 23: return kE3;  // DTN
        default: return kE0;  // WAVE
        }
    case FE_ENGINE_NOISE:
        switch (macroId) {
        case 21: return kE2;  // FREQ
        case 22: return kE3;  // RES
        case 23: return kE1;  // COLR
        default: return kE6;  // DRFT
        }
    case FE_ENGINE_WHEEL:
        switch (macroId) {
        case 21: return kE0;  // REG
        case 22: return kE4;  // PERC
        case 23: return kE6;  // DRV
        default: return kE7;  // ROTR
        }
    default:                  // ANALOG
        switch (macroId) {
        case 21: return kE4;  // CUT
        case 22: return kE5;  // RES
        case 23: return kE6;  // DRV
        default: return kE2;  // MIX
        }
    }
}

// Macro labels per engine (CC 21..24), matching the targets above.
static const char* macroLabels(int engineIndex, int i) {
    static const char* kLabels[FE_ENGINE_COUNT][4] = {
        {"CUT", "RES", "DRV", "MIX"},    // ANALOG
        {"DCW", "FOLD", "WAVE2", "DTN"}, // PHASE
        {"TONE", "CRSH", "SWP", "VIB"},  // LOFI
        {"CUT", "RES", "DTN", "WAVE"},   // TRIO
        {"FREQ", "RES", "COLR", "DRFT"}, // NOISE
        {"REG", "PERC", "DRV", "ROTR"},  // WHEEL
    };
    return kLabels[engineIndex][i];
}

static EngineCategory categoryFor(int engineIndex) {
    switch (engineIndex) {
    case FE_ENGINE_LOFI:
    case FE_ENGINE_TRIO:
        return EngineCategory::Chiptune; // 8-bit chip voices
    case FE_ENGINE_NOISE:
    case FE_ENGINE_WHEEL:
        return EngineCategory::Other;    // pitched noise / drawbar organ
    default:
        return EngineCategory::VirtualAnalog;
    }
}

// EDIT param id -> macro id that aliases it (0 if none). Inverse of
// macroTarget; used to keep both sides of an alias at one canonical value.
static ParameterId macroForTarget(int engineIndex, ParameterId targetId) {
    for (ParameterId m = felucca_param::kMacro21; m <= felucca_param::kMacro24; ++m)
        if (macroTarget(engineIndex, m) == targetId) return m;
    return 0;
}

FeluccaPortEngine::FeluccaPortEngine(int engineIndex, const char* id, const char* displayName)
    : voices_(FE_NVOICE), engineIndex_(engineIndex) {
    info_.id = id;
    info_.name = displayName;
    info_.version = "0.1.0";
    info_.author = "Felucca-Engines (MIT) ported by ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = categoryFor(engineIndex);
    info_.maxVoices = FE_NVOICE;
    info_.minSampleRate = 44100.0; // the vendored tables are 44.1 kHz
    info_.maxSampleRate = 44100.0;

    for (int i = 0; i < 8; ++i) {
        const char* label = "";
        int16_t mn = 0, mx = 127, def = 0;
        fe_edit_desc(engineIndex, i, &label, &mn, &mx, &def);
        bool isEnum = fe_edit_is_enum(engineIndex, i) != 0;
        std::vector<std::string> names;
        if (isEnum) {
            // Upstream's name arrays are not 0-terminated; the value count is
            // the param's min..max range.
            const char* const* nn = fe_edit_names(engineIndex, i);
            if (nn)
                for (int v = mn; v <= mx && v - mn < 64; ++v) names.emplace_back(nn[v - mn]);
        }
        params_.define({static_cast<ParameterId>(felucca_param::kE0 + i), label,
                        isEnum ? ParameterType::Enumerated : ParameterType::Continuous,
                        static_cast<float>(mn), static_cast<float>(mx),
                        static_cast<float>(def), "", names});
    }
    params_.define({felucca_param::kAtk, "ATK", ParameterType::Continuous, 0.0f, 127.0f, 8.0f, ""});
    params_.define({felucca_param::kDec, "DEC", ParameterType::Continuous, 0.0f, 127.0f, 40.0f, ""});
    params_.define({felucca_param::kSus, "SUS", ParameterType::Continuous, 0.0f, 127.0f, 100.0f, ""});
    params_.define({felucca_param::kRel, "REL", ParameterType::Continuous, 0.0f, 127.0f, 40.0f, ""});
    params_.define({felucca_param::kFtype, "FTYPE", ParameterType::Enumerated, 0.0f, 2.0f, 0.0f, "",
                    {"LP", "BP", "HP"}});
    params_.define({felucca_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    // Macros: labels follow the engine's macro targets.
    for (int i = 0; i < 4; ++i) {
        ParameterId mid = static_cast<ParameterId>(21 + i);
        // Macro defaults mirror the aliased EDIT param's default so both ids
        // start at the same canonical value.
        float def = params_.getNormalized(macroTarget(engineIndex, mid));
        params_.define({mid, macroLabels(engineIndex, i), ParameterType::Continuous, 0.0f, 1.0f, def, ""});
    }
}

FeluccaPortEngine::~FeluccaPortEngine() {
    if (inst_) fe_destroy(inst_);
}

bool FeluccaPortEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate != 44100.0) return false; // vendored tables are 44.1 kHz only
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(FE_NVOICE);
    if (inst_) fe_destroy(inst_);
    inst_ = fe_create();
    if (!inst_) return false;
    fe_select_engine(inst_, engineIndex_);
    intBuf_.assign(maxBlockSize, 0);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    // Push descriptor defaults into the bridge.
    for (const auto& d : params_.descriptors()) applyParam(d.id);
    return true;
}

void FeluccaPortEngine::reset() {
    voices_.allSoundOff();
    if (inst_) fe_panic(inst_);
}

void FeluccaPortEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127 || !inst_) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot >= 0)
        fe_note_on(inst_, slot, static_cast<uint8_t>(note),
                   static_cast<uint8_t>(std::clamp(velocity, 0.0f, 1.0f) * 127.0f), 0);
}

void FeluccaPortEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    if (!inst_) return;
    int slot = voices_.noteOff(note);
    if (slot < 0) return;
    if (!voices_.slot(static_cast<unsigned int>(slot)).sustaining) fe_note_off(inst_, slot);
}

void FeluccaPortEngine::handleEvent(const MidiEvent& event) {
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
            bool pedal = event.data2 >= 64;
            voices_.setSustain(pedal);
            if (!pedal && inst_)
                for (unsigned int i = 0; i < FE_NVOICE; ++i)
                    if (voices_.slot(i).releasing) fe_note_off(inst_, static_cast<int>(i));
        } else if (event.data1 == 123 || event.data1 == 120) {
            reset();
        } else if (event.data1 >= 21 && event.data1 <= 24) {
            // Write the macro id itself; setParameter keeps the aliased EDIT
            // target at the same canonical value.
            setParameter(event.data1, event.data2 / 127.0f);
        }
        break;
    default:
        break;
    }
}

void FeluccaPortEngine::applyParam(ParameterId id) {
    if (!inst_) return;
    if (id == felucca_param::kVolume) {
        masterVolume_ = params_.getReal(id);
        return;
    }
    // Macro ids alias their target EDIT param.
    if (id >= 21 && id <= 24) id = macroTarget(engineIndex_, id);
    int bidx = bridgeIndexFor(engineIndex_, id);
    if (bidx < 0) return;
    const ParameterDescriptor* d = params_.descriptor(id);
    if (!d) return;
    float norm = params_.getNormalized(id);
    int16_t v = static_cast<int16_t>(d->min + std::lround(norm * (d->max - d->min)));
    fe_set_param(inst_, bidx, v);
}

void FeluccaPortEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    // One canonical value per alias group: writing a macro id also updates
    // its EDIT target, and writing an EDIT target also updates the macro that
    // aliases it. CC, panel, preset and renderer paths all land here, so the
    // reported macro value can never go stale.
    if (id >= felucca_param::kMacro21 && id <= felucca_param::kMacro24)
        params_.setNormalized(macroTarget(engineIndex_, id), normalizedValue);
    else {
        ParameterId m = macroForTarget(engineIndex_, id);
        if (m) params_.setNormalized(m, normalizedValue);
    }
    applyParam(id);
}

float FeluccaPortEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

unsigned int FeluccaPortEngine::activeVoiceCount() const {
    return inst_ ? fe_active_voices(inst_) : 0;
}

void FeluccaPortEngine::process(float* left, float* right, unsigned int frames) {
    if (!inst_) return;
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    const int32_t bend16 = static_cast<int32_t>(pitchBend_ / 8192.0f * 2.0f * 16.0f);
    // The bridge normalizes each 32-frame chunk by its sounding-voice count
    // (peaks near 0.9 * 32768); zero the accumulator, render, convert to float.
    std::fill(intBuf_.begin(), intBuf_.end(), 0);
    fe_render(inst_, intBuf_.data(), frames, bend16, 0, 0);
    const float g = masterVolume_ / 32768.0f;
    for (unsigned int i = 0; i < frames; ++i) {
        float s = static_cast<float>(intBuf_[i]) * g;
        buf[i] += std::clamp(s, -0.98f, 0.98f);
    }
    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += buf[i];
        right[i] += buf[i];
    }
}

} // namespace zero
