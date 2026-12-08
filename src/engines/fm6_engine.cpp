#include "engines/fm6_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace zero {

namespace {
// Q24 fixed-point output of one voice peaks around 2^21.3 per carrier at full
// level (OL 99); a typical patch sums a few carriers per voice. This scale
// puts a single full-level note around 0.013 and a normal patch around
// 0.1..0.4. A pathological patch (all six operators carriers at OL 99,
// feedback 7, six voices) can still exceed full scale, so the output is
// clamped below; the clamp is intentional and counted via clips_.
constexpr float kOutScale = 1.0f / (1u << 27);
constexpr float kDcR = 0.995f;   // output DC blocker pole
constexpr float kClip = 0.995f;  // output clamp threshold
} // namespace

Fm6Engine::Fm6Engine() : voices_(FM6_NVOICE) {
    info_.id = "fm6";
    info_.name = "FM6";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors (core: Google Inc. / P. Gauthier, Apache-2.0)";
    info_.license = "MIT (ZERO-OS adapter); core Apache-2.0";
    info_.category = EngineCategory::FM;
    info_.maxVoices = FM6_NVOICE;
    info_.minSampleRate = 44100.0; // the vendored tables are 44.1 kHz
    info_.maxSampleRate = 44100.0;

    std::vector<std::string> algOptions;
    for (int a = 0; a < 32; ++a) algOptions.push_back("ALG " + std::to_string(a + 1));
    params_.define({fm6_param::kAlg, "ALGORITHM", ParameterType::Enumerated, 0.0f, 31.0f, 0.0f, "",
                    algOptions});
    params_.define({fm6_param::kFeedback, "FEEDBACK", ParameterType::Continuous, 0.0f, 7.0f, 3.0f, "", {}});
    params_.define({fm6_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, "", {}});
    params_.define({fm6_param::kLfoRate, "LFO RATE", ParameterType::Continuous, 0.0f, 99.0f, 30.0f, "", {}});
    params_.define({fm6_param::kLfoDepth, "LFO DEPTH", ParameterType::Continuous, 0.0f, 99.0f, 0.0f, "", {}});
    params_.define({fm6_param::kLfoAmd, "LFO AMD", ParameterType::Continuous, 0.0f, 99.0f, 0.0f, "", {}});
    params_.define({fm6_param::kLfoDelay, "LFO DELAY", ParameterType::Continuous, 0.0f, 99.0f, 0.0f, "", {}});
    params_.define({fm6_param::kTranspose, "TRANSPOSE", ParameterType::Continuous, -24.0f, 24.0f, 0.0f, "st", {}});
    for (int op = 0; op < 6; ++op) {
        const std::string n = "OP" + std::to_string(6 - op) + " "; // core order: op 0 = sixth operator
        params_.define({fm6_param::opParam(op, fm6_param::kOpRatio), n + "RATIO",
                        ParameterType::Continuous, 0.5f, 16.0f, 1.0f, "x", {}});
        params_.define({fm6_param::opParam(op, fm6_param::kOpLevel), n + "LEVEL",
                        ParameterType::Continuous, 0.0f, 1.0f, op == 0 ? 0.9f : 0.5f, "", {}});
        params_.define({fm6_param::opParam(op, fm6_param::kOpAttack), n + "ATTACK",
                        ParameterType::Continuous, 0.0f, 99.0f, 90.0f, "", {}});
        params_.define({fm6_param::opParam(op, fm6_param::kOpDecay), n + "DECAY",
                        ParameterType::Continuous, 0.0f, 99.0f, 40.0f, "", {}});
        params_.define({fm6_param::opParam(op, fm6_param::kOpSustain), n + "SUSTAIN",
                        ParameterType::Continuous, 0.0f, 1.0f, 0.7f, "", {}});
        params_.define({fm6_param::opParam(op, fm6_param::kOpRelease), n + "RELEASE",
                        ParameterType::Continuous, 0.0f, 99.0f, 50.0f, "", {}});
    }
    params_.define({fm6_param::kMacroRatio, "RATIO", ParameterType::Continuous, 0.5f, 16.0f, 1.0f, "x", {}});
    params_.define({fm6_param::kMacroLevel, "LEVEL", ParameterType::Continuous, 0.0f, 1.0f, 0.9f, "", {}});
    params_.define({fm6_param::kMacroFeedback, "FEEDBACK", ParameterType::Continuous, 0.0f, 7.0f, 3.0f, "", {}});
    params_.define({fm6_param::kMacroLfoDepth, "LFO DEPTH", ParameterType::Continuous, 0.0f, 99.0f, 0.0f, "", {}});
}

