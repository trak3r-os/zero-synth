// ZERO-OS — reusable voice allocator.
// Tracks polyphonic voice slots: allocation, sustain pedal, voice stealing
// (oldest releasing voice first, then oldest active), all-notes-off.
// The engine owns the actual DSP voices; this manager only decides *which
// slot* a note goes to and handles the MIDI-level voice policy.
#pragma once

#include <cstdint>
#include <vector>

namespace zero {

struct VoiceSlot {
    bool active = false;       // a note is assigned
    bool sustaining = false;   // held by sustain pedal after note-off
    bool releasing = false;    // note-off received, envelope in release
    int note = -1;
    float velocity = 0.0f;
    std::uint32_t age = 0;     // allocation counter, for stealing policy
};

class VoiceManager {
public:
    explicit VoiceManager(unsigned int maxVoices = 8);

    void setMaxVoices(unsigned int maxVoices);
    unsigned int maxVoices() const { return static_cast<unsigned int>(slots_.size()); }

    // Returns the slot index for the new note, or -1 if none (should not
    // happen: stealing always frees one). Sets slot fields; caller starts DSP.
    int noteOn(int note, float velocity);

    // Returns the slot index whose note was released, or -1 if none matched.
    int noteOff(int note);

    void setSustain(bool on);
    bool sustain() const { return sustain_; }

    void allNotesOff();   // immediate: every slot inactive
    void allSoundOff();   // alias kept for clarity at call sites
    unsigned int activeCount() const;

    VoiceSlot& slot(unsigned int i) { return slots_[i]; }
    const VoiceSlot& slot(unsigned int i) const { return slots_[i]; }

private:
    int findFreeSlot() const;
    int findStealSlot() const;

    std::vector<VoiceSlot> slots_;
    bool sustain_ = false;
    std::uint32_t ageCounter_ = 0;
};

} // namespace zero
