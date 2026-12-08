#include "engines/fm_engine.h"

#include "dsp/oscillator.h"

#include <algorithm>
#include <cmath>

namespace zero {

FmEngine::FmEngine() : voices_(4) {
    info_.id = "fm";
    info_.name = "FM";
    info_.version = "0.1.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::FM;
    info_.maxVoices = 4;
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;

    params_.define({fm_param::kTopology, "TOPOLOGY", ParameterType::Enumerated, 0.0f, 2.0f, 0.0f, "",
                    {"CHAIN", "PAIRS", "MULTI MOD"}});
    params_.define({fm_param::kVolume, "VOLUME", ParameterType::Continuous, 0.0f, 1.0f, 0.8f, ""});
    for (int op = 0; op < 4; ++op) {
        params_.define({fm_param::kOpRatio1 + op, "RATIO OP" + std::to_string(op + 1),
                        ParameterType::Continuous, 0.25f, 8.0f, op == 3 ? 1.0f : 2.0f, "x"});
        params_.define({fm_param::kOpLevel1 + op, "LEVEL OP" + std::to_string(op + 1),
                        ParameterType::Continuous, 0.0f, 1.0f, op == 3 ? 1.0f : 0.6f, ""});
        params_.define({fm_param::kOpDecay1 + op, "DECAY OP" + std::to_string(op + 1),
                        ParameterType::Continuous, 0.02f, 3.0f, op == 3 ? 0.6f : 0.3f, "s"});
    }
    params_.define({fm_param::kFeedback, "FEEDBACK", ParameterType::Continuous, 0.0f, 0.9f, 0.0f, ""});
    params_.define({fm_param::kSustain, "SUSTAIN", ParameterType::Continuous, 0.0f, 1.0f, 0.0f, ""});
    params_.define({fm_param::kMacroRatio, "RATIO", ParameterType::Continuous, 0.5f, 2.0f, 1.0f, "x"});
    params_.define({fm_param::kMacroIndex, "INDEX", ParameterType::Continuous, 0.0f, 4.0f, 1.5f, ""});
    params_.define({fm_param::kMacroFeedback, "FEEDBACK", ParameterType::Continuous, 0.0f, 0.9f, 0.0f, ""});
    params_.define({fm_param::kMacroDecay, "DECAY", ParameterType::Continuous, 0.1f, 2.0f, 1.0f, "x"});
}

bool FmEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate) return false;
    sampleRate_ = sampleRate;
    voices_.setMaxVoices(info_.maxVoices);
    dspVoices_.assign(info_.maxVoices, Voice{});
    for (auto& v : dspVoices_)
        for (auto& e : v.env) e.setSampleRate(sampleRate);
    blockBuffer_.assign(maxBlockSize, 0.0f);
    for (OnePoleSmoother* s : {&smIndex_, &smFeedback_, &smDecay_, &smRatio_}) {
        s->setSampleRate(sampleRate);
        s->setTimeConstant(0.01f);
    }
    smIndex_.reset(params_.getReal(fm_param::kMacroIndex));
    smFeedback_.reset(params_.getReal(fm_param::kMacroFeedback));
    smDecay_.reset(params_.getReal(fm_param::kMacroDecay));
    smRatio_.reset(params_.getReal(fm_param::kMacroRatio));
    masterVolume_ = params_.getReal(fm_param::kVolume);
    return true;
}

void FmEngine::reset() {
    voices_.allSoundOff();
    for (auto& v : dspVoices_)
        for (auto& e : v.env) e.reset();
    for (auto& v : dspVoices_) v.fbState = 0.0f;
}

float FmEngine::voiceFrequency(const Voice& v) const {
    float bendSt = pitchBend_ / 8192.0f * 2.0f;
    return v.baseFreq * std::pow(2.0f, bendSt / 12.0f);
}

void FmEngine::startVoice(unsigned int slot, int note, float velocity) {
    Voice& v = dspVoices_[slot];
    v.note = note;
    v.velocity = velocity;
    v.baseFreq = static_cast<float>(noteToFrequency(note));
    float decayScale = params_.getReal(fm_param::kMacroDecay);
    const float sustain = params_.getReal(fm_param::kSustain);
    for (unsigned int op = 0; op < kOps; ++op) {
        v.phase[op] = 0.0f;
        v.out[op] = 0.0f;
        v.fbState = 0.0f;
        v.env[op].setAttack(0.001f);
        v.env[op].setDecay(std::max(0.02f, params_.getReal(fm_param::kOpDecay1 + op) * decayScale));
        v.env[op].setSustain(sustain);
        v.env[op].setRelease(0.08f);
        v.env[op].noteOn();
    }
}

void FmEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    int slot = voices_.noteOn(note, velocity);
    if (slot >= 0) startVoice(static_cast<unsigned int>(slot), note, velocity);
}

void FmEngine::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    int slot = voices_.noteOff(note);
    if (slot < 0) return;
    for (auto& e : dspVoices_[static_cast<unsigned int>(slot)].env) e.noteOff();
}