Fm6Engine::~Fm6Engine() {
    if (inst_) fm6_destroy(inst_);
}

ParameterId Fm6Engine::canonicalOf(ParameterId id) {
    switch (id) {
    case fm6_param::kMacroRatio: return fm6_param::opParam(0, fm6_param::kOpRatio);
    case fm6_param::kMacroLevel: return fm6_param::opParam(0, fm6_param::kOpLevel);
    case fm6_param::kMacroFeedback: return fm6_param::kFeedback;
    case fm6_param::kMacroLfoDepth: return fm6_param::kLfoDepth;
    default: return id;
    }
}

bool Fm6Engine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate != 44100.0) return false; // vendored tables are 44.1 kHz only
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(FM6_NVOICE);
    if (inst_) fm6_destroy(inst_); // initialize() may be called again (rate/block change)
    inst_ = fm6_create();
    if (!inst_) return false;
    intBuf_.assign(maxBlockSize, 0);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    // Push every defined parameter into the bridge patch once.
    for (const auto& d : params_.descriptors()) applyParam(d.id);
    masterVolume_ = params_.getReal(fm6_param::kVolume);
    transpose_ = static_cast<int>(std::lround(params_.getReal(fm6_param::kTranspose)));
    return true;
}

void Fm6Engine::reset() {
    voices_.allSoundOff();
    if (inst_) fm6_panic(inst_);
    dcX_ = dcY_ = 0.0f;
}

void Fm6Engine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (!inst_ || note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot < 0) return;
    const int32_t pitch16 = (note + transpose_) * 16;
    fm6_note_on(inst_, slot, static_cast<std::uint8_t>(note),
                static_cast<std::uint8_t>(std::clamp(velocity, 0.0f, 1.0f) * 127.0f), pitch16);
}

void Fm6Engine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    if (!inst_) return;
    int slot = voices_.noteOff(note);
    if (slot >= 0) fm6_note_off(inst_, slot);
}

void Fm6Engine::handleEvent(const MidiEvent& event) {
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
        if (event.data1 == 64) voices_.setSustain(event.data2 >= 64);
        else if (event.data1 == 123 || event.data1 == 120) reset();
        else if (event.data1 >= 21 && event.data1 <= 24)
            setParameter(event.data1, event.data2 / 127.0f);
        break;
    default:
        break;
    }
}

