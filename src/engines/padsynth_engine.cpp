#include "engines/padsynth_engine.h"

#include "dsp/oscillator.h"

#include <algorithm>
#include <cmath>

namespace zero {

namespace {
struct SplitMix32 {
    std::uint32_t s;
    explicit SplitMix32(std::uint32_t seed) : s(seed) {}
    std::uint32_t next() {
        s += 0x9E3779B9u;
        std::uint32_t z = s;
        z = (z ^ (z >> 16)) * 0x21F0AAADu;
        z = (z ^ (z >> 15)) * 0x735A2D97u;
        return z ^ (z >> 15);
    }
    float uniform() { return (next() >> 8) / 16777216.0f; }
};
} // namespace

PadsynthEngine::PadsynthEngine() {
    info_.id = "padsynth";
    info_.name = "SPECTRAL PAD";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::Wavetable;
    info_.maxVoices = kMaxVoices;
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    static const char* kProfiles[6] = {"STEady", "WIDE", "SPARSE", "VOCAL", "BELLISH", "DARK"};
    params_.define({pad_param::kSeedA, "PROFILE A", ParameterType::Enumerated, 0.0f, 5.0f, 0.0f, "",
                    {kProfiles[0], kProfiles[1], kProfiles[2], kProfiles[3], kProfiles[4], kProfiles[5]}});
    params_.define({pad_param::kSeedB, "PROFILE B", ParameterType::Enumerated, 0.0f, 5.0f, 3.0f, "",
                    {kProfiles[0], kProfiles[1], kProfiles[2], kProfiles[3], kProfiles[4], kProfiles[5]}});
    params_.define({pad_param::kRolloff, "ROLLOFF", ParameterType::Continuous, 0.0f, 1.0f, 0.6f, ""});
    params_.define({pad_param::kAttack, "ATTACK", ParameterType::Continuous, 0.005f, 4.0f, 0.4f, "s"});
    params_.define({pad_param::kDecay, "DECAY", ParameterType::Continuous, 0.05f, 4.0f, 1.0f, "s"});
    params_.define({pad_param::kSustain, "SUSTAIN", ParameterType::Continuous, 0.0f, 1.0f, 0.9f, ""});
    params_.define({pad_param::kRelease, "RELEASE", ParameterType::Continuous, 0.05f, 4.0f, 1.2f, "s"});
    params_.define({pad_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({pad_param::kDetune, "DETUNE", ParameterType::Continuous, 0.0f, 20.0f, 6.0f, "ct"});
    params_.define({pad_param::kMacroMorph, "MORPH", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({pad_param::kMacroBright, "BRIGHT", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({pad_param::kMacroSpread, "SPREAD", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, ""});
    params_.define({pad_param::kMacroRelease, "RELEASE", ParameterType::Continuous, 0.0f, 1.0f, 0.3f, ""});
}

// PADsynth-style table: harmonic amplitudes = base rolloff * seeded spread,
// inverse DFT into a loop table (band-limited by construction: only
// kHarmonics partials exist). Deterministic per seed.
void PadsynthEngine::buildTables() {
    const float rolloff = params_.getReal(pad_param::kRolloff);
    const int seedA = static_cast<int>(std::lround(params_.getReal(pad_param::kSeedA)));
    const int seedB = static_cast<int>(std::lround(params_.getReal(pad_param::kSeedB)));
    const int seeds[2] = {seedA, seedB};
    for (int p = 0; p < 2; ++p) {
        SplitMix32 rng(0x5EEDu + static_cast<std::uint32_t>(seeds[p]) * 104729u);
        // Profile character: per-seed base curve and spread amount.
        const float curve = 0.5f + 0.5f * rng.uniform();      // rolloff exponent character
        const float spreadAmt = 0.3f + 0.7f * rng.uniform();  // stochastic spread depth
        // Smoothed random spread per harmonic (neighboring partials correlate).
        float harm[kHarmonics + 1];
        float prev = 1.0f;
        for (unsigned int h = 1; h <= kHarmonics; ++h) {
            float base = std::pow(static_cast<float>(h), -(0.5f + 1.5f * rolloff * curve));
            float r = 1.0f - spreadAmt * (0.5f + 0.5f * std::sin(6.2831853f * rng.uniform()));
            prev = prev * 0.6f + (base * r) * 0.4f; // smooth the spread
            harm[h] = prev;
        }
        auto& tab = tables_[p];
        for (unsigned int i = 0; i < kTableLen; ++i) {
            float s = 0.0f;
            for (unsigned int h = 1; h <= kHarmonics; ++h)
                s += harm[h] * std::sin(2.0f * 3.14159265f * h * i / kTableLen);
            tab[i] = s;
        }
        float peak = 0.0f;
        for (float x : tab) peak = std::max(peak, std::fabs(x));
        if (peak > 1e-6f)
            for (float& x : tab) x = 0.9f * x / peak;
    }
}

bool PadsynthEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    voiceGain_.setSampleRate(sampleRate);
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(kMaxVoices);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    buildTables(); // patch preparation, off the audio thread
    for (auto& v : dspVoices_) {
        v.env.setSampleRate(sampleRate);
        v.env.setAttack(params_.getReal(pad_param::kAttack));
        v.env.setDecay(params_.getReal(pad_param::kDecay));
        v.env.setSustain(params_.getReal(pad_param::kSustain));
        v.env.setRelease(params_.getReal(pad_param::kRelease));
    }
    for (OnePoleSmoother* s : {&smMorph_, &smBright_, &smSpread_, &smRelease_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.02f);
    }
    smMorph_.reset(params_.getReal(pad_param::kMacroMorph));
    smBright_.reset(params_.getReal(pad_param::kMacroBright));
    smSpread_.reset(params_.getReal(pad_param::kMacroSpread));
    smRelease_.reset(params_.getReal(pad_param::kMacroRelease));
    masterVolume_ = params_.getReal(pad_param::kVolume);
    reset();
    return true;
}

void PadsynthEngine::reset() {
    voices_.allSoundOff();
    voiceGain_.reset();
    for (auto& v : dspVoices_) {
        v.env.reset();
        v.phase = 0.0f;
        v.lpL = v.lpR = 0.0f;
    }
}

float PadsynthEngine::readTable(const std::array<float, kTableLen>& tab, float phase) const {
    float p = phase - std::floor(phase);
    float pos = p * kTableLen;
    unsigned int i0 = static_cast<unsigned int>(pos) % kTableLen;
    unsigned int i1 = (i0 + 1) % kTableLen;
    float frac = pos - std::floor(pos);
    return tab[i0] + frac * (tab[i1] - tab[i0]);
}

void PadsynthEngine::startVoice(unsigned int slot, int note, float velocity) {
    Voice& v = dspVoices_[slot];
    v.baseFreq = static_cast<float>(noteToFrequency(note));
    v.velocity = velocity;
    v.phase = 0.0f;
    v.lpL = v.lpR = 0.0f;
    v.env.setAttack(params_.getReal(pad_param::kAttack));
    v.env.setDecay(params_.getReal(pad_param::kDecay));
    v.env.setSustain(params_.getReal(pad_param::kSustain));
    v.env.setRelease(0.05f + params_.getReal(pad_param::kMacroRelease) * 3.95f);
    v.env.noteOn();
}

void PadsynthEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot >= 0) startVoice(static_cast<unsigned int>(slot), note, velocity);
}

void PadsynthEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    int slot = voices_.noteOff(note);
    if (slot < 0) return;
    if (!voices_.slot(static_cast<unsigned int>(slot)).sustaining)
        dspVoices_[static_cast<unsigned int>(slot)].env.noteOff();
}

void PadsynthEngine::handleEvent(const MidiEvent& event) {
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
                    if (voices_.slot(i).releasing)
                        dspVoices_[i].env.noteOff();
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

void PadsynthEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    switch (id) {
    case pad_param::kMacroMorph: smMorph_.setTarget(params_.getReal(id)); break;
    case pad_param::kMacroBright: smBright_.setTarget(params_.getReal(id)); break;
    case pad_param::kMacroSpread: smSpread_.setTarget(params_.getReal(id)); break;
    case pad_param::kMacroRelease:
        smRelease_.setTarget(params_.getReal(id));
        for (auto& v : dspVoices_)
            v.env.setRelease(0.05f + params_.getReal(id) * 3.95f);
        break;
    case pad_param::kVolume: masterVolume_ = params_.getReal(id); break;
    case pad_param::kSeedA:
    case pad_param::kSeedB:
    case pad_param::kRolloff:
        buildTables(); // patch preparation on the control thread
        break;
    case pad_param::kAttack:
        for (auto& v : dspVoices_) v.env.setAttack(params_.getReal(id));
        break;
    case pad_param::kDecay:
        for (auto& v : dspVoices_) v.env.setDecay(params_.getReal(id));
        break;
    case pad_param::kSustain:
        for (auto& v : dspVoices_) v.env.setSustain(params_.getReal(id));
        break;
    default: break;
    }
}

float PadsynthEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void PadsynthEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());

    const float baseDetune = params_.getReal(pad_param::kDetune);
    const float bendSt = pitchBend_ / 8192.0f * 2.0f;
    const float sr = static_cast<float>(sampleRate_);

    for (unsigned int i = 0; i < frames; ++i) {
        const float morph = smMorph_.process();
        const float brightScale = 0.08f + 1.92f * smBright_.process();
        const float spread = smSpread_.process();
        (void)smRelease_.process();
        // Live brightness: one-pole low-pass per channel.
        const float brightHz = std::clamp(12000.0f * brightScale, 150.0f, sr * 0.45f);
        const float lpCoeff = 1.0f - std::exp(-2.0f * 3.14159265f * brightHz / sr);
        // Stereo width: L/R readers detuned by +-spread * baseDetune cents.
        const float detCents = spread * baseDetune;
        const float ratioL = std::pow(2.0f, -detCents / 1200.0f);
        const float ratioR = std::pow(2.0f, detCents / 1200.0f);

        float mixL = 0.0f, mixR = 0.0f;
        unsigned int act = 0;
        for (unsigned int s = 0; s < kMaxVoices; ++s) {
            const VoiceSlot& slot = voices_.slot(s);
            if (slot.active || slot.sustaining || slot.releasing) ++act;
        }
        const float voiceGain = voiceGain_.next(act);

        for (unsigned int s = 0; s < kMaxVoices; ++s) {
            const VoiceSlot& slot = voices_.slot(s);
            if (!slot.active && !slot.sustaining && !slot.releasing) continue;
            Voice& v = dspVoices_[s];
            const float freq = v.baseFreq * std::pow(2.0f, bendSt / 12.0f);
            const float inc = freq / sr;
            // Live morph between the two prepared profiles.
            const float e = v.env.process() * v.velocity;
            // Detune the L/R readers (phase scaling) for stereo width.
            const float sL = (1.0f - morph) * readTable(tables_[0], v.phase * ratioL) +
                             morph * readTable(tables_[1], v.phase * ratioL);
            const float sR = (1.0f - morph) * readTable(tables_[0], v.phase * ratioR) +
                             morph * readTable(tables_[1], v.phase * ratioR);
            v.lpL += lpCoeff * (sL - v.lpL);
            v.lpR += lpCoeff * (sR - v.lpR);
            mixL += voiceGain * v.lpL * e;
            mixR += voiceGain * v.lpR * e;
            v.phase += inc;
            if (!v.env.active() && !slot.active && !slot.sustaining) {
                voices_.slot(s).active = voices_.slot(s).sustaining = voices_.slot(s).releasing = false;
            }
        }
        left[i] += mixL * masterVolume_;
        right[i] += mixR * masterVolume_;
    }
}

} // namespace zero
