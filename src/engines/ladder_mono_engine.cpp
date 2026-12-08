#include "engines/ladder_mono_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

LadderMonoEngine::LadderMonoEngine() {
    info_.id = "ladder_mono";
    info_.name = "LADDER MONO";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::VirtualAnalog;
    info_.maxVoices = 1; // monophonic: glide + last-note priority
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    params_.define({ladder_param::kWave, "WAVE", ParameterType::Enumerated, 0.0f, 3.0f, 2.0f, "",
                    {"SAW", "PULSE", "SAW+PLS", "DETUNE"}});
    params_.define({ladder_param::kOscMix, "OSC MIX", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, ""});
    params_.define({ladder_param::kSub, "SUB", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({ladder_param::kCutoff, "CUTOFF", ParameterType::Continuous, 40.0f, 12000.0f, 900.0f, "Hz"});
    params_.define({ladder_param::kResonance, "RESON", ParameterType::Continuous, 0.0f, 0.95f, 0.3f, ""});
    params_.define({ladder_param::kDrive, "DRIVE", ParameterType::Continuous, 0.0f, 1.0f, 0.2f, ""});
    params_.define({ladder_param::kFiltEnv, "FILT ENV", ParameterType::Continuous, 0.0f, 1.0f, 0.6f, ""});
    params_.define({ladder_param::kKTrack, "KTRACK", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, ""});
    params_.define({ladder_param::kAttack, "ATTACK", ParameterType::Continuous, 0.001f, 2.0f, 0.005f, "s"});
    params_.define({ladder_param::kDecay, "DECAY", ParameterType::Continuous, 0.01f, 3.0f, 0.25f, "s"});
    params_.define({ladder_param::kSustain, "SUSTAIN", ParameterType::Continuous, 0.0f, 1.0f, 0.7f, ""});
    params_.define({ladder_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({ladder_param::kMacroCutoff, "CUTOFF", ParameterType::Continuous, 0.0f, 1.0f, 0.7f, ""});
    params_.define({ladder_param::kMacroResonance, "RESO", ParameterType::Continuous, 0.0f, 0.95f, 0.3f, ""});
    params_.define({ladder_param::kMacroDrive, "DRIVE", ParameterType::Continuous, 0.0f, 1.0f, 0.2f, ""});
    params_.define({ladder_param::kMacroGlide, "GLIDE", ParameterType::Continuous, 0.0f, 2.0f, 0.1f, "s"});
}

bool LadderMonoEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    for (Oscillator* o : {&oscA_, &oscB_, &oscC_, &sub_}) o->setSampleRate(sampleRate);
    ampEnv_.setSampleRate(sampleRate);
    filtEnv_.setSampleRate(sampleRate);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    for (OnePoleSmoother* s : {&smCutoff_, &smResonance_, &smDrive_, &smGlide_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.01f);
    }
    smCutoff_.reset(params_.getReal(ladder_param::kMacroCutoff));
    smResonance_.reset(params_.getReal(ladder_param::kMacroResonance));
    smDrive_.reset(params_.getReal(ladder_param::kMacroDrive));
    smGlide_.reset(params_.getReal(ladder_param::kMacroGlide));
    masterVolume_ = params_.getReal(ladder_param::kVolume);
    ampEnv_.setAttack(params_.getReal(ladder_param::kAttack));
    ampEnv_.setDecay(params_.getReal(ladder_param::kDecay));
    ampEnv_.setSustain(params_.getReal(ladder_param::kSustain));
    ampEnv_.setRelease(0.2f);
    filtEnv_.setAttack(params_.getReal(ladder_param::kAttack));
    filtEnv_.setDecay(params_.getReal(ladder_param::kDecay));
    filtEnv_.setSustain(params_.getReal(ladder_param::kSustain));
    filtEnv_.setRelease(0.2f);
    return true;
}

void LadderMonoEngine::reset() {
    stackSize_ = 0;
    pedaled_.fill(false);
    ampEnv_.reset();
    filtEnv_.reset();
    ladder_.fill(0.0f);
    oscA_.reset();
    oscB_.reset();
    oscC_.reset();
    sub_.reset();
    currentFreq_ = 0.0f;
    targetFreq_ = 0.0f;
    vibratoRamp_ = 0.0f;
    sustain_ = false;
}

float LadderMonoEngine::stackTopFrequency() const {
    if (stackSize_ == 0) return 0.0f;
    return static_cast<float>(noteToFrequency(noteStack_[stackSize_ - 1]));
}

void LadderMonoEngine::pushNote(int note) {
    if (stackSize_ > 0 && noteStack_[stackSize_ - 1] == note) {
        ampEnv_.noteOn();
        filtEnv_.noteOn();
        vibratoRamp_ = 0.0f;
        return;
    }
    if (stackSize_ < kMaxStack) {
        noteStack_[stackSize_] = note;
        pedaled_[stackSize_] = false;
        ++stackSize_;
    } else {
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
        oscA_.setFrequency(currentFreq_);
        oscB_.setFrequency(currentFreq_);
        oscC_.setFrequency(currentFreq_);
        sub_.setFrequency(currentFreq_ * 0.5f);
    }
    ampEnv_.noteOn();
    filtEnv_.noteOn();
    vibratoRamp_ = 0.0f;
}

void LadderMonoEngine::removeNote(int note) {
    for (unsigned int i = 0; i < stackSize_; ++i) {
        if (noteStack_[i] == note) {
            if (sustain_) {
                pedaled_[i] = true;
                return;
            }
            for (unsigned int j = i + 1; j < stackSize_; ++j) {
                noteStack_[j - 1] = noteStack_[j];
                pedaled_[j - 1] = pedaled_[j];
            }
            --stackSize_;
            if (stackSize_ > 0) {
                targetFreq_ = stackTopFrequency(); // legato return to the held note
            } else {
                ampEnv_.noteOff();
                filtEnv_.noteOff();
            }
            return;
        }
    }
}

void LadderMonoEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    velocity_ = velocity;
    pushNote(note);
}

void LadderMonoEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    removeNote(note);
}

void LadderMonoEngine::handleEvent(const MidiEvent& event) {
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
        if (event.data1 == 1) modWheel_ = event.data2 / 127.0f;
        else if (event.data1 == 64) sustain_ = event.data2 >= 64;
        else if (event.data1 == 123 || event.data1 == 120) reset();
        else if (event.data1 >= 21 && event.data1 <= 24)
            setParameter(event.data1, event.data2 / 127.0f);
        break;
    default:
        break;
    }
}

void LadderMonoEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    switch (id) {
    case ladder_param::kMacroCutoff: smCutoff_.setTarget(params_.getReal(id)); break;
    case ladder_param::kMacroResonance: smResonance_.setTarget(params_.getReal(id)); break;
    case ladder_param::kMacroDrive: smDrive_.setTarget(params_.getReal(id)); break;
    case ladder_param::kMacroGlide: smGlide_.setTarget(params_.getReal(id)); break;
    case ladder_param::kVolume: masterVolume_ = params_.getReal(id); break;
    case ladder_param::kAttack:
        ampEnv_.setAttack(params_.getReal(id));
        filtEnv_.setAttack(params_.getReal(id));
        break;
    case ladder_param::kDecay:
        ampEnv_.setDecay(params_.getReal(id));
        filtEnv_.setDecay(params_.getReal(id));
        break;
    case ladder_param::kSustain:
        ampEnv_.setSustain(params_.getReal(id));
        filtEnv_.setSustain(params_.getReal(id));
        break;
    default: break;
    }
}

float LadderMonoEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

// Four cascaded one-poles with global feedback (Moog-style ladder), driven
// input, bounded coefficients. resonance 0..0.95 -> feedback 0..4 with a
// compensation gain that keeps the passband near unity.
float LadderMonoEngine::ladderLowpass(float in, float cutoffHz, float resonance) {
    const float sr = static_cast<float>(sampleRate_);
    float fc = std::clamp(cutoffHz, 30.0f, sr * 0.4f);
    // One-pole coefficient, more accurate than the linear approx at high fc.
    float a = 1.0f - std::exp(-2.0f * 3.14159265f * fc / sr);
    if (a > 0.9f) a = 0.9f;
    const float fb = resonance * 4.0f; // 0..3.8, below self-oscillation with drive bounded
    // Saturate the feedback path (cheap rational tanh, hard-limited at +-1).
    // With a linear feedback the loop is unstable at high cutoff + high
    // resonance (unit delay, one-pole coefficient up to 0.9) and the state
    // diverges to inf/NaN. Bounded feedback keeps |x| <= |in| + fb, and every
    // pole is a convex average of x, so the whole ladder stays bounded.
    const float y = ladder_[kPoles - 1];
    const float fbSat = (y >= 3.0f) ? 1.0f : (y <= -3.0f) ? -1.0f : y * (27.0f + y * y) / (27.0f + 9.0f * y * y);
    float x = in - fb * fbSat;
    for (unsigned int p = 0; p < kPoles; ++p) {
        ladder_[p] += a * (x - ladder_[p]);
        x = ladder_[p];
    }
    const float comp = 1.0f / (1.0f + 0.5f * fb); // tame the resonance peak
    return x * comp;
}

void LadderMonoEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    if (stackSize_ == 0 && !ampEnv_.active()) return;

    const int wave = static_cast<int>(std::lround(params_.getReal(ladder_param::kWave)));
    const float oscMix = params_.getReal(ladder_param::kOscMix);
    const float subMix = params_.getReal(ladder_param::kSub);
    const float baseCutoff = params_.getReal(ladder_param::kCutoff);
    const float filtEnvAmt = params_.getReal(ladder_param::kFiltEnv);
    const float kTrack = params_.getReal(ladder_param::kKTrack);
    const float bendSt = pitchBend_ / 8192.0f * 2.0f; // +/-2 st, preserved
    const float sr = static_cast<float>(sampleRate_);
    const float vibInc = 5.5f / sr;
    const float vibRampInc = 1.0f / (0.4f * sr);

    for (unsigned int i = 0; i < frames; ++i) {
        const float cutScale = 0.15f + 1.85f * smCutoff_.process();
        const float reso = smResonance_.process();
        const float driveAmt = smDrive_.process();
        const float glide = smGlide_.process();

        if (glide > 0.0001f && targetFreq_ > 0.0f) {
            float k = 1.0f - std::exp(-1.0f / (glide * sr));
            currentFreq_ += (targetFreq_ - currentFreq_) * k;
        } else if (targetFreq_ > 0.0f) {
            currentFreq_ = targetFreq_;
        }

        vibratoPhase_ += vibInc;
        if (vibratoPhase_ >= 1.0f) vibratoPhase_ -= 1.0f;
        if (vibratoRamp_ < 1.0f) vibratoRamp_ += vibRampInc;
        // CC 1 vibrato: up to +/-0.5 st at full wheel, delayed after note-on.
        float vibSt = modWheel_ * vibratoRamp_ * 0.5f * std::sin(2.0f * 3.14159265f * vibratoPhase_);

        float freq = currentFreq_ * std::pow(2.0f, (bendSt + vibSt) / 12.0f);
        if (freq < 1.0f) freq = 1.0f;
        if (freq > sr * 0.45f) freq = sr * 0.45f;
        oscA_.setFrequency(freq);
        oscB_.setFrequency(freq);
        oscC_.setFrequency(freq * 1.007f); // ~12 cents detuned third
        sub_.setFrequency(freq * 0.5f);
        oscA_.setWaveform(OscWaveform::Saw);
        oscB_.setWaveform(OscWaveform::Square);
        oscB_.setPulseWidth(0.5f);
        oscC_.setWaveform(OscWaveform::Saw);

        float saw = oscA_.processSample();
        float pls = oscB_.processSample();
        float src;
        switch (wave) {
        case 0: src = saw; break;
        case 1: src = pls; break;
        case 3: { // DETUNE: two saws + pulse, bounded
            float det = oscC_.processSample();
            src = 0.45f * (saw + det) + 0.4f * pls;
            break;
        }
        default: src = (1.0f - oscMix) * saw + oscMix * pls; break; // SAW+PLS
        }
        if (subMix > 0.0f) src += subMix * 0.6f * sub_.processSample();

        const float amp = ampEnv_.process();
        const float fe = filtEnv_.process();
        // Keyboard tracking around C4 (note 60): +-2 octaves at full KTRACK.
        const int topNote = stackSize_ > 0 ? noteStack_[stackSize_ - 1] : 60;
        const float kt = (topNote - 60) / 24.0f; // -2.5 .. +2.5 octaves-ish
        float cut = baseCutoff * cutScale * (1.0f + 5.0f * filtEnvAmt * fe) *
                    std::pow(2.0f, kTrack * kt * 0.5f);
        // Drive shapes the mixer input; the ladder's tanh-bounded feedback
        // keeps the output finite at any resonance/drive combination.
        float driven = std::tanh(src * (1.0f + 3.0f * driveAmt));
        float out = ladderLowpass(driven, cut, reso) * amp * velocity_ * masterVolume_;
        buf[i] += std::clamp(out, -1.0f, 1.0f);
    }

    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += buf[i];
        right[i] += buf[i];
    }
}

} // namespace zero
