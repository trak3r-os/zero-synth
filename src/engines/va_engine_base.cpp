#include "engines/va_engine_base.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

VaEngineBase::VaEngineBase(const char* id, const char* name, EngineCategory category, unsigned maxVoices) {
    info_.id = id;
    info_.name = name;
    info_.version = "1.0.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = category;
    info_.maxVoices = std::clamp(maxVoices, 1u, kMaxVoiceSlots);
    info_.minSampleRate = 22050.0;
    info_.maxSampleRate = 96000.0;
    voiceLimit_ = info_.maxVoices;
}

unsigned VaEngineBase::add(ParameterId id, const char* name, float min, float max, float def, const char* unit) {
    params_.define({id, name, ParameterType::Continuous, min, max, def, unit, {}, ParameterCurve::Linear, group_});
    smoothed_.push_back(true);
    target_.push_back(params_.getReal(id));
    smooth_.push_back(target_.back());
    dense_.resize(params_.descriptors().size(), static_cast<int>(target_.size() - 1));
    return static_cast<unsigned>(target_.size() - 1);
}

unsigned VaEngineBase::addExp(ParameterId id, const char* name, float min, float max, float def, const char* unit) {
    params_.define({id, name, ParameterType::Continuous, min, max, def, unit, {}, ParameterCurve::Exponential, group_});
    smoothed_.push_back(true);
    target_.push_back(params_.getReal(id));
    smooth_.push_back(target_.back());
    dense_.resize(params_.descriptors().size(), static_cast<int>(target_.size() - 1));
    return static_cast<unsigned>(target_.size() - 1);
}

unsigned VaEngineBase::addEnum(ParameterId id, const char* name, std::vector<std::string> options, unsigned def) {
    const float max = options.empty() ? 0.0f : static_cast<float>(options.size() - 1);
    params_.define({id, name, ParameterType::Enumerated, 0.0f, max, static_cast<float>(def), "", std::move(options),
                    ParameterCurve::Linear, group_});
    smoothed_.push_back(false);
    target_.push_back(params_.getReal(id));
    smooth_.push_back(target_.back());
    dense_.resize(params_.descriptors().size(), static_cast<int>(target_.size() - 1));
    return static_cast<unsigned>(target_.size() - 1);
}

void VaEngineBase::aliasMacro(ParameterId macroId, const char* name, ParameterId target) {
    const ParameterDescriptor* d = params_.descriptor(target);
    if (!d) return;
    ParameterDescriptor m = *d;
    m.id = macroId;
    m.name = name;
    m.group = "MACRO";
    params_.define(m); // same range and default as the target; has no slot of its own in target_/smooth_
    dense_.resize(params_.descriptors().size(), -1);
    aliases_.push_back({macroId, target});
}

bool VaEngineBase::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate || maxBlockSize == 0) return false;
    sr_ = static_cast<float>(sampleRate);
    invSr_ = 1.0f / sr_;
    paramCoef_ = 1.0f - std::exp(-static_cast<float>(kTick) * invSr_ / 0.008f);
    for (auto& d : dc_) d.setSampleRate(sr_);
    if (!onInitialize()) return false;
    for (unsigned i = 0; i < target_.size(); ++i) onParameter(i);
    reset();
    return true;
}

void VaEngineBase::reset() {
    for (unsigned v = 0; v < info_.maxVoices; ++v) {
        voiceKill(v);
        slots_[v] = Slot{};
    }
    sustain_ = false;
    stackSize_ = 0;
    ageCounter_ = 0;
    tickPos_ = 0;
    smooth_ = target_; // same size: no allocation
    bend_ = bendTarget_;
    modWheel_ = modTarget_;
    pressure_ = pressTarget_ = 0.0f;
    for (auto& d : dc_) d.reset();
    quiet_ = 0;
    busActive_ = false;
    onReset();
}

// --- parameters --------------------------------------------------------------

void VaEngineBase::writeParameter(ParameterId id, float normalized) {
    params_.setNormalized(id, normalized);
}

void VaEngineBase::setParameter(ParameterId id, float normalizedValue) {
    if (std::isnan(normalizedValue)) return;
    for (const Alias& a : aliases_)
        if (a.macro == id) { id = a.target; break; }
    writeParameter(id, normalizedValue);
    for (const Alias& a : aliases_)
        if (a.target == id) writeParameter(a.macro, normalizedValue);
    const int at = params_.indexOf(id);
    const int dense = at < 0 ? -1 : dense_[static_cast<std::size_t>(at)];
    if (dense < 0) return;
    const auto index = static_cast<std::size_t>(dense);
    const float real = params_.getReal(id);
    if (real == target_[index]) return;
    target_[index] = real;
    if (!smoothed_[index]) smooth_[index] = real;
    onParameter(static_cast<unsigned>(index));
}

