#include "engines/gfunk_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

GfunkEngine::GfunkEngine() {
    info_.id = "gfunk";
    info_.name = "G-FUNK VOICE";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::VirtualAnalog;
    info_.maxVoices = 1; // monophonic by design (glide + last-note priority)
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    params_.define({gfunk_param::kWave, "WAVE", ParameterType::Enumerated, 0.0f, 3.0f, 2.0f, "",
                    {"SINE", "TRI", "SAW", "PULSE"}});
    params_.define({gfunk_param::kCutoff, "CUTOFF", ParameterType::Continuous, 80.0f, 8000.0f, 1200.0f, "Hz"});
    params_.define({gfunk_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({gfunk_param::kResonance, "RESON", ParameterType::Continuous, 0.0f, 0.9f, 0.25f, ""});
    params_.define({gfunk_param::kSub, "SUB", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({gfunk_param::kAttack, "ATTACK", ParameterType::Continuous, 0.001f, 1.0f, 0.005f, "s"});
    params_.define({gfunk_param::kDecay, "DECAY", ParameterType::Continuous, 0.01f, 2.0f, 0.25f, "s"});
    params_.define({gfunk_param::kSustain, "SUSTAIN", ParameterType::Continuous, 0.0f, 1.0f, 0.7f, ""});
    params_.define({gfunk_param::kFiltEnv, "FILT ENV", ParameterType::Continuous, 0.0f, 1.0f, 0.6f, ""});
    params_.define({gfunk_param::kMacroGlide, "GLIDE", ParameterType::Continuous, 0.0f, 2.0f, 0.12f, "s"});
    params_.define({gfunk_param::kMacroVibrato, "VIBRATO", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({gfunk_param::kMacroBrightness, "BRIGHT", ParameterType::Continuous, 0.0f, 1.0f, 0.6f, ""});
    params_.define({gfunk_param::kMacroRelease, "RELEASE", ParameterType::Continuous, 0.005f, 2.0f, 0.2f, "s"});
}

bool GfunkEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    osc_.setSampleRate(sampleRate);
    sub_.setSampleRate(sampleRate);
    ampEnv_.setSampleRate(sampleRate);
    filter_.setSampleRate(sampleRate);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    for (OnePoleSmoother* s : {&smGlide_, &smVibrato_, &smBrightness_, &smRelease_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.01f);
    }
    smGlide_.reset(params_.getReal(gfunk_param::kMacroGlide));
    smVibrato_.reset(params_.getReal(gfunk_param::kMacroVibrato));
    smBrightness_.reset(params_.getReal(gfunk_param::kMacroBrightness));
    smRelease_.reset(params_.getReal(gfunk_param::kMacroRelease));
    masterVolume_ = params_.getReal(gfunk_param::kVolume);
    // The ADSR only recomputes its per-sample rates in the setters, so the
    // patch's envelope times must be applied explicitly (also after a load).
    ampEnv_.setAttack(params_.getReal(gfunk_param::kAttack));
    ampEnv_.setDecay(params_.getReal(gfunk_param::kDecay));
    ampEnv_.setSustain(params_.getReal(gfunk_param::kSustain));
    ampEnv_.setRelease(params_.getReal(gfunk_param::kMacroRelease));
    return true;
}

void GfunkEngine::reset() {
    stackSize_ = 0;
    pedaled_.fill(false);
    ampEnv_.reset();
    filter_.reset();
    osc_.reset();
    sub_.reset();
    currentFreq_ = 0.0f;
    targetFreq_ = 0.0f;
    vibratoRamp_ = 0.0f;
    sustain_ = false;
}

float GfunkEngine::stackTopFrequency() const {
    if (stackSize_ == 0) return 0.0f;
    return static_cast<float>(noteToFrequency(noteStack_[stackSize_ - 1]));
}

void GfunkEngine::pushNote(int note) {
    // Retrigger of the current top note: restart the envelope, keep phase.
    if (stackSize_ > 0 && noteStack_[stackSize_ - 1] == note) {
        ampEnv_.noteOn();
        vibratoRamp_ = 0.0f;
        return;
    }
    if (stackSize_ < kMaxStack) {
        noteStack_[stackSize_] = note;
        pedaled_[stackSize_] = false;
        ++stackSize_;
    } else {
        // Stack full: replace the oldest entry (bottom of the stack).
        for (unsigned int i = 1; i < kMaxStack; ++i) {
            noteStack_[i - 1] = noteStack_[i];
            pedaled_[i - 1] = pedaled_[i];
        }
        noteStack_[kMaxStack - 1] = note;
        pedaled_[kMaxStack - 1] = false;
    }
    targetFreq_ = stackTopFrequency();
    if (currentFreq_ <= 0.0f) {
        currentFreq_ = targetFreq_; // first note: no glide from silence
        osc_.setFrequency(currentFreq_);
        sub_.setFrequency(currentFreq_ * 0.5f);
    }
    ampEnv_.noteOn();
    vibratoRamp_ = 0.0f;
}

void GfunkEngine::removeNote(int note) {
    for (unsigned int i = 0; i < stackSize_; ++i) {
        if (noteStack_[i] == note) {
            if (sustain_) {
                pedaled_[i] = true; // held by the pedal; released when it lifts
                return;
            }
            for (unsigned int j = i + 1; j < stackSize_; ++j) {
                noteStack_[j - 1] = noteStack_[j];
                pedaled_[j - 1] = pedaled_[j];
            }
            --stackSize_;
            if (stackSize_ > 0) {
                targetFreq_ = stackTopFrequency(); // legato back to previous held note
            } else {
                targetFreq_ = 0.0f;
                ampEnv_.noteOff();
            }
            return;
        }
    }
}

void GfunkEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    velocity_ = velocity;
    pushNote(note);
}

void GfunkEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    removeNote(note);
}

void GfunkEngine::handleEvent(const MidiEvent& event) {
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
            sustain_ = event.data2 >= 64;
            if (!sustain_) {
                // Pedal lifted: every pedaled note leaves the stack now.
                unsigned int kept = 0;
                for (unsigned int i = 0; i < stackSize_; ++i) {
                    if (!pedaled_[i]) {
                        noteStack_[kept] = noteStack_[i];
                        pedaled_[kept] = false;
                        ++kept;
                    }
                }
                stackSize_ = kept;
                if (stackSize_ == 0) {
                    targetFreq_ = 0.0f;
                    ampEnv_.noteOff();
                } else {
                    targetFreq_ = stackTopFrequency();
                }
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

void GfunkEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    switch (id) {
    case gfunk_param::kMacroGlide: smGlide_.setTarget(params_.getReal(id)); break;
    case gfunk_param::kMacroVibrato: smVibrato_.setTarget(params_.getReal(id)); break;
    case gfunk_param::kMacroBrightness: smBrightness_.setTarget(params_.getReal(id)); break;
    case gfunk_param::kMacroRelease:
        smRelease_.setTarget(params_.getReal(id));
        ampEnv_.setRelease(params_.getReal(id)); // live: applies to the ongoing release
        break;
    case gfunk_param::kVolume: masterVolume_ = params_.getReal(id); break;
    case gfunk_param::kAttack: ampEnv_.setAttack(params_.getReal(id)); break;
    case gfunk_param::kDecay: ampEnv_.setDecay(params_.getReal(id)); break;
    case gfunk_param::kSustain: ampEnv_.setSustain(params_.getReal(id)); break;
    default: break;
    }
}

float GfunkEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void GfunkEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    const bool active = stackSize_ > 0 || ampEnv_.active();
    if (!active) return;

    const int wave = static_cast<int>(std::round(params_.getReal(gfunk_param::kWave)));
    osc_.setWaveform(static_cast<OscWaveform>(wave));
    sub_.setWaveform(static_cast<OscWaveform>(wave));
    const float subMix = params_.getReal(gfunk_param::kSub);
    const float baseCutoff = params_.getReal(gfunk_param::kCutoff);
    const float resonance = params_.getReal(gfunk_param::kResonance);
    const float filtEnvAmt = params_.getReal(gfunk_param::kFiltEnv);
    const float bendSt = pitchBend_ / 8192.0f * 2.0f; // +/-2 semitones
    const float vibRate = 5.5f;
    const float vibInc = vibRate / static_cast<float>(sampleRate_);
    // Delayed vibrato: ramp in over ~0.4 s after each note-on.
    const float vibRampInc = 1.0f / (0.4f * static_cast<float>(sampleRate_));

    for (unsigned int i = 0; i < frames; ++i) {
        // Per-sample smoothing: block-size independent automation.
        const float glide = smGlide_.process();
        const float vibDepth = smVibrato_.process();
        const float bright = smBrightness_.process();
        (void)smRelease_.process();

        // Glide: exponential slew of the actual frequency toward the target.
        if (glide > 0.0001f && targetFreq_ > 0.0f) {
            float k = 1.0f - std::exp(-1.0f / (glide * static_cast<float>(sampleRate_)));
            currentFreq_ += (targetFreq_ - currentFreq_) * k;
        } else {
            currentFreq_ = targetFreq_ > 0.0f ? targetFreq_ : currentFreq_;
        }

        // Delayed vibrato in semitones (max +/-0.5 st at full depth).
        vibratoPhase_ += vibInc;
        if (vibratoPhase_ >= 1.0f) vibratoPhase_ -= 1.0f;
        if (vibratoRamp_ < 1.0f) vibratoRamp_ += vibRampInc;
        float vibSt = vibDepth * vibratoRamp_ * 0.5f * std::sin(2.0f * 3.14159265f * vibratoPhase_);

        float freq = currentFreq_ * std::pow(2.0f, (bendSt + vibSt) / 12.0f);
        if (freq < 1.0f) freq = 1.0f;
        if (freq > static_cast<float>(sampleRate_) * 0.45f) freq = static_cast<float>(sampleRate_) * 0.45f;
        osc_.setFrequency(freq);
        sub_.setFrequency(freq * 0.5f);

        float main = osc_.processSample();
        float sub = subMix > 0.0f ? sub_.processSample() * subMix : 0.0f;
        // 0.4 source gain: main+sub at full mix (2.0) through a resonant
        // lowpass (peak ~1/(2q) at cutoff) stays below full scale.
        float raw = 0.4f * (main + sub);

        float env = ampEnv_.process();
        float cut = baseCutoff * (0.15f + 1.85f * bright) * (1.0f + 3.0f * filtEnvAmt * env);
        filter_.setCutoff(std::clamp(cut, 40.0f, static_cast<float>(sampleRate_) * 0.45f));
        filter_.setResonance(resonance);
        // Resonant lowpass can peak above unity on pulse waves; the tanh
        // shaper bounds the voice strictly below full scale (tanh(3) = 0.995)
        // and adds a modest drive that suits the bass patches.
        float drive = std::clamp(filter_.processLowpass(raw) * env * velocity_ * masterVolume_,
                                 -3.0f, 3.0f);
        buf[i] += std::tanh(drive);
    }

    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += buf[i];
        right[i] += buf[i];
    }
}

} // namespace zero
