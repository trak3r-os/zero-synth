#include "engines/drum_engine.h"

#include "Drums/analogbassdrum.h"
#include "Drums/analogsnaredrum.h"
#include "Drums/hihat.h"

#include <algorithm>
#include <cmath>

namespace zero {

namespace {
constexpr unsigned int kDrumVoices = 6;
constexpr float kVoiceGain = 0.4f;   // 6 voices sum below full scale
constexpr float kSilenceFloor = 2e-3f; // ~-54 dBFS: inaudible, frees the voice
constexpr unsigned int kQuietSamples = 8192; // reap after ~186 ms of silence
} // namespace

DrumEngine::DrumEngine() : voices_(kDrumVoices) {
    info_.id = "drum";
    info_.name = "DRUM";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors (DSP: Electrosmith DaisySP, MIT)";
    info_.license = "MIT (ZERO-OS adapter); DSP MIT (DaisySP)";
    info_.category = EngineCategory::Drums;
    info_.maxVoices = kDrumVoices;
    info_.minSampleRate = 8000.0;   // DaisySP drums resample cleanly
    info_.maxSampleRate = 96000.0;

    params_.define({drum_param::kTune, "TUNE", ParameterType::Continuous, 30.0f, 200.0f, 55.0f, "Hz", {}});
    params_.define({drum_param::kTone, "TONE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({drum_param::kDecay, "DECAY", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({drum_param::kAccent, "ACCENT", ParameterType::Continuous, 0.0f, 1.0f, 0.7f, "", {}});
    params_.define({drum_param::kHatFreq, "HAT FREQ", ParameterType::Continuous, 4000.0f, 12000.0f, 8000.0f, "Hz", {}});
    params_.define({drum_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, "", {}});
    params_.define({drum_param::kMacroTune, "TUNE", ParameterType::Continuous, 30.0f, 200.0f, 55.0f, "Hz", {}});
    params_.define({drum_param::kMacroTone, "TONE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({drum_param::kMacroDecay, "DECAY", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, "", {}});
    params_.define({drum_param::kMacroAccent, "ACCENT", ParameterType::Continuous, 0.0f, 1.0f, 0.7f, "", {}});
}

DrumEngine::~DrumEngine() = default;

ParameterId DrumEngine::canonicalOf(ParameterId id) {
    switch (id) {
    case drum_param::kMacroTune: return drum_param::kTune;
    case drum_param::kMacroTone: return drum_param::kTone;
    case drum_param::kMacroDecay: return drum_param::kDecay;
    case drum_param::kMacroAccent: return drum_param::kAccent;
    default: return id;
    }
}

DrumEngine::Drum DrumEngine::drumForNote(int note) {
    if (note < 38) return Drum::Kick;
    if (note <= 41) return Drum::Snare;
    return Drum::Hat;
}

bool DrumEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    voices_.setMaxVoices(kDrumVoices);
    sampleRate_ = sampleRate;
    dspVoices_.resize(kDrumVoices);
    for (auto& v : dspVoices_) {
        v.kick = std::make_unique<daisysp::AnalogBassDrum>();
        v.snare = std::make_unique<daisysp::AnalogSnareDrum>();
        v.hat = std::make_unique<daisysp::HiHat<>>();
        v.kick->Init(static_cast<float>(sampleRate));
        v.snare->Init(static_cast<float>(sampleRate));
        v.hat->Init(static_cast<float>(sampleRate));
        applyParamsTo(v);
    }
    blockBuffer_.assign(maxBlockSize, 0.0f);
    masterVolume_ = params_.getReal(drum_param::kVolume);
    return true;
}

void DrumEngine::applyParamsTo(Voice& v) {
    const float tune = params_.getReal(drum_param::kTune);
    const float tone = params_.getReal(drum_param::kTone);
    const float decay = params_.getReal(drum_param::kDecay);
    const float accent = params_.getReal(drum_param::kAccent);
    const float hatFreq = params_.getReal(drum_param::kHatFreq);
    if (v.kick) {
        v.kick->SetFreq(tune);
        v.kick->SetTone(tone);
        v.kick->SetDecay(decay);
        v.kick->SetAccent(accent);
        v.kick->SetSustain(false); // one-shot: decay to silence and reap
    }
    if (v.snare) {
        v.snare->SetFreq(tune * 4.0f);
        v.snare->SetTone(tone);
        v.snare->SetDecay(decay);
        v.snare->SetSnappy(tone);
        v.snare->SetAccent(accent);
        v.snare->SetSustain(false);
    }
    if (v.hat) {
        v.hat->SetFreq(hatFreq);
        v.hat->SetTone(tone);
        v.hat->SetDecay(decay);
        v.hat->SetAccent(accent);
        v.hat->SetSustain(false);
    }
}

void DrumEngine::reset() {
    voices_.allSoundOff();
    const float sr = static_cast<float>(sampleRate_);
    for (auto& v : dspVoices_) {
        if (v.kick) v.kick->Init(sr); // Init clears all state
        if (v.snare) v.snare->Init(sr);
        if (v.hat) v.hat->Init(sr);
        applyParamsTo(v);
        v.pending = false;
        v.quiet = 0;
    }
}

void DrumEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot < 0) return;
    Voice& v = dspVoices_[static_cast<unsigned int>(slot)];
    v.drum = drumForNote(note);
    v.note = note;
    v.velocity = velocity;
    v.pending = true;
    v.quiet = 0;
}

void DrumEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    voices_.noteOff(note); // drums are one-shot; nothing to release
}

void DrumEngine::handleEvent(const MidiEvent& event) {
    switch (event.type) {
    case MidiEventType::NoteOn:
        if (event.data2 > 0) noteOn(event.data1, event.data2 / 127.0f, event.sampleOffset);
        break;
    case MidiEventType::NoteOff:
        break;
    case MidiEventType::ControlChange:
        if (event.data1 == 123 || event.data1 == 120) reset();
        else if (event.data1 >= 21 && event.data1 <= 24)
            setParameter(event.data1, event.data2 / 127.0f);
        break;
    default:
        break;
    }
}

void DrumEngine::setParameter(ParameterId id, float normalizedValue) {
    if (!params_.has(id)) return;
    params_.setNormalized(id, normalizedValue);
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical))
        params_.setNormalized(canonical, normalizedValue);
    if (canonical == drum_param::kVolume) masterVolume_ = params_.getReal(drum_param::kVolume);
    for (auto& v : dspVoices_) applyParamsTo(v);
}