// --- notes -------------------------------------------------------------------

void VaEngineBase::setVoiceMode(VoiceMode m) {
    if (m == mode_) return;
    mode_ = m;
    stackSize_ = 0;
    for (unsigned v = 0; v < info_.maxVoices; ++v) {
        if (slots_[v].used) voiceRelease(v);
        slots_[v].held = slots_[v].pedalled = false;
    }
}

void VaEngineBase::setVoiceLimit(unsigned n) {
    voiceLimit_ = std::clamp(n, 1u, info_.maxVoices);
    for (unsigned v = voiceLimit_; v < info_.maxVoices; ++v) {
        if (slots_[v].used) voiceRelease(v);
        slots_[v].held = slots_[v].pedalled = false;
    }
}

// Nothing sounds, so nothing can click: every value jumps to its target.
void VaEngineBase::settle() {
    smooth_ = target_; // same size: no allocation
    bend_ = bendTarget_;
    modWheel_ = modTarget_;
    tickPos_ = 0;
}

void VaEngineBase::startSlot(unsigned v, int note, float velocity, bool legato) {
    // Settings that arrive together with the first note (a preset change, a
    // tracker step) belong to it: without this they would slide in over ~20 ms.
    if (!busActive_ && !anyVoiceActive()) settle();
    Slot& s = slots_[v];
    s.note = note;
    s.used = s.held = true;
    s.pedalled = false;
    s.age = ++ageCounter_;
    voiceStart(v, note, velocity, legato);
    // Mid-tick start: give the voice valid ramps now. At a tick boundary the
    // coming controlTick() does it.
    if (tickPos_ != 0) voiceControl(v);
    busActive_ = true;
    quiet_ = 0;
}

unsigned VaEngineBase::allocate(int note) {
    // Same key again: reuse its voice. Then a free one, the oldest releasing
    // one, and last the oldest held one.
    int freeSlot = -1, releasing = -1, oldest = 0;
    for (unsigned v = 0; v < voiceLimit_; ++v) {
        const Slot& s = slots_[v];
        if (s.used && s.note == note) return v;
        const int i = static_cast<int>(v);
        if (!s.used) { if (freeSlot < 0 || s.age < slots_[freeSlot].age) freeSlot = i; continue; }
        if (!s.held && !s.pedalled && (releasing < 0 || s.age < slots_[releasing].age)) releasing = i;
        if (s.age < slots_[oldest].age) oldest = i;
    }
    return static_cast<unsigned>(freeSlot >= 0 ? freeSlot : (releasing >= 0 ? releasing : oldest));
}

void VaEngineBase::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    velocity = std::isfinite(velocity) ? std::clamp(velocity, 1.0f / 127.0f, 1.0f) : 1.0f;
    if (mode_ != VoiceMode::Poly) { monoNoteOn(note, velocity); return; }
    startSlot(allocate(note), note, velocity, false);
}

void VaEngineBase::noteOff(int note, std::uint32_t /*sampleOffset*/) {
    if (mode_ != VoiceMode::Poly) { monoNoteOff(note); return; }
    for (unsigned v = 0; v < info_.maxVoices; ++v) {
        Slot& s = slots_[v];
        if (!s.used || !s.held || s.note != note) continue;
        s.held = false;
        if (sustain_) s.pedalled = true;
        else voiceRelease(v);
    }
}

void VaEngineBase::monoNoteOn(int note, float velocity) {
    const bool overlapped = stackSize_ > 0;
    for (unsigned i = 0; i < stackSize_; ++i) // a repeated key moves to the top
        if (stack_[i] == note) {
            for (unsigned j = i + 1; j < stackSize_; ++j) { stack_[j - 1] = stack_[j]; stackVel_[j - 1] = stackVel_[j]; }
            --stackSize_;
            break;
        }
    if (stackSize_ == kStack) {
        for (unsigned j = 1; j < stackSize_; ++j) { stack_[j - 1] = stack_[j]; stackVel_[j - 1] = stackVel_[j]; }
        --stackSize_;
    }
    stack_[stackSize_] = note;
    stackVel_[stackSize_] = velocity;
    ++stackSize_;
    startSlot(0, note, velocity, overlapped && mode_ == VoiceMode::Legato);
}

void VaEngineBase::monoNoteOff(int note) {
    for (unsigned i = 0; i < stackSize_; ++i) {
        if (stack_[i] != note) continue;
        const bool wasTop = i + 1 == stackSize_;
        for (unsigned j = i + 1; j < stackSize_; ++j) { stack_[j - 1] = stack_[j]; stackVel_[j - 1] = stackVel_[j]; }
        --stackSize_;
        Slot& s = slots_[0];
        if (stackSize_ == 0) {
            s.held = false;
            if (sustain_) s.pedalled = true;
            else if (s.used) voiceRelease(0);
        } else if (wasTop && !sustain_) {
            startSlot(0, stack_[stackSize_ - 1], stackVel_[stackSize_ - 1], true); // back to the held key
        }
        return;
    }
}

