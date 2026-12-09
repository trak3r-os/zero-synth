// Compiled only when ZERO_HAS_ALSA is defined.
#include "midi/alsa_midi_backend.h"

#ifdef ZERO_HAS_ALSA

#include "midi/midi_parser.h"

#include <alsa/asoundlib.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace zero {

AlsaMidiBackend::~AlsaMidiBackend() { close(); }

bool AlsaMidiBackend::open() { return openClient("ZERO-OS MIDI"); }

bool AlsaMidiBackend::openClient(const std::string& portName) {
    close();
    // Duplex: input for incoming MIDI, output for TRACK3R LINK replies.
    if (snd_seq_open(&seq_, "default", SND_SEQ_OPEN_DUPLEX, 0) < 0) return false;
    snd_seq_set_client_name(seq_, "zero-os");
    port_ = snd_seq_create_simple_port(seq_, portName.c_str(),
                                        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE |
                                            SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                        SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    return port_ >= 0;
}

bool AlsaMidiBackend::sendSysEx(const std::vector<std::uint8_t>& frame) {
    if (!seq_ || frame.size() < 2 || frame.front() != 0xF0 || frame.back() != 0xF7) return false;
    snd_seq_event_t ev;
    snd_seq_ev_clear(&ev);
    snd_seq_ev_set_source(&ev, port_);
    snd_seq_ev_set_subs(&ev); // broadcast to subscribers (e.g. the Tracker via Audioface)
    snd_seq_ev_set_direct(&ev);
    // snd_seq_ev_set_sysex also sets SND_SEQ_EVENT_LENGTH_VARIABLE; without it
    // the kernel treats the event as fixed-size and rejects it, so no LINK
    // reply ever left the daemon.
    snd_seq_ev_set_sysex(&ev, frame.size(), const_cast<std::uint8_t*>(frame.data()));
    const int rc = snd_seq_event_output_direct(seq_, &ev);
    if (rc < 0) {
        ++sysexSendErrors_;
        if (sysexSendErrors_ == 1)
            std::fprintf(stderr, "[zero-os] MIDI: SysEx reply failed: %s (further failures counted only)\n", snd_strerror(rc));
    }
    return rc >= 0;
}

bool AlsaMidiBackend::connectFrom(int client, int port) {
    if (!seq_ || port_ < 0) return false;
    int err = snd_seq_connect_from(seq_, port_, client, port);
    return err >= 0 || err == -EBUSY;
}

bool AlsaMidiBackend::connectTo(int client, int port) {
    if (!seq_ || port_ < 0) return false;
    int err = snd_seq_connect_to(seq_, port_, client, port);
    return err >= 0 || err == -EBUSY;
}

bool AlsaMidiBackend::connectGadgetMidi() {
    if (!seq_ || port_ < 0) return false;
    snd_seq_client_info_t* ci = nullptr;
    snd_seq_client_info_alloca(&ci);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(seq_, ci) >= 0) {
        const char* name = snd_seq_client_info_get_name(ci);
        if (!name || std::strncmp(name, "f_midi", 6) != 0) continue;
        const int client = snd_seq_client_info_get_client(ci);
        snd_seq_port_info_t* pi = nullptr;
        snd_seq_port_info_alloca(&pi);
        snd_seq_port_info_set_client(pi, client);
        snd_seq_port_info_set_port(pi, -1);
        if (snd_seq_query_next_port(seq_, pi) < 0) return false;
        const int port = snd_seq_port_info_get_port(pi);
        const bool fromHost = connectFrom(client, port);
        connectTo(client, port); // best effort: replies/SysEx towards the host
        return fromHost;
    }
    return false;
}

void AlsaMidiBackend::disconnectFrom(int client, int port) {
    if (seq_ && port_ >= 0) snd_seq_disconnect_from(seq_, port_, client, port);
}

void AlsaMidiBackend::disconnectTo(int client, int port) {
    if (seq_ && port_ >= 0) snd_seq_disconnect_to(seq_, port_, client, port);
}

void AlsaMidiBackend::close() {
    if (seq_) {
        snd_seq_close(seq_);
        seq_ = nullptr;
        port_ = -1;
    }
}

void AlsaMidiBackend::poll(std::vector<MidiEvent>& out) {
    if (!seq_) return;
    // Parser is a member so SysEx fragments spanning multiple poll() calls
    // are reassembled correctly instead of being reset each time.
    while (snd_seq_event_input_pending(seq_, 1) > 0) {
        snd_seq_event_t* ev = nullptr;
        if (snd_seq_event_input(seq_, &ev) < 0 || !ev) break;
        std::vector<MidiEvent> parsed;
        if (ev->type == SND_SEQ_EVENT_SYSEX && ev->data.ext.len > 0) {
            const auto* p = static_cast<const std::uint8_t*>(ev->data.ext.ptr);
            std::vector<std::uint8_t> bytes(p, p + ev->data.ext.len);
            // ALSA may deliver the payload with or without F0/F7 framing;
            // only add framing when it is absent.
            if (bytes.empty() || bytes.front() != 0xF0) bytes.insert(bytes.begin(), 0xF0);
            if (bytes.empty() || bytes.back() != 0xF7) bytes.push_back(0xF7);
            parser_.feed(bytes.data(), bytes.size(), parsed);
        } else {
            std::uint8_t raw[3] = {0, 0, 0};
            int n = 0;
            switch (ev->type) {
            case SND_SEQ_EVENT_NOTEON:
                raw[0] = 0x90 | (ev->data.note.channel & 0x0F);
                raw[1] = ev->data.note.note;
                raw[2] = ev->data.note.velocity;
                n = 3;
                break;
            case SND_SEQ_EVENT_NOTEOFF:
                raw[0] = 0x80 | (ev->data.note.channel & 0x0F);
                raw[1] = ev->data.note.note;
                raw[2] = ev->data.note.velocity;
                n = 3;
                break;
            case SND_SEQ_EVENT_CONTROLLER:
                raw[0] = 0xB0 | (ev->data.control.channel & 0x0F);
                raw[1] = ev->data.control.param;
                raw[2] = ev->data.control.value;
                n = 3;
                break;
            case SND_SEQ_EVENT_PGMCHANGE:
                raw[0] = 0xC0 | (ev->data.control.channel & 0x0F);
                raw[1] = ev->data.control.value;
                n = 2;
                break;
            case SND_SEQ_EVENT_PITCHBEND: {
                // ALSA sequencer bend is signed (-8192..8191); MIDI wire
                // format is unsigned 0..16383. Bias by +8192 before encoding.
                raw[0] = 0xE0 | (ev->data.control.channel & 0x0F);
                int biased = ev->data.control.value + 8192;
                raw[1] = static_cast<std::uint8_t>(biased & 0x7F);
                raw[2] = static_cast<std::uint8_t>((biased >> 7) & 0x7F);
                n = 3;
                break;
            }
            case SND_SEQ_EVENT_CLOCK: raw[0] = 0xF8; n = 1; break;
            case SND_SEQ_EVENT_START: raw[0] = 0xFA; n = 1; break;
            case SND_SEQ_EVENT_CONTINUE: raw[0] = 0xFB; n = 1; break;
            case SND_SEQ_EVENT_STOP: raw[0] = 0xFC; n = 1; break;
            default: n = 0; break;
            }
            if (n > 0) parser_.feed(raw, static_cast<std::size_t>(n), parsed);
        }
        for (auto& e : parsed) out.push_back(std::move(e));
        snd_seq_free_event(ev);
    }
}

} // namespace zero

#endif // ZERO_HAS_ALSA
