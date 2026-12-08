#include "engines/layered_pcm_engine.h"

#include "dsp/oscillator.h"

#include <algorithm>
#include <cmath>

namespace zero {

namespace {
// Deterministic PRNG (splitmix32) for the original sample bank.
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
    float uniform() { return (next() >> 8) / 16777216.0f; } // [0,1)
};
} // namespace

LayeredPcmEngine::LayeredPcmEngine() {
    info_.id = "layered_pcm";
    info_.name = "LAYERED PCM";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::Sampler;
    info_.maxVoices = kMaxVoices;
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    static const char* kTableNames[kTables] = {"STR LO", "STR HI", "VOW A", "VOW O",
                                               "BELL",   "MALLET", "SYN PLS", "AIR"};
    params_.define({pcm_param::kWaveA, "TONE A", ParameterType::Enumerated, 0.0f,
                    static_cast<float>(kTables - 1), 0.0f, "",
                    {kTableNames[0], kTableNames[1], kTableNames[2], kTableNames[3],
                     kTableNames[4], kTableNames[5], kTableNames[6], kTableNames[7]}});
    params_.define({pcm_param::kWaveB, "TONE B", ParameterType::Enumerated, 0.0f,
                    static_cast<float>(kTables - 1), 2.0f, "",
                    {kTableNames[0], kTableNames[1], kTableNames[2], kTableNames[3],
                     kTableNames[4], kTableNames[5], kTableNames[6], kTableNames[7]}});
    params_.define({pcm_param::kBalance, "BALANCE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, ""});
    params_.define({pcm_param::kCentsB, "CENTS B", ParameterType::Continuous, -1200.0f, 1200.0f, 0.0f, "ct"});
    params_.define({pcm_param::kKeyLoB, "KEY LO B", ParameterType::Continuous, 0.0f, 127.0f, 0.0f, ""});
    params_.define({pcm_param::kKeyHiB, "KEY HI B", ParameterType::Continuous, 0.0f, 127.0f, 127.0f, ""});
    params_.define({pcm_param::kVelLoB, "VEL LO B", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({pcm_param::kVelHiB, "VEL HI B", ParameterType::Continuous, 0.0f, 1.0f, 1.0f, ""});
    params_.define({pcm_param::kBright, "BRIGHT", ParameterType::Continuous, 200.0f, 12000.0f,
                    6000.0f, "Hz"});
    params_.define({pcm_param::kAttack, "ATTACK", ParameterType::Continuous, 0.001f, 2.0f, 0.01f, "s"});
    params_.define({pcm_param::kDecay, "DECAY", ParameterType::Continuous, 0.01f, 3.0f, 0.3f, "s"});
    params_.define({pcm_param::kSustain, "SUSTAIN", ParameterType::Continuous, 0.0f, 1.0f, 0.85f, ""});
    params_.define({pcm_param::kRelease, "RELEASE", ParameterType::Continuous, 0.005f, 3.0f, 0.3f, "s"});
    params_.define({pcm_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    params_.define({pcm_param::kMacroBalance, "BALANCE", ParameterType::Continuous, 0.0f, 1.0f, 0.5f, ""});
    params_.define({pcm_param::kMacroBright, "BRIGHT", ParameterType::Continuous, 0.0f, 1.0f, 0.7f, ""});
    params_.define({pcm_param::kMacroAttack, "ATTACK", ParameterType::Continuous, 0.0f, 1.0f, 0.05f, ""});
    params_.define({pcm_param::kMacroRelease, "RELEASE", ParameterType::Continuous, 0.0f, 1.0f, 0.2f, ""});
}

float LayeredPcmEngine::smoothstep(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// Original loop tables, one cycle each, built by additive synthesis (so the
// loops are band-limited) or shaped noise. Peak-normalized.
void LayeredPcmEngine::buildTables() {
    for (unsigned int t = 0; t < kTables; ++t) {
        auto& tab = tables_[t];
        tab.fill(0.0f);
        SplitMix32 rng(0xC0FFEEu + t * 7919u);
        switch (t) {
        case 0: // STR LO: soft string, harmonics 1..12 at 1/h
        case 1: { // STR HI: brighter string, 1..24 at 1/h^1.2
            const int n = t == 0 ? 12 : 24;
            const float p = t == 0 ? 1.0f : 1.2f;
            for (int h = 1; h <= n; ++h)
                for (unsigned int i = 0; i < kTableLen; ++i)
                    tab[i] += (1.0f / std::pow(static_cast<float>(h), p)) *
                              std::sin(2.0f * 3.14159265f * h * i / kTableLen);
            break;
        }
        case 2: // VOW A "ah": formants 730 / 1090 / 2440 Hz over a glottal pulse
        case 3: { // VOW O "oh": formants 400 / 800 / 2400
            const float fA[3] = {730.0f, 1090.0f, 2440.0f};
            const float fO[3] = {400.0f, 800.0f, 2400.0f};
            const float* f = t == 2 ? fA : fO;
            const float bw[3] = {90.0f, 110.0f, 160.0f};
            for (int h = 1; h <= 48; ++h) {
                float fh = 110.0f * h; // ~A2 glottal source
                float amp = 0.0f;
                for (int k = 0; k < 3; ++k) {
                    float d = (fh - f[k]) / bw[k];
                    amp += std::exp(-d * d);
                }
                for (unsigned int i = 0; i < kTableLen; ++i)
                    tab[i] += amp * std::sin(2.0f * 3.14159265f * h * i / kTableLen);
            }
            break;
        }
        case 4: // BELL: inharmonic partials
            for (auto [ratio, amp] : {std::pair{1.0f, 1.0f}, {2.76f, 0.5f}, {5.40f, 0.28f}, {8.93f, 0.12f}})
                for (unsigned int i = 0; i < kTableLen; ++i)
                    tab[i] += amp * std::sin(2.0f * 3.14159265f * ratio * i / kTableLen);
            break;
        case 5: // MALLET: marimba-like 1 / 3.98 / 9.2
            for (auto [ratio, amp] : {std::pair{1.0f, 1.0f}, {3.98f, 0.35f}, {9.2f, 0.08f}})
                for (unsigned int i = 0; i < kTableLen; ++i)
                    tab[i] += amp * std::sin(2.0f * 3.14159265f * ratio * i / kTableLen);
            break;
        case 6: // SYN PLS: 30 % pulse wave harmonics
            for (int h = 1; h <= 32; ++h) {
                float amp = std::sin(3.14159265f * h * 0.3f) / h; // pulse spectrum
                for (unsigned int i = 0; i < kTableLen; ++i)
                    tab[i] += amp * std::sin(2.0f * 3.14159265f * h * i / kTableLen);
            }
            break;
        default: { // AIR: band-shaped noise loop with a crossfaded seam
            std::array<float, kTableLen> raw;
            for (auto& x : raw) x = rng.uniform() * 2.0f - 1.0f;
            float b0 = 0.0f, b1 = 0.0f; // crude band emphasis around ~3 kHz
            for (unsigned int i = 0; i < kTableLen; ++i) {
                float x = raw[i];
                b0 += 0.08f * (x - b0);
                b1 += 0.08f * (b0 - b1);
                tab[i] = (b0 - b1) * 4.0f;
            }
            // Crossfade the last 64 samples into the start for a seamless loop.
            for (unsigned int i = 0; i < 64; ++i) {
                float m = static_cast<float>(i) / 64.0f;
                tab[i] = tab[i] * m + tab[kTableLen - 64 + i] * (1.0f - m);
            }
            break;
        }
        }
        float peak = 0.0f;
        for (float x : tab) peak = std::max(peak, std::fabs(x));
        if (peak > 1e-6f)
            for (float& x : tab) x = 0.9f * x / peak;
    }
}

bool LayeredPcmEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    voiceGain_.setSampleRate(sampleRate);
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(kMaxVoices);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    buildTables(); // immutable sample data, prepared off the audio thread
    for (auto& v : dspVoices_) {
        for (Tone* t : {&v.a, &v.b}) {
            t->env.setSampleRate(sampleRate);
            t->env.setAttack(params_.getReal(pcm_param::kAttack));
            t->env.setDecay(params_.getReal(pcm_param::kDecay));
            t->env.setSustain(params_.getReal(pcm_param::kSustain));
            t->env.setRelease(params_.getReal(pcm_param::kRelease));
        }
    }
    for (OnePoleSmoother* s : {&smBalance_, &smBright_, &smAttack_, &smRelease_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.01f);
    }
    smBalance_.reset(params_.getReal(pcm_param::kMacroBalance));
    smBright_.reset(params_.getReal(pcm_param::kMacroBright));
    smAttack_.reset(params_.getReal(pcm_param::kMacroAttack));
    smRelease_.reset(params_.getReal(pcm_param::kMacroRelease));
    masterVolume_ = params_.getReal(pcm_param::kVolume);
    reset();
    return true;
}

void LayeredPcmEngine::reset() {
    voices_.allSoundOff();
    voiceGain_.reset();
    for (auto& v : dspVoices_)
        for (Tone* t : {&v.a, &v.b}) {
            t->env.reset();
            t->lp = 0.0f;
            t->phase = 0.0f;
            t->gain = 0.0f;
        }
}

float LayeredPcmEngine::readTable(unsigned int t, float phase) const {
    const auto& tab = tables_[t];
    float p = phase - std::floor(phase);
    float pos = p * kTableLen;
    unsigned int i0 = static_cast<unsigned int>(pos) % kTableLen;
    unsigned int i1 = (i0 + 1) % kTableLen;
    float frac = pos - std::floor(pos);
    return tab[i0] + frac * (tab[i1] - tab[i0]);
}

void LayeredPcmEngine::startVoice(unsigned int slot, int note, float velocity) {
    Voice& v = dspVoices_[slot];
    v.baseFreq = static_cast<float>(noteToFrequency(note));
    v.velocity = velocity;
    v.note = note;
    const float keyLo = params_.getReal(pcm_param::kKeyLoB);
    const float keyHi = params_.getReal(pcm_param::kKeyHiB);
    const float velLo = params_.getReal(pcm_param::kVelLoB);
    const float velHi = params_.getReal(pcm_param::kVelHiB);
    for (Tone* t : {&v.a, &v.b}) {
        t->phase = 0.0f;
        t->lp = 0.0f;
        t->env.setAttack(params_.getReal(pcm_param::kAttack));
        t->env.setDecay(params_.getReal(pcm_param::kDecay));
        t->env.setSustain(params_.getReal(pcm_param::kSustain));
        t->env.setRelease(params_.getReal(pcm_param::kRelease));
        t->env.noteOn();
    }
    // Tone A: full key/velocity range. Tone B: soft-faded key + velocity ranges.
    v.a.gain = 1.0f;
    const float keyFade = smoothstep((static_cast<float>(note) - keyLo + 4.0f) / 8.0f) *
                          (1.0f - smoothstep((static_cast<float>(note) - keyHi + 4.0f) / 8.0f));
    const float velFade = smoothstep((velocity - velLo) / std::max(0.05f, velHi - velLo));
    v.b.gain = keyFade * velFade;
}

void LayeredPcmEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot >= 0) startVoice(static_cast<unsigned int>(slot), note, velocity);
}

void LayeredPcmEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    int slot = voices_.noteOff(note);
    if (slot < 0) return;
    if (!voices_.slot(static_cast<unsigned int>(slot)).sustaining) {
        dspVoices_[static_cast<unsigned int>(slot)].a.env.noteOff();
        dspVoices_[static_cast<unsigned int>(slot)].b.env.noteOff();
    }
}

void LayeredPcmEngine::handleEvent(const MidiEvent& event) {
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
                        dspVoices_[i].a.env.noteOff();
                        dspVoices_[i].b.env.noteOff();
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

void LayeredPcmEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    switch (id) {
    case pcm_param::kMacroBalance: smBalance_.setTarget(params_.getReal(id)); break;
    case pcm_param::kMacroBright: smBright_.setTarget(params_.getReal(id)); break;
    case pcm_param::kMacroAttack:
        smAttack_.setTarget(params_.getReal(id));
        for (auto& v : dspVoices_)
            for (Tone* t : {&v.a, &v.b}) t->env.setAttack(0.001f + params_.getReal(id) * 2.0f);
        break;
    case pcm_param::kMacroRelease:
        smRelease_.setTarget(params_.getReal(id));
        for (auto& v : dspVoices_)
            for (Tone* t : {&v.a, &v.b})
                t->env.setRelease(0.005f + params_.getReal(id) * 3.0f);
        break;
    case pcm_param::kVolume: masterVolume_ = params_.getReal(id); break;
    default: break;
    }
}

float LayeredPcmEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void LayeredPcmEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());

    const int waveA = static_cast<int>(std::lround(params_.getReal(pcm_param::kWaveA)));
    const int waveB = static_cast<int>(std::lround(params_.getReal(pcm_param::kWaveB)));
    const float centsB = params_.getReal(pcm_param::kCentsB);
    const float baseBright = params_.getReal(pcm_param::kBright);
    const float bendSt = pitchBend_ / 8192.0f * 2.0f;
    const float sr = static_cast<float>(sampleRate_);

    for (unsigned int i = 0; i < frames; ++i) {
        const float bal = smBalance_.process();
        const float brightScale = 0.1f + 1.9f * smBright_.process();
        (void)smAttack_.process();
        (void)smRelease_.process();
        const float brightHz = std::clamp(baseBright * brightScale, 200.0f, sr * 0.45f);
        const float lpCoeff = 1.0f - std::exp(-2.0f * 3.14159265f * brightHz / sr);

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
            const float bendRatio = std::pow(2.0f, bendSt / 12.0f);
            const float incA = v.baseFreq * bendRatio / sr;
            const float incB = v.baseFreq * std::pow(2.0f, (bendSt * 12.0f + centsB) / 144.0f) / sr;

            // Tone A: pan left-of-center; tone B: right-of-center.
            const float balA = std::cos(bal * 1.5707963f);
            const float balB = std::sin(bal * 1.5707963f);
            struct ToneOut { float s; float g; float inc; float* lp; AdsrEnvelope* env; float panL; float panR; };
            const ToneOut tones[2] = {
                {readTable(waveA, v.a.phase), v.a.gain, incA, &v.a.lp, &v.a.env, balA * 0.85f, balA * 0.35f},
                {readTable(waveB, v.b.phase), v.b.gain, incB, &v.b.lp, &v.b.env, balB * 0.35f, balB * 0.85f},
            };
            for (const ToneOut& t : tones) {
                if (t.g <= 0.0f) {
                    t.env->process();
                    continue;
                }
                float x = t.s;
                *(t.lp) += lpCoeff * (x - *(t.lp));
                x = *(t.lp);
                const float e = t.env->process() * t.g * v.velocity;
                mixL += voiceGain * x * e * t.panL;
                mixR += voiceGain * x * e * t.panR;
            }
            v.a.phase += incA;
            v.b.phase += incB;
            if (!v.a.env.active() && !v.b.env.active() && !slot.active && !slot.sustaining) {
                voices_.slot(s).active = voices_.slot(s).sustaining = voices_.slot(s).releasing = false;
            }
        }
        left[i] += mixL * masterVolume_;
        right[i] += mixR * masterVolume_;
    }
}

} // namespace zero