void VaEngineBase::pedal(bool down) {
    sustain_ = down;
    if (down) return;
    for (unsigned v = 0; v < info_.maxVoices; ++v)
        if (slots_[v].pedalled) {
            slots_[v].pedalled = false;
            if (slots_[v].used) voiceRelease(v);
        }
}

void VaEngineBase::handleEvent(const MidiEvent& event) {
    switch (event.type) {
    case MidiEventType::NoteOn:
        if (event.data2 > 0) noteOn(event.data1, event.data2 / 127.0f, event.sampleOffset);
        else noteOff(event.data1, event.sampleOffset);
        break;
    case MidiEventType::NoteOff: noteOff(event.data1, event.sampleOffset); break;
    case MidiEventType::PitchBend:
        bendTarget_ = clampf(static_cast<float>(event.pitchBend) / 8192.0f, -1.0f, 1.0f) * 2.0f;
        break;
    case MidiEventType::ChannelPressure: pressTarget_ = clampf(event.data1 / 127.0f, 0.0f, 1.0f); break;
    case MidiEventType::ControlChange:
        if (event.data1 == 1) modTarget_ = clampf(event.data2 / 127.0f, 0.0f, 1.0f);
        else if (event.data1 == 64) pedal(event.data2 >= 64);
        else if (event.data1 == 120 || event.data1 == 123) reset();
        else if (event.data1 >= 21 && event.data1 <= 24) setParameter(event.data1, event.data2 / 127.0f);
        break;
    default: break;
    }
}

// --- rendering ---------------------------------------------------------------

bool VaEngineBase::anyVoiceActive() const {
    for (unsigned v = 0; v < info_.maxVoices; ++v)
        if (voiceActive(v)) return true;
    return false;
}

unsigned int VaEngineBase::activeVoiceCount() const {
    unsigned n = 0;
    for (unsigned v = 0; v < info_.maxVoices; ++v)
        if (voiceActive(v)) ++n;
    return n > 0 ? n : (busActive_ ? 1u : 0u); // an audible ensemble tail counts as one voice
}

void VaEngineBase::controlTick() {
    for (std::size_t i = 0; i < smooth_.size(); ++i)
        if (smoothed_[i]) smooth_[i] += (target_[i] - smooth_[i]) * paramCoef_;
    bend_ += (bendTarget_ - bend_) * 0.25f;
    modWheel_ += (modTarget_ - modWheel_) * 0.1f;
    pressure_ += (pressTarget_ - pressure_) * 0.1f;
    onControl();
    for (unsigned v = 0; v < info_.maxVoices; ++v) {
        if (voiceActive(v)) voiceControl(v);
        else if (slots_[v].used) { // ended by itself: free the slot
            slots_[v].used = slots_[v].held = slots_[v].pedalled = false;
        }
    }
}

void VaEngineBase::process(float* left, float* right, unsigned int frames) {
    unsigned done = 0;
    while (done < frames) {
        if (!busActive_ && !anyVoiceActive()) {
            // Idle: nothing to render; parameters settle immediately.
            settle();
            for (Slot& s : slots_) s.used = s.held = s.pedalled = false;
            return;
        }
        if (tickPos_ == 0) controlTick();
        const unsigned n = std::min(kTick - tickPos_, frames - done);
        float l[kTick] = {}, r[kTick] = {};
        bool any = false;
        for (unsigned v = 0; v < info_.maxVoices; ++v)
            if (voiceActive(v)) { voiceRender(v, l, r, n); any = true; }
        onBus(l, r, n);
        float peak = 0.0f;
        for (unsigned i = 0; i < n; ++i) {
            const float a = softLimit(dc_[0].process(l[i] * outGain_));
            const float b = softLimit(dc_[1].process(r[i] * outGain_));
            left[done + i] += a;
            right[done + i] += b;
            const float m = std::fabs(a) > std::fabs(b) ? std::fabs(a) : std::fabs(b);
            if (m > peak) peak = m;
        }
        if (any || peak > 5.0e-5f) quiet_ = 0;
        else {
            quiet_ += n;
            if (quiet_ > static_cast<unsigned>(0.06f * sr_)) { // longer than any bus delay line
                busActive_ = false;
                for (auto& d : dc_) d.reset();
                onReset();
            }
        }
        tickPos_ = (tickPos_ + n) & (kTick - 1u);
        done += n;
    }
}

} // namespace zero
