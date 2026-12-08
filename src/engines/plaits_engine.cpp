#include "engines/plaits_engine.h"

#include "plaits/dsp/engine/engine.h"
#include "plaits/dsp/engine/string_engine.h"
#include "plaits/dsp/engine/modal_engine.h"
#include "plaits/dsp/engine/particle_engine.h"
#include "stmlib/utils/buffer_allocator.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace zero {

namespace {
constexpr unsigned int kPlaitsVoices = 6;
constexpr std::size_t kBlock = plaits::kBlockSize;      // 12
constexpr std::size_t kMaxBlock = plaits::kMaxBlockSize; // 24
constexpr std::size_t kArenaBytes = 32768;              // per-voice engine scratch
// One voice's block peak below this for ~85 ms reaps the voice.
constexpr float kSilenceFloor = 1e-4f;
constexpr unsigned int kQuietBlocks = 64;
} // namespace

PlaitsEngine::PlaitsEngine() : voices_(kPlaitsVoices) {
    info_.id = "plaits";
    info_.name = "PLAITS";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors (DSP: Emilie Gillet, Mutable Instruments, MIT)";
    info_.license = "MIT (ZERO-OS adapter); DSP MIT (Plaits/stmlib)";
    info_.category = EngineCategory::Wavetable;
    info_.maxVoices = kPlaitsVoices;
    info_.minSampleRate = 44100.0; // vendored tables run at 44.1 kHz
    info_.maxSampleRate = 44100.0;

    params_.define({plaits_param::kModel, "MODEL", ParameterType::Enumerated, 0.0f, 2.0f, 0.0f, "",
                    {"STRING", "MODAL", "PARTICLE"}});
    params_.define({plaits_param::kHarmonics, "HARMONICS", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({plaits_param::kTimbre, "TIMBRE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({plaits_param::kMorph, "MORPH", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({plaits_param::kDecay, "DECAY", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({plaits_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, "", {}});
    params_.define({plaits_param::kMacroTimbre, "TIMBRE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({plaits_param::kMacroMorph, "MORPH", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({plaits_param::kMacroHarmonics, "HARMONICS", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({plaits_param::kMacroDecay, "DECAY", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
}

PlaitsEngine::~PlaitsEngine() = default;

ParameterId PlaitsEngine::canonicalOf(ParameterId id) {
    switch (id) {
    case plaits_param::kMacroTimbre: return plaits_param::kTimbre;
    case plaits_param::kMacroMorph: return plaits_param::kMorph;
    case plaits_param::kMacroHarmonics: return plaits_param::kHarmonics;
    case plaits_param::kMacroDecay: return plaits_param::kDecay;
    default: return id;
    }
}

namespace detail {
void PlaitsEngineHolder::destroy() {
    switch (which) {
    case 1: delete static_cast<plaits::ModalEngine*>(ptr); break;
    case 2: delete static_cast<plaits::ParticleEngine*>(ptr); break;
    default: delete static_cast<plaits::StringEngine*>(ptr); break;
    }
    ptr = nullptr;
}
} // namespace detail

void PlaitsEngine::rebuildEngines() {
    for (auto& v : dspVoices_) {
        v.engine.destroy();
        switch (model_) {
        case 1: v.engine.ptr = new plaits::ModalEngine(); v.engine.which = 1; break;
        case 2: v.engine.ptr = new plaits::ParticleEngine(); v.engine.which = 2; break;
        default: v.engine.ptr = new plaits::StringEngine(); v.engine.which = 0; break;
        }
        stmlib::BufferAllocator alloc(v.arena.data(), v.arena.size());
        v.engine.ptr->Init(&alloc);
        v.engine.ptr->Reset();
        v.env.reset();
        v.pendingTrig = false;
        v.quiet = 0;
    }
}

bool PlaitsEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate != 44100.0) return false; // vendored DSP runs at 44.1 kHz
    voices_.setMaxVoices(kPlaitsVoices);
    dspVoices_.resize(kPlaitsVoices);
    for (auto& v : dspVoices_) {
        v.arena.assign(kArenaBytes, 0);
        v.env.setSampleRate(sampleRate);
    }
    // The DSP renders fixed kBlock-sample quanta whatever the host block size,
    // so the quantum buffers must hold a full quantum even for tiny host blocks.
    blockBuffer_.assign(kBlock, 0.0f);
    acc_.assign(kBlock, 0.0f);
    accFill_ = 0;
    tmpOut_.assign(kMaxBlock, 0.0f);
    tmpAux_.assign(kMaxBlock, 0.0f);
    model_ = static_cast<int>(params_.getReal(plaits_param::kModel));
    rebuildEngines();
    masterVolume_ = params_.getReal(plaits_param::kVolume);
    return true;
}

void PlaitsEngine::reset() {
    accFill_ = 0;
    voices_.allSoundOff();
    for (auto& v : dspVoices_) {
        if (v.engine.ptr) v.engine.ptr->Reset();
        v.env.reset();
        v.pendingTrig = false;
        v.quiet = 0;
    }
}

void PlaitsEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot < 0) return;
    Voice& v = dspVoices_[static_cast<unsigned int>(slot)];
    v.note = note;
    v.velocity = velocity;
    v.pendingTrig = true;
    v.quiet = 0;
    // Sustained models get our envelope; percussive ones self-envelope.
    if (model_ == 2) {
        v.env.setAttack(0.005f);
        v.env.setDecay(0.05f);
        v.env.setSustain(0.8f);
        v.env.setRelease(std::max(0.05f, params_.getReal(plaits_param::kDecay)));
        v.env.noteOn();
    }
}

void PlaitsEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    int slot = voices_.noteOff(note);
    if (slot < 0) return;
    Voice& v = dspVoices_[static_cast<unsigned int>(slot)];
    v.pendingTrig = false;
    if (model_ == 2) v.env.noteOff();
}

void PlaitsEngine::handleEvent(const MidiEvent& event) {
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

void PlaitsEngine::setParameter(ParameterId id, float normalizedValue) {
    if (!params_.has(id)) return;
    params_.setNormalized(id, normalizedValue);
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical))
        params_.setNormalized(canonical, normalizedValue);
    if (canonical == plaits_param::kModel) {
        model_ = static_cast<int>(std::lround(params_.getReal(plaits_param::kModel)));
        rebuildEngines();
    }
    if (canonical == plaits_param::kVolume) masterVolume_ = params_.getReal(plaits_param::kVolume);
}