void FmEngine::handleEvent(const MidiEvent& event) {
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

void FmEngine::setParameter(ParameterId id, float normalizedValue) {
    params_.setNormalized(id, normalizedValue);
    switch (id) {
    case fm_param::kMacroIndex: smIndex_.setTarget(params_.getReal(id)); break;
    case fm_param::kMacroFeedback: smFeedback_.setTarget(params_.getReal(id)); break;
    case fm_param::kMacroDecay: smDecay_.setTarget(params_.getReal(id)); break;
    case fm_param::kMacroRatio: smRatio_.setTarget(params_.getReal(id)); break;
    case fm_param::kVolume: masterVolume_ = params_.getReal(id); break;
    default: break;
    }
}

float FmEngine::getParameter(ParameterId id) const {
    return params_.getNormalized(id);
}

void FmEngine::process(float* left, float* right, unsigned int frames) {
    if (frames > blockBuffer_.size()) frames = static_cast<unsigned int>(blockBuffer_.size());
    float* buf = blockBuffer_.data();
    for (unsigned int i = 0; i < frames; ++i) buf[i] = 0.0f;

    const int topology = static_cast<int>(std::round(params_.getReal(fm_param::kTopology)));
    // Per-voice gain: 4 voices at full level sum to <= 4 * 0.22 = 0.88, so even
    // a max chord plus release overlap stays below full scale at the source
    // (no reliance on the output limiter).
    constexpr float kVoiceGain = 0.22f;

    // Smoothers advance per sample, so automation is independent of block size.
    for (unsigned int i = 0; i < frames; ++i) {
        const float indexScale = smIndex_.process() * 1.5f;
        const float fb = std::clamp(smFeedback_.process(), 0.0f, 0.9f);
        const float ratioFine = smRatio_.process();
        (void)smDecay_.process();

        float mix = 0.0f;
        for (unsigned int vIdx = 0; vIdx < dspVoices_.size(); ++vIdx) {
            const VoiceSlot& slot = voices_.slot(vIdx);
            if (!slot.active && !slot.sustaining && !slot.releasing) continue;
            Voice& v = dspVoices_[vIdx];
            const float carFreq = voiceFrequency(v);
            // Velocity -> modulation index (timbre) and level.
            const float velIndex = 0.2f + 2.2f * v.velocity;

            // Compute operators 1..4; each op's modulation input comes from
            // the topology. Carrier is op4 (index 3) in all topologies.
            for (unsigned int op = 0; op < kOps; ++op) {
                float ratio = params_.getReal(fm_param::kOpRatio1 + op);
                if (op == 1) ratio *= ratioFine; // macro RATIO fine-tunes op2
                // Topology wiring (which ops feed which); each voice feeds
                // back its own carrier history.
                float m = 0.0f;
                switch (topology) {
                case 1: // PAIRS: op0->op2, op1->op3
                    if (op == 2) m = v.out[0];
                    if (op == 3) m = v.out[1] + fb * v.fbState;
                    break;
                case 2: // MULTI MOD: op0,op1,op2 -> op3
                    if (op == 3) m = v.out[0] + v.out[1] + v.out[2] + fb * v.fbState;
                    break;
                default: // CHAIN: op0->op1->op2->op3
                    if (op > 0) m = v.out[op - 1];
                    if (op == 3) m += fb * v.fbState;
                    break;
                }
                float level = params_.getReal(fm_param::kOpLevel1 + op);
                float env = v.env[op].process();
                v.phase[op] += carFreq * ratio / static_cast<float>(sampleRate_);
                if (v.phase[op] >= 1.0f) v.phase[op] -= std::floor(v.phase[op]);
                float phaseMod = m * indexScale * velIndex * 0.3f;
                v.out[op] = std::sin(2.0f * 3.14159265f * (v.phase[op] + phaseMod)) * env * level;
            }
            v.fbState = v.out[3];
            // PAIRS: carriers are op2 and op3 -> sum them. Others: op3 only.
            float s = topology == 1 ? 0.5f * (v.out[2] + v.out[3]) : v.out[3];
            mix += kVoiceGain * s * v.velocity * masterVolume_;
        }
        buf[i] += mix;
    }

    // Free finished voices.
    for (unsigned int vIdx = 0; vIdx < dspVoices_.size(); ++vIdx) {
        const VoiceSlot& slot = voices_.slot(vIdx);
        if (!slot.active && !slot.sustaining && !slot.releasing) continue;
        bool anyActive = false;
        for (auto& e : dspVoices_[vIdx].env) anyActive = anyActive || e.active();
        if (!anyActive) {
            VoiceSlot& s = voices_.slot(vIdx);
            s.active = s.sustaining = s.releasing = false;
            dspVoices_[vIdx].note = -1;
        }
    }

    for (unsigned int i = 0; i < frames; ++i) {
        left[i] += buf[i];
        right[i] += buf[i];
    }
}

} // namespace zero