void Fm6Engine::applyParam(ParameterId id) {
    if (!inst_ || !params_.has(id)) return;
    const float real = params_.getReal(id);
    switch (id) {
    case fm6_param::kAlg:
        fm6_patch_set(inst_, FM6_FP_ALG, static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 31)));
        break;
    case fm6_param::kFeedback:
        fm6_patch_set(inst_, FM6_FP_FB, static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 7)));
        break;
    case fm6_param::kLfoRate:
        fm6_patch_set(inst_, FM6_FP_LFS, static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 99)));
        break;
    case fm6_param::kLfoDepth:
        fm6_patch_set(inst_, FM6_FP_LPMD, static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 99)));
        break;
    case fm6_param::kLfoAmd:
        fm6_patch_set(inst_, FM6_FP_LAMD, static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 99)));
        break;
    case fm6_param::kLfoDelay:
        fm6_patch_set(inst_, FM6_FP_LFD, static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 99)));
        break;
    default: break;
    }
    if (id >= fm6_param::kOpBase) {
        const int op = static_cast<int>((id - fm6_param::kOpBase) / 8);
        const int which = static_cast<int>((id - fm6_param::kOpBase) % 8);
        const int base = op * FM6_FP_OP;
        switch (which) {
        case fm6_param::kOpRatio: {
            // real ratio 0.5..16 -> coarse (FC, ratio = 2^(FC-1)) + fine (FF, +FF percent)
            float r = std::clamp(real, 0.5f, 16.0f);
            int fc = std::clamp(1 + static_cast<int>(std::floor(std::log2(r))), 0, 31);
            float frac = r / std::pow(2.0f, fc - 1) - 1.0f;
            int ff = std::clamp(static_cast<int>(std::lround(frac * 100.0f)), 0, 99);
            fm6_patch_set(inst_, base + FM6_FP_FC, static_cast<std::uint8_t>(fc));
            fm6_patch_set(inst_, base + FM6_FP_FF, static_cast<std::uint8_t>(ff));
            break;
        }
        case fm6_param::kOpLevel:
            fm6_patch_set(inst_, base + FM6_FP_OL,
                          static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real * 99.0f)), 0, 99)));
            break;
        case fm6_param::kOpAttack:
            fm6_patch_set(inst_, base + FM6_FP_R1,
                          static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 99)));
            break;
        case fm6_param::kOpDecay:
            fm6_patch_set(inst_, base + FM6_FP_R2,
                          static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 99)));
            break;
        case fm6_param::kOpSustain:
            fm6_patch_set(inst_, base + FM6_FP_L1, 99);
            fm6_patch_set(inst_, base + FM6_FP_L2, 99);
            fm6_patch_set(inst_, base + FM6_FP_L3,
                          static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real * 99.0f)), 0, 99)));
            fm6_patch_set(inst_, base + FM6_FP_L4, 0);
            break;
        case fm6_param::kOpRelease:
            fm6_patch_set(inst_, base + FM6_FP_R4,
                          static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(real)), 0, 99)));
            break;
        default: break;
        }
    }
}

void Fm6Engine::setParameter(ParameterId id, float normalizedValue) {
    if (!params_.has(id)) return;
    params_.setNormalized(id, normalizedValue);
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical))
        params_.setNormalized(canonical, normalizedValue); // keep the alias in sync
    applyParam(id);
    if (canonical != id) applyParam(canonical);
    if (canonical == fm6_param::kVolume) masterVolume_ = params_.getReal(fm6_param::kVolume);
    if (canonical == fm6_param::kTranspose)
        transpose_ = static_cast<int>(std::lround(params_.getReal(fm6_param::kTranspose)));
}

float Fm6Engine::getParameter(ParameterId id) const {
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical)) return params_.getNormalized(canonical);
    return params_.getNormalized(id);
}

void Fm6Engine::process(float* left, float* right, unsigned int frames) {
    if (!inst_ || !left || !right) return;
    if (frames > intBuf_.size()) frames = static_cast<unsigned int>(intBuf_.size());
    std::memset(intBuf_.data(), 0, frames * sizeof(int32_t));
    const int32_t bend16 = (pitchBend_ * 2 * 16 + 8191) / 8192; // +-2 st in 1/16 st
    fm6_render(inst_, intBuf_.data(), frames, bend16);
    for (unsigned int i = 0; i < frames; ++i) {
        float s = static_cast<float>(intBuf_[i]) * kOutScale * masterVolume_;
        // one-pole DC blocker on the mixed output
        const float y = s - dcX_ + kDcR * dcY_;
        dcX_ = s;
        dcY_ = y;
        float v = y > kClip ? kClip : (y < -kClip ? -kClip : y);
        if (v != y) clips_++;
        blockBuffer_[i] = v;
    }
    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += blockBuffer_[i];
        right[i] += blockBuffer_[i];
    }
}

unsigned int Fm6Engine::activeVoiceCount() const {
    return inst_ ? fm6_active_voices(inst_) : 0;
}

} // namespace zero
