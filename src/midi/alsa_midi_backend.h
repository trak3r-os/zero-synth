// ZERO-OS — ALSA sequencer MIDI backend. Compiled only with ZERO_HAS_ALSA.
#pragma once

#include "midi/midi_backend.h"
#include "midi/midi_parser.h"

struct _snd_seq;

namespace zero {

class AlsaMidiBackend final : public MidiBackend {
public:
    ~AlsaMidiBackend() override;
    bool open() override; // opens "default" ALSA sequencer input port
    bool openClient(const std::string& portName);
    void close() override;
    bool isOpen() const override { return seq_ != nullptr; }
    void poll(std::vector<MidiEvent>& out) override;
    // Broadcast a raw SysEx frame to subscribers of the output port.
    bool sendSysEx(const std::vector<std::uint8_t>& frame) override;
    std::string name() const override { return "alsa-midi"; }

    // Standalone profile: connect a remote (e.g. Tracker) sequencer port to
    // our input — remote -> ZERO-OS. Idempotent: an existing connection is
    // kept (ALSA returns -EBUSY, treated as success).
    bool connectFrom(int client, int port);
    // Connect our output to a remote port — ZERO-OS -> remote (feedback /
    // TRACK3R LINK SysEx). Same -EBUSY handling.
    bool connectTo(int client, int port);
    // Audioface profile (the Pi is a USB gadget): connect the gadget's USB MIDI
    // function (kernel sequencer client "f_midi") both ways, host -> ZERO-OS and
    // ZERO-OS -> host. Idempotent; returns true when the client exists and the
    // host -> ZERO-OS connection is in place, false when there is no such
    // client yet (gadget not bound). Safe to call repeatedly from the control thread.
    bool connectGadgetMidi();
    void disconnectFrom(int client, int port);
    void disconnectTo(int client, int port);

private:
    _snd_seq* seq_ = nullptr;
    int port_ = -1;
    unsigned sysexSendErrors_ = 0;
    MidiParser parser_; // persists across poll() calls for fragmented SysEx
};

} // namespace zero
