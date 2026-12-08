// ZERO-OS — MIDI backend interface. Transports (ALSA sequencer, USB gadget,
// DIN) feed a shared MidiEvent queue consumed by the engine host.
#pragma once

#include "core/midi_event.h"

#include <string>
#include <vector>

namespace zero {

class MidiBackend {
public:
    virtual ~MidiBackend() = default;
    virtual bool open() = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    // Poll pending events into `out` (non-blocking).
    virtual void poll(std::vector<MidiEvent>& out) = 0;
    // Send one raw SysEx frame (F0 … F7). Default: transport has no output.
    virtual bool sendSysEx(const std::vector<std::uint8_t>& frame) {
        (void)frame;
        return false;
    }
    virtual std::string name() const = 0;
};

} // namespace zero
