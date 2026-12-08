#include "core/voice_manager.h"

#include <algorithm>

namespace zero {

VoiceManager::VoiceManager(unsigned int maxVoices) { setMaxVoices(maxVoices); }

void VoiceManager::setMaxVoices(unsigned int maxVoices) {
    if (maxVoices == 0) maxVoices = 1;
    slots_.assign(maxVoices, VoiceSlot{});
    ageCounter_ = 0;
}

int VoiceManager::findFreeSlot() const {
    // Pedal-held (sustaining) voices are NOT free: the key is still logically
    // down via the pedal and the slot must only be reused by the steal policy.
    for (std::size_t i = 0; i < slots_.size(); ++i)
        if (!slots_[i].active && !slots_[i].releasing && !slots_[i].sustaining)
            return static_cast<int>(i);
    // Releasing slots can be reused immediately (fast retrigger).
    for (std::size_t i = 0; i < slots_.size(); ++i)
        if (!slots_[i].active && slots_[i].releasing && !slots_[i].sustaining)
            return static_cast<int>(i);
    return -1;
}

int VoiceManager::findStealSlot() const {
    // Prefer the oldest releasing voice, then the oldest active voice.
    int best = -1;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].releasing && !slots_[i].sustaining) {
            if (best < 0 || slots_[i].age < slots_[best].age) best = static_cast<int>(i);
        }
    }
    if (best >= 0) return best;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].active) {
            if (best < 0 || slots_[i].age < slots_[best].age) best = static_cast<int>(i);
        }
    }
    return best;
}

int VoiceManager::noteOn(int note, float velocity) {
    // Legato-ish retrigger: same note already active re-triggers that slot.
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].active && slots_[i].note == note) {
            slots_[i].velocity = velocity;
            slots_[i].releasing = false;
            slots_[i].sustaining = false;
            slots_[i].age = ++ageCounter_;
            return static_cast<int>(i);
        }
    }
    int idx = findFreeSlot();
    if (idx < 0) idx = findStealSlot();
    if (idx < 0) return -1;
    VoiceSlot& s = slots_[static_cast<std::size_t>(idx)];
    s.active = true;
    s.sustaining = false;
    s.releasing = false;
    s.note = note;
    s.velocity = velocity;
    s.age = ++ageCounter_;
    return idx;
}

int VoiceManager::noteOff(int note) {
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        VoiceSlot& s = slots_[i];
        if (s.active && s.note == note) {
            if (sustain_) {
                s.sustaining = true;
            } else {
                s.releasing = true;
            }
            s.active = false;
            return static_cast<int>(i);
        }
    }
    return -1;
}

void VoiceManager::setSustain(bool on) {
    sustain_ = on;
    if (!on) {
        // Release all sustaining voices.
        for (auto& s : slots_)
            if (s.sustaining) {
                s.sustaining = false;
                s.releasing = true;
                s.active = false;
            }
    }
}

void VoiceManager::allNotesOff() {
    for (auto& s : slots_) {
        s.active = false;
        s.sustaining = false;
        s.releasing = false;
    }
    sustain_ = false; // panic also clears the pedal state
}

void VoiceManager::allSoundOff() { allNotesOff(); }

unsigned int VoiceManager::activeCount() const {
    unsigned int n = 0;
    for (const auto& s : slots_)
        if (s.active || s.sustaining || s.releasing) ++n;
    return n;
}

} // namespace zero
