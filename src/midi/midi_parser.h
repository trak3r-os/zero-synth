// ZERO-OS — MIDI 1.0 byte-stream parser.
// Transport-independent: feed raw bytes, get MidiEvent objects.
// Handles running status, SysEx accumulation, and real-time messages
// interleaved with channel messages. Never allocates per event beyond
// the SysEx payload vector (bounded by maxSysExLength).
#pragma once

#include "core/midi_event.h"

#include <cstdint>
#include <vector>

namespace zero {

class MidiParser {
public:
    explicit MidiParser(std::size_t maxSysExLength = 4096) : maxSysExLength_(maxSysExLength) {}

    // Feed one raw byte. Appends finished events to `out`.
    void feed(std::uint8_t byte, std::vector<MidiEvent>& out);

    // Convenience for buffers.
    void feed(const std::uint8_t* data, std::size_t length, std::vector<MidiEvent>& out) {
        for (std::size_t i = 0; i < length; ++i) feed(data[i], out);
    }

    void reset();
    bool inSysEx() const { return inSysEx_; }

private:
    void emitChannelMessage(std::uint8_t status, std::vector<MidiEvent>& out);
    void pushData(std::uint8_t byte, std::vector<MidiEvent>& out);

    std::uint8_t runningStatus_ = 0;
    std::uint8_t data1_ = 0;
    bool haveData1_ = false;
    bool inSysEx_ = false;
    std::vector<std::uint8_t> sysex_;
    std::size_t maxSysExLength_;
};

} // namespace zero
