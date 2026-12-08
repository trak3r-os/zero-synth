#include "midi/midi_parser.h"

namespace zero {

void MidiParser::reset() {
    runningStatus_ = 0;
    haveData1_ = false;
    inSysEx_ = false;
    sysex_.clear();
}

void MidiParser::emitChannelMessage(std::uint8_t status, std::vector<MidiEvent>& out) {
    MidiEvent ev;
    ev.channel = static_cast<std::uint8_t>(status & 0x0F);
    const std::uint8_t kind = static_cast<std::uint8_t>(status & 0xF0);
    switch (kind) {
    case 0x80: ev.type = MidiEventType::NoteOff; ev.data1 = data1_; ev.data2 = 0; break;
    case 0x90:
        ev.type = MidiEventType::NoteOn;
        ev.data1 = data1_;
        ev.data2 = 0; // velocity filled by caller path below
        break;
    case 0xA0: ev.type = MidiEventType::ChannelPressure; ev.data1 = data1_; break;
    case 0xB0: ev.type = MidiEventType::ControlChange; ev.data1 = data1_; break;
    case 0xC0: ev.type = MidiEventType::ProgramChange; ev.data1 = data1_; break;
    case 0xD0: ev.type = MidiEventType::ChannelPressure; ev.data1 = data1_; break;
    case 0xE0: ev.type = MidiEventType::PitchBend; break;
    default: return;
    }
    out.push_back(ev);
}

void MidiParser::pushData(std::uint8_t byte, std::vector<MidiEvent>& out) {
    if (inSysEx_) {
        if (byte == 0xF7) {
            inSysEx_ = false;
            MidiEvent ev;
            ev.type = MidiEventType::SysEx;
            ev.sysex = sysex_;
            out.push_back(ev);
            sysex_.clear();
        } else if (byte < 0x80) {
            if (sysex_.size() < maxSysExLength_) sysex_.push_back(byte);
            // else: drop, message stays valid, bounded memory
        }
        // 0xF0..0xFE inside SysEx: real-time bytes are ignored per spec except F7 handled above
        return;
    }

    const std::uint8_t kind = static_cast<std::uint8_t>(runningStatus_ & 0xF0);
    const bool twoDataBytes =
        kind == 0x80 || kind == 0x90 || kind == 0xA0 || kind == 0xB0 || kind == 0xE0;

    if (!haveData1_) {
        data1_ = byte;
        haveData1_ = true;
        if (!twoDataBytes) {
            // Program Change (0xC0) and Channel Pressure (0xD0) have one data byte.
            MidiEvent ev;
            ev.channel = static_cast<std::uint8_t>(runningStatus_ & 0x0F);
            if (kind == 0xC0) {
                ev.type = MidiEventType::ProgramChange;
                ev.data1 = data1_;
            } else {
                ev.type = MidiEventType::ChannelPressure;
                ev.data1 = data1_;
            }
            out.push_back(ev);
            haveData1_ = false;
        }
        return;
    }

    // second data byte
    MidiEvent ev;
    ev.channel = static_cast<std::uint8_t>(runningStatus_ & 0x0F);
    switch (kind) {
    case 0x80:
        ev.type = MidiEventType::NoteOff;
        ev.data1 = data1_;
        ev.data2 = byte;
        break;
    case 0x90:
        ev.type = MidiEventType::NoteOn;
        ev.data1 = data1_;
        ev.data2 = byte;
        break;
    case 0xA0:
        ev.type = MidiEventType::ChannelPressure;
        ev.data1 = data1_;
        ev.data2 = byte;
        break;
    case 0xB0:
        ev.type = MidiEventType::ControlChange;
        ev.data1 = data1_;
        ev.data2 = byte;
        break;
    case 0xE0: {
        ev.type = MidiEventType::PitchBend;
        ev.pitchBend = static_cast<std::int32_t>(byte) << 7 | data1_;
        ev.pitchBend -= 8192;
        break;
    }
    default:
        haveData1_ = false;
        return;
    }
    out.push_back(ev);
    haveData1_ = false;
}

void MidiParser::feed(std::uint8_t byte, std::vector<MidiEvent>& out) {
    if (byte >= 0xF8) {
        // System real-time: single byte, valid anywhere, does not affect running status.
        MidiEvent ev;
        switch (byte) {
        case 0xF8: ev.type = MidiEventType::Clock; break;
        case 0xFA: ev.type = MidiEventType::Start; break;
        case 0xFB: ev.type = MidiEventType::Continue; break;
        case 0xFC: ev.type = MidiEventType::Stop; break;
        default: return;
        }
        out.push_back(ev);
        return;
    }

    if (byte == 0xF0) {
        inSysEx_ = true;
        sysex_.clear();
        runningStatus_ = 0;
        return;
    }

    if (byte >= 0xF0) {
        // End of SysEx terminates the message.
        if (byte == 0xF7 && inSysEx_) {
            inSysEx_ = false;
            MidiEvent ev;
            ev.type = MidiEventType::SysEx;
            ev.sysex = sysex_;
            out.push_back(ev);
            sysex_.clear();
            return;
        }
        // Other system common messages.
        runningStatus_ = 0;
        haveData1_ = false;
        if (byte == 0xF2) {
            // Song Position Pointer: two data bytes via a 0xF2 sentinel status.
            runningStatus_ = 0xF2;
            return;
        }
        // MTC quarter frame (0xF1), song select (0xF3), tune request (0xF6)
        // are not modeled; EOX outside SysEx (0xF7) is ignored.
        return;
    }

    if (byte >= 0x80) {
        // Channel voice status byte.
        runningStatus_ = byte;
        haveData1_ = false;
        return;
    }

    // Data byte.
    if (inSysEx_) {
        // Inside SysEx only 0xF7 (handled above) and data bytes < 0x80 are valid.
        if (sysex_.size() < maxSysExLength_) sysex_.push_back(byte);
        return;
    }

    if (runningStatus_ == 0xF2) {
        // SPP second byte path
        if (!haveData1_) {
            data1_ = byte;
            haveData1_ = true;
            return;
        }
        MidiEvent ev;
        ev.type = MidiEventType::SongPositionPointer;
        ev.data1 = data1_;
        ev.data2 = byte;
        out.push_back(ev);
        haveData1_ = false;
        runningStatus_ = 0;
        return;
    }

    if (runningStatus_ != 0) pushData(byte, out);
}

} // namespace zero
