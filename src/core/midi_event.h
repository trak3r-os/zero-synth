// ZERO-OS — common internal MIDI event representation.
// Every transport (ALSA sequencer, USB gadget MIDI, DIN MIDI, simulator)
// feeds the same MidiEvent stream into the engines.
#pragma once

#include <cstdint>
#include <vector>

namespace zero {

enum class MidiEventType : std::uint8_t {
    NoteOff,
    NoteOn,
    ControlChange,
    ProgramChange,
    PitchBend,
    ChannelPressure,
    Clock,
    Start,
    Stop,
    Continue,
    SongPositionPointer,
    SysEx,
    Invalid
};

struct MidiEvent {
    MidiEventType type = MidiEventType::Invalid;
    std::uint8_t channel = 0;       // 0..15
    std::uint8_t data1 = 0;         // note / cc number / program
    std::uint8_t data2 = 0;         // velocity / cc value
    std::int32_t pitchBend = 0;     // -8192..8191
    std::uint32_t sampleOffset = 0; // offset inside the current audio block
    std::vector<std::uint8_t> sysex; // payload without F0/F7

    bool isNoteOn() const { return type == MidiEventType::NoteOn && data2 > 0; }
    bool isNoteOff() const {
        return type == MidiEventType::NoteOff ||
               (type == MidiEventType::NoteOn && data2 == 0);
    }
};

} // namespace zero