float DrumEngine::getParameter(ParameterId id) const {
    const ParameterId canonical = canonicalOf(id);
    if (canonical != id && params_.has(canonical)) return params_.getNormalized(canonical);
    return params_.getNormalized(id);
}

void DrumEngine::process(float* left, float* right, unsigned int frames) {
    if (!left || !right) return;
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    std::fill(blockBuffer_.begin(), blockBuffer_.begin() + frames, 0.0f);
    for (unsigned int s = 0; s < dspVoices_.size(); ++s) {
        const VoiceSlot& slot = voices_.slot(s);
        if (!slot.active && !slot.sustaining && !slot.releasing) continue;
        Voice& v = dspVoices_[s];
        float peak = 0.0f;
        for (unsigned int i = 0; i < frames; ++i) {
            float sample = 0.0f;
            switch (v.drum) {
            case Drum::Kick: sample = v.kick->Process(v.pending); break;
            case Drum::Snare: sample = v.snare->Process(v.pending); break;
            case Drum::Hat: sample = v.hat->Process(v.pending); break;
            }
            v.pending = false;
            sample *= (0.3f + 0.7f * v.velocity) * kVoiceGain * masterVolume_;
            blockBuffer_[i] += sample;
            peak = std::max(peak, std::fabs(sample));
        }
        if (peak < kSilenceFloor) {
            v.quiet += frames;
            if (v.quiet > kQuietSamples) {
                voices_.slot(s).active = voices_.slot(s).sustaining = voices_.slot(s).releasing = false;
                v.note = -1;
            }
        } else {
            v.quiet = 0;
        }
    }
    for (unsigned int i = 0; i < frames; ++i) {
        const float v = std::clamp(blockBuffer_[i], -0.99f, 0.99f);
        left[i] += v;
        right[i] += v;
    }
}

} // namespace zero
