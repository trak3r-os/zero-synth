#include "engines/digital_engine.h"

#include "dsp/oscillator.h"
#include "dsp/wavefolder.h"

#include <algorithm>
#include <cmath>

namespace zero {

namespace {
// Own vowel formant tables (F1,F2,F3 in Hz) for A E I O U — original
// approximation based on classic average formant values.
constexpr float kVowels[5][3] = {
    {730, 1090, 2440}, // A
    {530, 1840, 2480}, // E
    {270, 2250, 2900}, // I
    {450, 800, 2830},  // O (close variant)
    {300, 870, 2240},  // U
};
constexpr float kVowelGain[5][3] = {
    {1.0f, 0.5f, 0.25f},
    {1.0f, 0.6f, 0.3f},
    {1.0f, 0.7f, 0.35f},
    {1.0f, 0.45f, 0.2f},
    {1.0f, 0.5f, 0.22f},
};
} // namespace

DigitalEngine::DigitalEngine() : voices_(1) {
    info_.id = "digital";
    info_.name = "DIGITAL";
    info_.version = "0.2.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::Other;
    info_.maxVoices = 1; // mono: one phase/note/envelope/filter bank
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    params_.define({dig_param::kModel, "MODEL", ParameterType::Enumerated, 0.0f, 1.0f, 0.0f, "",
                    {"FORMANT", "WAVETABLE"}});
    params_.define({dig_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({dig_param::kExcitation, "BRIGHT", ParameterType::Continuous, 200.0f, 10000.0f, 3000.0f, "Hz"});
    params_.define({dig_param::kMacroVowel, "VOWEL", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({dig_param::kMacroStrike, "STRIKE", ParameterType::Continuous, 0.0f, 1.0f, 0.4f, ""});
    params_.define({dig_param::kMacroDecay, "DECAY", ParameterType::Continuous, 0.02f, 2.0f, 0.3f, "s"});
    params_.define({dig_param::kMacroReson, "RESON", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, ""});
}

void DigitalEngine::buildTables() {
    // Table 0: sine. 1: triangle. 2: band-limited saw (10 harmonics).
    // 3: band-limited pulse (7 odd harmonics). All original, generated.
    for (unsigned int t = 0; t < kNumTables; ++t) {
        for (unsigned int i = 0; i < kTableSize; ++i) {
            float ph = static_cast<float>(i) / kTableSize;
            float s = 0.0f;
            switch (t) {
            case 0:
                s = std::sin(2.0f * 3.14159265f * ph);
                break;
            case 1:
                s = ph < 0.5f ? ph * 4.0f - 1.0f : 3.0f - ph * 4.0f;
                break;
            case 2:
                for (int h = 1; h <= 10; ++h) s += std::sin(2.0f * 3.14159265f * h * ph) / h;
                s *= 0.63f; // normalize approx
                break;
            case 3:
                for (int h = 1; h <= 7; h += 2) s += std::sin(2.0f * 3.14159265f * h * ph) / h;
                s *= 0.85f;
                break;
            }
            tables_[t][i] = s;
        }
    }
}

bool DigitalEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(info_.maxVoices);
    buildTables();
    ampEnv_.setSampleRate(sampleRate);
    excFilter_.setSampleRate(sampleRate);
    for (auto& f : formants_) f.setSampleRate(sampleRate);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    for (OnePoleSmoother* s : {&smVowel_, &smStrike_, &smDecay_, &smReson_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.01f);
    }
    smVowel_.reset(params_.getReal(dig_param::kMacroVowel));
    smStrike_.reset(params_.getReal(dig_param::kMacroStrike));
    smDecay_.reset(params_.getReal(dig_param::kMacroDecay));
    smReson_.reset(params_.getReal(dig_param::kMacroReson));
    masterVolume_ = params_.getReal(dig_param::kVolume);
    return true;
}

void DigitalEngine::reset() {
    voices_.allSoundOff();
    ampEnv_.reset();
    for (auto& f : formants_) f.reset();
    excFilter_.reset();
    dcX_ = dcY_ = 0.0f;
    note_ = -1;
}

float DigitalEngine::noteFrequency() const {
    float bendSt = pitchBend_ / 8192.0f * 2.0f;
    return baseFreq_ * std::pow(2.0f, bendSt / 12.0f);
}

float DigitalEngine::wavetableSample(float morph) const {
    // morph 0..(kNumTables-1), linear interpolation between adjacent tables.
    float m = std::clamp(morph, 0.0f, kNumTables - 1.0f);
    unsigned int t0 = static_cast<unsigned int>(m);
    unsigned int t1 = std::min(t0 + 1, kNumTables - 1);
    float frac = m - t0;
    float ph = phase_ * kTableSize;
    unsigned int i0 = static_cast<unsigned int>(ph) % kTableSize;
    unsigned int i1 = (i0 + 1) % kTableSize;
    float f = ph - std::floor(ph);
    float a = tables_[t0][i0] * (1.0f - f) + tables_[t0][i1] * f;
    float b = tables_[t1][i0] * (1.0f - f) + tables_[t1][i1] * f;
    return a * (1.0f - frac) + b * frac;
}

float DigitalEngine::formantSample(float exc, float vowel, float reson) {
    // 3 parallel band-pass resonators (SVF band stage) at the interpolated
    // vowel formant frequencies; summed gain is normalized so the output
    // stays near excitation level regardless of vowel or resonance.
    float v = std::clamp(vowel * 4.0f, 0.0f, 4.0f);
    unsigned int v0 = static_cast<unsigned int>(v);
    unsigned int v1 = std::min(v0 + 1, 4u);
    float vf = v - v0;
    float out = 0.0f, gainSum = 0.0f;
    for (unsigned int fIdx = 0; fIdx < 3; ++fIdx) {
        float f0 = kVowels[v0][fIdx] * (1.0f - vf) + kVowels[v1][fIdx] * vf;
        float g0 = kVowelGain[v0][fIdx] * (1.0f - vf) + kVowelGain[v1][fIdx] * vf;
        StateVariableFilter& flt = formants_[fIdx];
        flt.setCutoff(std::clamp(f0, 80.0f, static_cast<float>(sampleRate_) * 0.4f));
        // Keep damping q >= 0.5 (resonance <= 0.5) so the band-pass peak
        // stays bounded (band gain ~ 1/(2q) at center).
        flt.setResonance(std::clamp(0.5f - 0.35f * reson, 0.0f, 0.5f));
        float bp = flt.processBandpass(exc);
        out += bp * g0;
        gainSum += g0;
    }
    // Normalize by the vowel gain sum: output stays near excitation level.
    return out / std::max(gainSum, 1e-3f) * 0.5f;
}

void DigitalEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot < 0) return;
    note_ = note;
    velocity_ = velocity;
    baseFreq_ = static_cast<float>(noteToFrequency(note));
    phase_ = 0.0f;
    ampEnv_.setAttack(0.002f);
    // DECAY is applied here, at the next trigger — a held note keeps its
    // original decay (documented behavior; the UI macro updates on retrigger).
    ampEnv_.setDecay(params_.getReal(dig_param::kMacroDecay));
    ampEnv_.setSustain(0.0f);
    ampEnv_.setRelease(0.06f);
    ampEnv_.noteOn();
}

void DigitalEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    if (note == note_) {
        voices_.noteOff(note);
        ampEnv_.noteOff();
    }
}

void DigitalEngine::handleEvent(const MidiEvent& event) {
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

void DigitalEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    switch (id) {
    case dig_param::kMacroVowel: smVowel_.setTarget(params_.getReal(id)); break;
    case dig_param::kMacroStrike: smStrike_.setTarget(params_.getReal(id)); break;
    case dig_param::kMacroDecay: smDecay_.setTarget(params_.getReal(id)); break;
    case dig_param::kMacroReson: smReson_.setTarget(params_.getReal(id)); break;
    case dig_param::kVolume: masterVolume_ = params_.getReal(id); break;
    default: break;
    }
}

float DigitalEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void DigitalEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    if (voices_.activeCount() == 0 && !ampEnv_.active()) return;

