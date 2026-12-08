#include "engines/chorus_poly_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

ChorusPolyEngine::ChorusPolyEngine() {
    info_.id = "chorus_poly";
    info_.name = "CHORUS POLY";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::VirtualAnalog;
    info_.maxVoices = kMaxVoices;
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    params_.define({chorus_param::kWave, "WAVE", ParameterType::Enumerated, 0.0f, 2.0f, 2.0f, "",
                    {"SAW", "PULSE", "SAW+PLS"}});
    params_.define({chorus_param::kCutoff, "CUTOFF", ParameterType::Continuous, 40.0f, 12000.0f,
                    2400.0f, "Hz"});
    params_.define({chorus_param::kResonance, "RESON", ParameterType::Continuous, 0.0f, 0.9f, 0.2f, ""});
    params_.define({chorus_param::kSub, "SUB", ParameterType::Continuous, 0.0f, 1.0f, 0.25f, ""});
    params_.define({chorus_param::kPwmBase, "PW", ParameterType::Continuous, 0.05f, 0.95f, 0.5f, ""});
    params_.define({chorus_param::kAttack, "ATTACK", ParameterType::Continuous, 0.001f, 2.0f, 0.01f, "s"});
    params_.define({chorus_param::kDecay, "DECAY", ParameterType::Continuous, 0.01f, 3.0f, 0.3f, "s"});
    params_.define({chorus_param::kSustain, "SUSTAIN", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({chorus_param::kFiltEnv, "FILT ENV", ParameterType::Continuous, 0.0f, 1.0f, 0.4f, ""});
    params_.define({chorus_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({chorus_param::kMacroCutoff, "CUTOFF", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({chorus_param::kMacroPwm, "PWM", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({chorus_param::kMacroChorus, "CHORUS", ParameterType::Continuous, 0.0f, 1.0f, 0.35f, ""});
    params_.define({chorus_param::kMacroRelease, "RELEASE", ParameterType::Continuous, 0.005f, 3.0f,
                    0.25f, "s"});
}

bool ChorusPolyEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    voiceGain_.setSampleRate(sampleRate);
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(kMaxVoices);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    for (auto& v : dspVoices_) {
        v.osc.setSampleRate(sampleRate);
        v.pulse.setSampleRate(sampleRate);
        v.sub.setSampleRate(sampleRate);
        v.ampEnv.setSampleRate(sampleRate);
        v.filtEnv.setSampleRate(sampleRate);
        v.filter.setSampleRate(sampleRate);
    }
    for (OnePoleSmoother* s : {&smCutoff_, &smPwm_, &smChorus_, &smRelease_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.01f);
    }
    smCutoff_.reset(params_.getReal(chorus_param::kMacroCutoff));
    smPwm_.reset(params_.getReal(chorus_param::kMacroPwm));
    smChorus_.reset(params_.getReal(chorus_param::kMacroChorus));
    smRelease_.reset(params_.getReal(chorus_param::kMacroRelease));
    masterVolume_ = params_.getReal(chorus_param::kVolume);
    delayL_.fill(0.0f);
    delayR_.fill(0.0f);
    delayPos_ = 0;
    chorusPhaseL_ = 0.0f;
    chorusPhaseR_ = 0.5f;
    hpL_ = hpR_ = 0.0f;
    reset();
    return true;
}

void ChorusPolyEngine::applyEnvelopeParams(Voice& v) {
    v.ampEnv.setAttack(params_.getReal(chorus_param::kAttack));
    v.ampEnv.setDecay(params_.getReal(chorus_param::kDecay));
    v.ampEnv.setSustain(params_.getReal(chorus_param::kSustain));
    v.ampEnv.setRelease(smRelease_.value());
    v.filtEnv.setAttack(params_.getReal(chorus_param::kAttack));
    v.filtEnv.setDecay(params_.getReal(chorus_param::kDecay));
    v.filtEnv.setSustain(params_.getReal(chorus_param::kSustain));
    v.filtEnv.setRelease(smRelease_.value());
}

void ChorusPolyEngine::startVoice(unsigned int slot, int note, float velocity) {
    Voice& v = dspVoices_[slot];
    v.baseFreq = static_cast<float>(noteToFrequency(note));
    v.velocity = velocity;
    // Pan spread across the voice index keeps the mono fold-down balanced.
    v.pan = 0.25f + 0.5f * (static_cast<float>(slot) / static_cast<float>(kMaxVoices - 1));
    applyEnvelopeParams(v); // patch envelope times apply to the next note
    v.ampEnv.noteOn();
    v.filtEnv.noteOn();
}

void ChorusPolyEngine::reset() {
    voices_.allSoundOff();
    voiceGain_.reset();
    for (auto& v : dspVoices_) {
        v.ampEnv.reset();
        v.filtEnv.reset();
        v.filter.reset();
        v.osc.reset();
        v.pulse.reset();
        v.sub.reset();
    }
    delayL_.fill(0.0f);
    delayR_.fill(0.0f);
    hpL_ = hpR_ = 0.0f;
}

void ChorusPolyEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot >= 0) startVoice(static_cast<unsigned int>(slot), note, velocity);
}

void ChorusPolyEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    int slot = voices_.noteOff(note);
    if (slot < 0) return;
    Voice& v = dspVoices_[static_cast<unsigned int>(slot)];
    if (!voices_.slot(static_cast<unsigned int>(slot)).sustaining) {
        v.ampEnv.noteOff();
        v.filtEnv.noteOff();
    }
}

void ChorusPolyEngine::handleEvent(const MidiEvent& event) {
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
            if (!pedal)
                for (unsigned int i = 0; i < kMaxVoices; ++i)
                    if (voices_.slot(i).releasing) {
                        dspVoices_[i].ampEnv.noteOff();
                        dspVoices_[i].filtEnv.noteOff();
                    }
        } else if (event.data1 == 123 || event.data1 == 120) {
            reset();
        } else if (event.data1 >= 21 && event.data1 <= 24) {
            setParameter(event.data1, event.data2 / 127.0f);
        }
        break;
    default:
        break;
    }
}

void ChorusPolyEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    switch (id) {
    case chorus_param::kMacroCutoff: smCutoff_.setTarget(params_.getReal(id)); break;
    case chorus_param::kMacroPwm: smPwm_.setTarget(params_.getReal(id)); break;
    case chorus_param::kMacroChorus: smChorus_.setTarget(params_.getReal(id)); break;
    case chorus_param::kMacroRelease:
        smRelease_.setTarget(params_.getReal(id));
        for (auto& v : dspVoices_) {
            v.ampEnv.setRelease(params_.getReal(id));
            v.filtEnv.setRelease(params_.getReal(id));
        }
        break;
    case chorus_param::kVolume: masterVolume_ = params_.getReal(id); break;
    case chorus_param::kAttack:
    case chorus_param::kDecay:
    case chorus_param::kSustain:
        // Envelope times shape the next note-on; live voices keep theirs.
        break;
    default: break;
    }
}

float ChorusPolyEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void ChorusPolyEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    const int wave = static_cast<int>(std::lround(params_.getReal(chorus_param::kWave)));
    const float baseCutoff = params_.getReal(chorus_param::kCutoff);
    const float resonance = params_.getReal(chorus_param::kResonance);
    const float subMix = params_.getReal(chorus_param::kSub);
    const float pwmBase = params_.getReal(chorus_param::kPwmBase);
    const float filtEnvAmt = params_.getReal(chorus_param::kFiltEnv);
    const float bendSt = pitchBend_ / 8192.0f * 2.0f;
    const float sr = static_cast<float>(sampleRate_);
    // Chorus LFOs: ~0.6 / ~0.8 Hz, delay center ~25 ms, depth ~6 ms.
    const float chorusIncL = 0.6f / sr, chorusIncR = 0.8f / sr;
    const float delayCenter = 25.0f * 0.001f * sr;
    const float delayDepth = 6.0f * 0.001f * sr;

    for (unsigned int i = 0; i < frames; ++i) {
        const float cutScale = 0.15f + 1.85f * smCutoff_.process();
        const float pwmDepth = smPwm_.process();
        const float chorusMix = smChorus_.process();
        (void)smRelease_.process();

        float mixL = 0.0f, mixR = 0.0f;
        unsigned int act = 0;
        for (unsigned int s = 0; s < kMaxVoices; ++s) {
            const VoiceSlot& slot = voices_.slot(s);
            if (slot.active || slot.sustaining || slot.releasing) ++act;
        }
        // Adaptive voice gain: the sounding-voice sum peaks near 0.9 at any
        // polyphony (deterministic per sample, so block-size independent).
        const float kVoiceGain = voiceGain_.next(act);
        for (unsigned int s = 0; s < kMaxVoices; ++s) {
            const VoiceSlot& slot = voices_.slot(s);
            if (!slot.active && !slot.sustaining && !slot.releasing) continue;
            Voice& v = dspVoices_[s];
            if (!v.ampEnv.active() && !slot.active) continue;
            const float freq = v.baseFreq * std::pow(2.0f, bendSt / 12.0f);
            v.osc.setFrequency(freq);
            v.pulse.setFrequency(freq);
            v.sub.setFrequency(freq * 0.5f);
            v.osc.setWaveform(OscWaveform::Saw);
            v.pulse.setWaveform(OscWaveform::Square);
            // Live PWM: width = base +- depth * 0.45 around base.
            const float pulseWidth = std::clamp(pwmBase + (pwmDepth - 0.5f) * 0.9f, 0.05f, 0.95f);
            v.pulse.setPulseWidth(pulseWidth);

            float src = 0.0f;
            if (wave == 0 || wave == 2) src += v.osc.processSample();
            // A pulse of width w has mean 2w - 1 (the default PWM macro of 0 gives a 5 %
            // pulse: DC -0.9). Subtract it so every width is DC-free; otherwise the DC is
            // multiplied by the envelope (thump on every note) and eats headroom.
            if (wave == 1 || wave == 2) src += 0.8f * (v.pulse.processSample() - (2.0f * pulseWidth - 1.0f));
            if (subMix > 0.0f) src += subMix * 0.7f * v.sub.processSample();
            src *= 0.4f; // bounded source: saw+pulse+sub <= 2.7 * 0.4

            const float amp = v.ampEnv.process();
            const float fe = v.filtEnv.process();
            float cut = baseCutoff * cutScale * (1.0f + 4.0f * filtEnvAmt * fe);
            v.filter.setCutoff(std::clamp(cut, 40.0f, sr * 0.45f));
            v.filter.setResonance(resonance);
            float out = v.filter.processLowpass(src) * amp * v.velocity;
            // Equal-power pan.
            const float a = (v.pan * 1.5707963f);
            mixL += kVoiceGain * out * std::cos(a);
            mixR += kVoiceGain * out * std::sin(a);
            if (!v.ampEnv.active() && !slot.active && !slot.sustaining) {
                voices_.slot(s).active = voices_.slot(s).sustaining = voices_.slot(s).releasing = false;
            }
        }

        // Stereo chorus on the voice sum: two modulated delay taps.
        delayL_[delayPos_] = mixL;
        delayR_[delayPos_] = mixR;
        chorusPhaseL_ += chorusIncL;
        if (chorusPhaseL_ >= 1.0f) chorusPhaseL_ -= 1.0f;
        chorusPhaseR_ += chorusIncR;
        if (chorusPhaseR_ >= 1.0f) chorusPhaseR_ -= 1.0f;
        const float dL = delayCenter + delayDepth * std::sin(2.0f * 3.14159265f * chorusPhaseL_);
        const float dR = delayCenter + delayDepth * std::sin(2.0f * 3.14159265f * chorusPhaseR_);
        auto readDelay = [&](const std::array<float, kDelayMax>& d, float delay) {
            float rp = static_cast<float>(delayPos_) - delay;
            while (rp < 0.0f) rp += kDelayMax;
            unsigned int i0 = static_cast<unsigned int>(rp);
            float frac = rp - static_cast<float>(i0);
            unsigned int i1 = (i0 + 1) % kDelayMax;
            return d[i0] + frac * (d[i1] - d[i0]);
        };
        // Gentle high-pass on the wet path (removes mud, keeps the bass).
        const float hpCoeff = 1.0f - std::exp(-2.0f * 3.14159265f * 200.0f / sr);
        float wetL = readDelay(delayL_, dL);
        float wetR = readDelay(delayR_, dR);
        hpL_ += hpCoeff * (wetL - hpL_);
        hpR_ += hpCoeff * (wetR - hpR_);
        wetL -= hpL_;
        wetR -= hpR_;
        buf[i] = mixL * (1.0f - 0.5f * chorusMix) + wetL * chorusMix * 0.5f;
        float outR = mixR * (1.0f - 0.5f * chorusMix) + wetR * chorusMix * 0.5f;
        left[i] += buf[i] * masterVolume_;
        right[i] += outR * masterVolume_;
        delayPos_ = (delayPos_ + 1) % kDelayMax;
    }
}

} // namespace zero
