#include "engines/sine_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

SineEngine::SineEngine() : voices_(8) {
    info_.id = "sine";
    info_.name = "SINE";
    info_.version = "0.2.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::Oscillator;
    info_.maxVoices = 8;
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    params_.define({sine_param::kAttack, "ATTACK", ParameterType::Continuous, 0.001f, 2.0f, 0.01f, "s"});
    params_.define({sine_param::kDecay, "DECAY", ParameterType::Continuous, 0.001f, 2.0f, 0.2f, "s"});
    params_.define({sine_param::kSustain, "SUSTAIN", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({sine_param::kRelease, "RELEASE", ParameterType::Continuous, 0.001f, 4.0f, 0.25f, "s"});
    params_.define({sine_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({sine_param::kPan, "PAN", ParameterType::Continuous, -1.0f, 1.0f, 0.0f, ""});
    params_.define({sine_param::kGlide, "GLIDE", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, "s"});
    // Detune in semitones, centered: default 0 st = 440 Hz at A4.
    params_.define({sine_param::kDetune, "DETUNE", ParameterType::Continuous, -12.0f, 12.0f, 0.0f, "st"});
    // MACRO1 is wired to vibrato depth (real DSP target); the rest are
    // reserved for future engines but must remain loadable from presets.
    for (ParameterId id = sine_param::kMacro1; id <= sine_param::kMacro8; ++id) {
        params_.define({id, "MACRO" + std::to_string(id - sine_param::kMacro1 + 1),
                        ParameterType::Continuous, 0.0f, 1.0f,
                        id == sine_param::kMacro1 ? 0.0f : 0.5f, ""});
    }
}

bool SineEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(info_.maxVoices);
    dspVoices_.assign(info_.maxVoices, Voice{});
    for (auto& v : dspVoices_) {
        v.osc.setSampleRate(sampleRate);
        v.env.setSampleRate(sampleRate);
    }
    blockBuffer_.assign(maxBlockSize, 0.0f);
    applyParametersToVoices();
    return true;
}

void SineEngine::reset() {
    voices_.allSoundOff();
    voices_.setSustain(false);
    for (auto& v : dspVoices_) {
        v.osc.reset();
        v.env.reset();
        v.note = -1;
        v.gliding = false;
        v.lfoPhase = 0.0f;
    }
}

void SineEngine::applyParametersToVoices() {
    float a = params_.getReal(sine_param::kAttack);
    float d = params_.getReal(sine_param::kDecay);
    float s = params_.getReal(sine_param::kSustain);
    float r = params_.getReal(sine_param::kRelease);
    for (auto& v : dspVoices_) {
        v.env.setAttack(a);
        v.env.setDecay(d);
        v.env.setSustain(s);
        v.env.setRelease(r);
    }
    masterVolume_ = params_.getReal(sine_param::kVolume);
}

float SineEngine::voiceFrequency(const Voice& v) const {
    float bendSt = pitchBend_ / 8192.0f * bendRangeSemitones_;
    float detuneSt = params_.getReal(sine_param::kDetune);
    // MACRO1 = vibrato depth: up to +/-1 semitone at 5 Hz.
    float vibDepth = params_.getReal(sine_param::kMacro1);
    float vibSt = vibDepth * std::sin(2.0f * 3.14159265f * v.lfoPhase);
    return v.baseFreq * std::pow(2.0f, (bendSt + detuneSt + vibSt) / 12.0f);
}

void SineEngine::startVoice(unsigned int slot, int note, float velocity) {
    Voice& v = dspVoices_[slot];
    v.note = note;
    v.velocity = velocity;
    // baseFreq stays the pure note frequency; bend/detune/vibrato on top.
    v.baseFreq = static_cast<float>(noteToFrequency(note));
    float target = voiceFrequency(v);
    float glide = params_.getReal(sine_param::kGlide);
    if (glide > 0.0001f && v.currentFreq > 0.0f && v.env.active()) {
        v.glideTarget = target;
        v.gliding = true; // slew per sample in process()
    } else {
        v.currentFreq = target;
        v.osc.setFrequency(target);
        v.gliding = false;
    }
    v.osc.reset();
    v.env.noteOn();
}

void SineEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot >= 0) startVoice(static_cast<unsigned int>(slot), note, velocity);
}

void SineEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    int slot = voices_.noteOff(note);
    if (slot < 0) return;
    // With the sustain pedal held the envelope must NOT enter release yet.
    if (!voices_.slot(static_cast<unsigned>(slot)).sustaining)
        dspVoices_[static_cast<unsigned int>(slot)].env.noteOff();
}