    const int model = static_cast<int>(std::round(params_.getReal(dig_param::kModel)));
    const float freq = noteFrequency();
    const float inc = freq / static_cast<float>(sampleRate_);
    const float brightBase = params_.getReal(dig_param::kExcitation);

    for (unsigned int i = 0; i < frames; ++i) {
        float vowel = smVowel_.process();
        float strike = smStrike_.process();
        float decayT = smDecay_.process();
        (void)decayT;
        float reson = smReson_.process();

        // Excitation: band-limited-ish saw via polyBLEP osc, brightness by
        // velocity + strike macro.
        phase_ += inc;
        if (phase_ >= 1.0f) phase_ -= 1.0f;
        float cut = std::clamp(brightBase * (0.3f + 1.2f * velocity_ + strike), 100.0f,
                               static_cast<float>(sampleRate_) * 0.45f);
        excFilter_.setCutoff(cut);
        excFilter_.setResonance(0.1f);
        float saw = 2.0f * phase_ - 1.0f;
        float exc = excFilter_.processLowpass(saw);

        float s;
        if (model == 1) {
            float morph = vowel * (kNumTables - 1);
            s = wavetableSample(morph);
            // RESON macro drives the wavetable through the West Coast folder.
            s = softclip(wavefold(s, 1.0f + reson * 6.0f));
            // y[n] = x[n] - x[n-1] + R*y[n-1], R from a ~10 Hz corner.
            const float dcR = 1.0f - 2.0f * 3.14159265f * 10.0f / static_cast<float>(sampleRate_);
            const float dcOut = s - dcX_ + dcR * dcY_;
            dcX_ = s;
            dcY_ = dcOut;
            s = dcOut;
        } else {
            s = formantSample(exc, vowel, reson);
        }

        float env = ampEnv_.process();
        buf[i] += std::clamp(s * env * velocity_ * masterVolume_, -0.98f, 0.98f);
    }

    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += buf[i];
        right[i] += buf[i];
    }

    if (!ampEnv_.active()) {
        voices_.allNotesOff();
        note_ = -1;
    }
}

} // namespace zero
