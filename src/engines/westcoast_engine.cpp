#include "engines/westcoast_engine.h"

#include "dsp/oscillator.h"
#include "dsp/wavefolder.h"

#include <algorithm>
#include <cmath>

namespace zero {

WestCoastEngine::WestCoastEngine() : voices_(1) {
    info_.id = "westcoast";
    info_.name = "COMPLEX OSCILLATOR"; // descriptive display name; engine id unchanged
    info_.version = "0.2.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::Other;
    info_.maxVoices = 1; // mono first delivery; validated before polyphony
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    params_.define({wc_param::kWave, "WAVE", ParameterType::Enumerated, 0.0f, 2.0f, 0.0f, "",
                    {"SINE", "TRI", "SAW"}});
    params_.define({wc_param::kCutoff, "CUTOFF", ParameterType::Continuous, 100.0f, 8000.0f, 1400.0f, "Hz"});
    params_.define({wc_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({wc_param::kLfoRate, "LFO RATE", ParameterType::Continuous, 0.1f, 12.0f, 4.0f, "Hz"});
    params_.define({wc_param::kLfoDepth, "LFO DEPTH", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({wc_param::kModIndex, "MOD INDEX", ParameterType::Continuous, 0.0f, 8.0f, 1.5f, ""});
    params_.define({wc_param::kMacroFold, "FOLD", ParameterType::Continuous, 1.0f, 8.0f, 1.0f, "x"});
    params_.define({wc_param::kMacroRatio, "RATIO", ParameterType::Continuous, 0.25f, 8.0f, 1.0f, "x"});
    params_.define({wc_param::kMacroStrike, "STRIKE", ParameterType::Continuous, 0.0f, 1.0f, 0.3f, ""});
    params_.define({wc_param::kMacroDecay, "DECAY", ParameterType::Continuous, 0.01f, 2.0f, 0.18f, "s"});
}

bool WestCoastEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(1);
    lpgEnv_.setSampleRate(sampleRate);
    lpg_.setSampleRate(sampleRate);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    for (OnePoleSmoother* s : {&smFold_, &smRatio_, &smStrike_, &smDecay_, &smCutoff_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.01f); // 10 ms smoothing: automation click-free
    }
    smFold_.reset(params_.getReal(wc_param::kMacroFold));
    smRatio_.reset(params_.getReal(wc_param::kMacroRatio));
    smStrike_.reset(params_.getReal(wc_param::kMacroStrike));
    smDecay_.reset(params_.getReal(wc_param::kMacroDecay));
    smCutoff_.reset(params_.getReal(wc_param::kCutoff));
    masterVolume_ = params_.getReal(wc_param::kVolume);
    return true;
}

void WestCoastEngine::reset() {
    voices_.allSoundOff();
    lpgEnv_.reset();
    lpg_.reset();
    strike_ = 0.0f;
    note_ = -1;
}

float WestCoastEngine::noteFrequency() const {
    float bendSt = pitchBend_ / 8192.0f * 2.0f;
    return baseFreq_ * std::pow(2.0f, bendSt / 12.0f);
}

float WestCoastEngine::carrierSample(float mod) const {
    // PM: modulator adds to carrier phase (in cycles).
    float ph = carPhase_ + mod;
    ph -= std::floor(ph);
    const int wave = static_cast<int>(std::round(params_.getReal(wc_param::kWave)));
    switch (wave) {
    case 1: return ph < 0.5f ? ph * 4.0f - 1.0f : 3.0f - ph * 4.0f; // tri
    case 2: return 2.0f * ph - 1.0f;                                 // saw (naive, pre-fold)
    default: return std::sin(2.0f * 3.14159265f * ph);               // sine
    }
}

void WestCoastEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot < 0) return;
    note_ = note;
    velocity_ = velocity;
    baseFreq_ = static_cast<float>(noteToFrequency(note));
    carPhase_ = 0.0f;
    modPhase_ = 0.0f;
    lpgEnv_.setAttack(0.001f);
    lpgEnv_.setDecay(params_.getReal(wc_param::kMacroDecay));
    lpgEnv_.setSustain(0.0f); // LPG: plucked, decays to zero
    lpgEnv_.setRelease(0.05f);
    lpgEnv_.noteOn();
    // Strike: short pulse on top of the LPG envelope.
    strike_ = params_.getReal(wc_param::kMacroStrike);
    strikeDecay_ = std::exp(-1.0f / (0.008f * static_cast<float>(sampleRate_))); // ~8 ms pulse
}

void WestCoastEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    if (note == note_) {
        voices_.noteOff(note);
        lpgEnv_.noteOff();
    }
}

void WestCoastEngine::handleEvent(const MidiEvent& event) {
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
            setParameter(event.data1, event.data2 / 127.0f); // CC21..24 -> macros
        break;
    default:
        break;
    }
}

void WestCoastEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    // Push macro targets into the smoothers (applied per sample).
    switch (id) {
    case wc_param::kMacroFold: smFold_.setTarget(params_.getReal(id)); break;
    case wc_param::kMacroRatio: smRatio_.setTarget(params_.getReal(id)); break;
    case wc_param::kMacroStrike: smStrike_.setTarget(params_.getReal(id)); break;
    case wc_param::kMacroDecay: smDecay_.setTarget(params_.getReal(id)); break;
    case wc_param::kCutoff: smCutoff_.setTarget(params_.getReal(id)); break;
    case wc_param::kVolume: masterVolume_ = params_.getReal(id); break;
    default: break;
    }
}

float WestCoastEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void WestCoastEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    // The single LPG voice has finished: free released slots so the engine goes
    // idle (activeVoiceCount() -> 0, no per-sample DSP until the next note).
    if (!lpgEnv_.active() && strike_ <= 1e-4f) {
        for (unsigned int s = 0; s < voices_.maxVoices(); ++s) {
            VoiceSlot& slot = voices_.slot(s);
            if (slot.releasing && !slot.sustaining) slot.releasing = false;
        }
    }
    const bool active = voices_.activeCount() > 0 || lpgEnv_.active() || strike_ > 1e-4f;
    if (!active) {
        for (unsigned int i = 0; i < frames; ++i) {
            left[i] += 0.0f;
            right[i] += 0.0f;
        }
        return;
    }

    const float carFreq = noteFrequency();
    const float lfoRate = params_.getReal(wc_param::kLfoRate);
    const float lfoDepth = params_.getReal(wc_param::kLfoDepth);
    const float lfoInc = lfoRate / static_cast<float>(sampleRate_);
    const float baseIndex = params_.getReal(wc_param::kModIndex);

    for (unsigned int i = 0; i < frames; ++i) {
        // Smooth macro movement (per sample, block-independent).
        float foldDrive = smFold_.process();
        float ratio = smRatio_.process();
        float strikeAmt = smStrike_.process();
        float decayT = smDecay_.process();
        (void)decayT;
        float cutoff = smCutoff_.process();

        // LFO -> fold drive (musical modulation target).
        lfoPhase_ += lfoInc;
        if (lfoPhase_ >= 1.0f) lfoPhase_ -= 1.0f;
        float lfo = std::sin(2.0f * 3.14159265f * lfoPhase_);
        float drive = std::max(1.0f, foldDrive * (1.0f + 0.5f * lfoDepth * lfo));

        // Modulator (sine) at ratio * carrier freq; velocity adds index (timbre).
        float modFreq = carFreq * ratio;
        modPhase_ += modFreq / static_cast<float>(sampleRate_);
        if (modPhase_ >= 1.0f) modPhase_ -= 1.0f;
        float mod = std::sin(2.0f * 3.14159265f * modPhase_);
        float index = baseIndex * (0.25f + 1.5f * velocity_); // velocity -> brightness

        // Carrier with PM, then wavefolder.
        carPhase_ += carFreq / static_cast<float>(sampleRate_);
        if (carPhase_ >= 1.0f) carPhase_ -= std::floor(carPhase_);
        float s = carrierSample(mod * index * 0.25f);
        float folded = softclip(wavefold(s, drive));

        // LPG: envelope closes volume and brightness (cutoff) together.
        float env = lpgEnv_.process();
        if (strike_ > 1e-4f) {
            env += strike_ * strikeAmt;
            strike_ *= strikeDecay_;
        }
        env = std::clamp(env, 0.0f, 1.0f);
        float cut = std::clamp(cutoff * (0.05f + 3.0f * env), 40.0f,
                               static_cast<float>(sampleRate_) * 0.45f);
        lpg_.setCutoff(cut);
        lpg_.setResonance(0.08f);
        float out = std::clamp(lpg_.processLowpass(folded) * env * velocity_ * masterVolume_, -0.98f, 0.98f);
        buf[i] += out;
    }

    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += buf[i];
        right[i] += buf[i]; // mono voice: same signal both channels
    }
}

} // namespace zero