void SineEngine::handleEvent(const MidiEvent& event) {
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
        for (unsigned int i = 0; i < dspVoices_.size(); ++i) {
            const VoiceSlot& s = voices_.slot(i);
            if (s.active || s.sustaining) {
                Voice& v = dspVoices_[i];
                v.glideTarget = voiceFrequency(v);
                if (!v.gliding) {
                    v.currentFreq = v.glideTarget;
                    v.osc.setFrequency(v.currentFreq);
                }
            }
        }
        break;
    case MidiEventType::ControlChange:
        if (event.data1 == 64) {
            bool pedal = event.data2 >= 64;
            voices_.setSustain(pedal);
            if (!pedal) {
                // Pedal up: every pedal-held voice now enters release.
                for (unsigned int i = 0; i < dspVoices_.size(); ++i)
                    if (voices_.slot(i).releasing)
                        dspVoices_[i].env.noteOff();
            }
        } else if (event.data1 == 123) {
            voices_.allNotesOff();
        } else if (event.data1 == 120) {
            voices_.allSoundOff();
        }
        break;
    default:
        break;
    }
}

void SineEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    applyParametersToVoices();
}

float SineEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void SineEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    float pan = params_.getReal(sine_param::kPan);
    // Constant-power pan.
    float panAngle = (pan + 1.0f) * 0.25f * 3.14159265f;
    float panL = std::cos(panAngle);
    float panR = std::sin(panAngle);

    const float glide = std::max(0.001f, params_.getReal(sine_param::kGlide));
    // Per-sample glide coefficient: time constant = glide seconds,
    // independent of block size.
    const float glideK = glide > 0.0001f
                             ? 1.0f - std::exp(-1.0f / (glide * static_cast<float>(sampleRate_)))
                             : 1.0f;
    const float lfoInc = 5.0f / static_cast<float>(sampleRate_); // 5 Hz vibrato

    for (unsigned int v = 0; v < dspVoices_.size(); ++v) {
        const VoiceSlot& slot = voices_.slot(v);
        if (!slot.active && !slot.sustaining && !slot.releasing) continue;
        Voice& voice = dspVoices_[v];

        for (unsigned int i = 0; i < frames; ++i) {
            if (voice.gliding) {
                voice.currentFreq += (voice.glideTarget - voice.currentFreq) * glideK;
                if (std::fabs(voice.glideTarget - voice.currentFreq) <
                    std::fabs(voice.glideTarget) * 0.0005f) {
                    voice.currentFreq = voice.glideTarget;
                    voice.gliding = false;
                }
            }
            voice.lfoPhase += lfoInc;
            if (voice.lfoPhase >= 1.0f) voice.lfoPhase -= 1.0f;
            voice.osc.setFrequency(voice.gliding ? voice.currentFreq : voiceFrequency(voice));

            float s = voice.osc.processSample();
            float e = voice.env.process();
            // 1/8 per-voice gain: a full 8-voice chord at max velocity stays
            // below full scale at the source (0.125 * 8 * 1.0 * volume).
            buf[i] += 0.125f * s * e * voice.velocity * masterVolume_; // accumulate, never overwrite
        }

        // Free the slot once the release envelope is done.
        if (!voice.env.active()) {
            VoiceSlot& s = voices_.slot(v);
            s.releasing = false;
            s.sustaining = false;
            s.active = false;
            voice.note = -1;
        }
    }

    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += buf[i] * panL;
        right[i] += buf[i] * panR;
    }
}

} // namespace zero