float PlaitsEngine::getParameter(ParameterId id) const {
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical)) return params_.getNormalized(canonical);
    return params_.getNormalized(id);
}

void PlaitsEngine::renderQuantum() {
    const float bendSt = pitchBend_ / 8192.0f * 2.0f;
    plaits::EngineParameters p;
    p.timbre = params_.getReal(plaits_param::kTimbre);
    p.morph = params_.getReal(plaits_param::kMorph);
    p.harmonics = params_.getReal(plaits_param::kHarmonics);
    for (unsigned int s = 0; s < dspVoices_.size(); ++s) {
        const VoiceSlot& slot = voices_.slot(s);
        if (!slot.active && !slot.sustaining && !slot.releasing) continue;
        Voice& v = dspVoices_[s];
        if (!v.engine.ptr) continue;
        p.note = static_cast<float>(v.note) + bendSt;
        p.accent = v.velocity;
        p.trigger = v.pendingTrig ? plaits::TRIGGER_RISING_EDGE : 0;
        v.pendingTrig = false;
        bool alreadyEnveloped = false;
        std::fill(tmpOut_.begin(), tmpOut_.end(), 0.0f);
        std::fill(tmpAux_.begin(), tmpAux_.end(), 0.0f);
        v.engine.ptr->Render(p, tmpOut_.data(), tmpAux_.data(), kBlock, &alreadyEnveloped);
        float peak = 0.0f;
        for (std::size_t i = 0; i < kBlock; ++i) {
            float g = model_ == 2 ? v.env.process() : 1.0f;
            // MODAL can reach the clamp at full accent; 0.6 keeps all
            // models clear of it.
            float sOut = tmpOut_[i] * g * masterVolume_ * 0.6f;
            sOut = std::clamp(sOut, -0.99f, 0.99f);
            blockBuffer_[i] += sOut;
            peak = std::max(peak, std::fabs(sOut));
        }
        if (peak < kSilenceFloor) {
            if (++v.quiet >= kQuietBlocks && (model_ != 2 || !v.env.active())) {
                voices_.slot(s).active = voices_.slot(s).sustaining = voices_.slot(s).releasing = false;
                v.note = -1;
            }
        } else {
            v.quiet = 0;
        }
    }
}

void PlaitsEngine::process(float* left, float* right, unsigned int frames) {
    if (!left || !right) return;
    // The Plaits engines render in kBlock-sample quanta. The partially consumed
    // quantum persists across calls (acc_/accFill_), so output is identical
    // for any host block size and no samples are skipped or repeated.
    if (acc_.size() < kBlock) return; // not initialized
    unsigned int done = 0;
    while (done < frames) {
        if (accFill_ == 0) {
            std::fill(blockBuffer_.begin(), blockBuffer_.begin() + kBlock, 0.0f);
            renderQuantum();
            std::copy(blockBuffer_.begin(), blockBuffer_.begin() + kBlock, acc_.begin());
        }
        const std::size_t take = std::min<std::size_t>(frames - done, kBlock - accFill_);
        for (std::size_t i = 0; i < take; ++i) {
            // final sum clamp: per-voice clamps alone do not bound a 6-voice chord
            float v = std::clamp(acc_[accFill_ + i], -0.99f, 0.99f);
            left[done + i] += v;
            right[done + i] += v;
        }
        accFill_ += take;
        if (accFill_ == kBlock) accFill_ = 0;
        done += static_cast<unsigned int>(take);
    }
}

} // namespace zero
