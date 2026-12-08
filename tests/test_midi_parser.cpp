#include "core/midi_event_queue.h"
#include "midi/midi_parser.h"
#include "test_framework.h"

using namespace zero;

ZERO_TEST(MidiParser, NoteOnOff) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0x90, 60, 100, 0x80, 60, 64};
    p.feed(bytes, sizeof(bytes), out);
    ZERO_CHECK(out.size() == 2);
    ZERO_CHECK(out[0].type == MidiEventType::NoteOn);
    ZERO_CHECK(out[0].data1 == 60);
    ZERO_CHECK(out[0].data2 == 100);
    ZERO_CHECK(out[1].type == MidiEventType::NoteOff);
    ZERO_CHECK(out[1].data1 == 60);
}

ZERO_TEST(MidiParser, RunningStatus) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0x90, 60, 100, 62, 90, 64, 0}; // third is NoteOn vel 0 = off
    p.feed(bytes, sizeof(bytes), out);
    ZERO_CHECK(out.size() == 3);
    ZERO_CHECK(out[1].data1 == 62);
    ZERO_CHECK(out[2].type == MidiEventType::NoteOn && out[2].data2 == 0);
    ZERO_CHECK(out[2].isNoteOff());
}

ZERO_TEST(MidiParser, ControlChangeAndProgramChange) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0xB0, 7, 127, 0xC1, 5};
    p.feed(bytes, sizeof(bytes), out);
    ZERO_CHECK(out.size() == 2);
    ZERO_CHECK(out[0].type == MidiEventType::ControlChange);
    ZERO_CHECK(out[0].data1 == 7 && out[0].data2 == 127 && out[0].channel == 0);
    ZERO_CHECK(out[1].type == MidiEventType::ProgramChange);
    ZERO_CHECK(out[1].data1 == 5 && out[1].channel == 1);
}

ZERO_TEST(MidiParser, PitchBendRange) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0xE0, 0x00, 0x00, 0xE0, 0x7F, 0x7F, 0xE0, 0x00, 0x40};
    p.feed(bytes, sizeof(bytes), out);
    ZERO_CHECK(out.size() == 3);
    ZERO_CHECK(out[0].pitchBend == -8192);
    ZERO_CHECK(out[1].pitchBend == 8191);
    ZERO_CHECK(out[2].pitchBend == 0);
}

ZERO_TEST(MidiParser, RealtimeInterleaved) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0x90, 60, 0xF8, 100, 0xFA, 0xFC};
    p.feed(bytes, sizeof(bytes), out);
    // Clock arrives between data bytes and must not disturb running status.
    ZERO_CHECK(out.size() == 4);
    ZERO_CHECK(out[0].type == MidiEventType::Clock);
    ZERO_CHECK(out[1].type == MidiEventType::NoteOn);
    ZERO_CHECK(out[1].data1 == 60 && out[1].data2 == 100);
    ZERO_CHECK(out[2].type == MidiEventType::Start);
    ZERO_CHECK(out[3].type == MidiEventType::Stop);
}

ZERO_TEST(MidiParser, SysExAccumulation) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0xF0, 0x7E, 0x00, 0x06, 0x01, 0xF7};
    p.feed(bytes, sizeof(bytes), out);
    ZERO_CHECK(out.size() == 1);
    ZERO_CHECK(out[0].type == MidiEventType::SysEx);
    ZERO_CHECK(out[0].sysex.size() == 4);
    ZERO_CHECK(out[0].sysex[0] == 0x7E);
}

ZERO_TEST(MidiParser, SysExBounded) {
    MidiParser p(16); // tiny cap
    std::vector<MidiEvent> out;
    std::vector<std::uint8_t> bytes = {0xF0};
    for (int i = 0; i < 1000; ++i) bytes.push_back(0x41);
    bytes.push_back(0xF7);
    p.feed(bytes.data(), bytes.size(), out);
    ZERO_CHECK(out.size() == 1);
    ZERO_CHECK(out[0].sysex.size() == 16);
}

ZERO_TEST(MidiParser, SongPositionPointer) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0xF2, 0x01, 0x02};
    p.feed(bytes, sizeof(bytes), out);
    ZERO_CHECK(out.size() == 1);
    ZERO_CHECK(out[0].type == MidiEventType::SongPositionPointer);
    ZERO_CHECK(out[0].data1 == 1 && out[0].data2 == 2);
}

ZERO_TEST(MidiParser, GarbageIgnored) {
    MidiParser p;
    std::vector<MidiEvent> out;
    const std::uint8_t bytes[] = {0x55, 0x66, 0xF6, 0x90, 60, 100};
    p.feed(bytes, sizeof(bytes), out);
    ZERO_CHECK(out.size() == 1);
    ZERO_CHECK(out[0].type == MidiEventType::NoteOn);
}

ZERO_TEST(MidiQueue, FifoOrder) {
    MidiEventQueue q(8);
    for (int i = 0; i < 5; ++i)
        ZERO_CHECK(q.push(MidiEvent{MidiEventType::NoteOn, 0, static_cast<std::uint8_t>(60 + i), 100, 0, 0, {}}));
    MidiEvent ev;
    for (int i = 0; i < 5; ++i) {
        ZERO_CHECK(q.pop(ev));
        ZERO_CHECK(ev.data1 == 60 + i);
    }
    ZERO_CHECK(!q.pop(ev));
}

ZERO_TEST(MidiQueue, BoundedOverflowLatches) {
    MidiEventQueue q(4); // capacity rounds to 4; holds 3
    for (int i = 0; i < 3; ++i) ZERO_CHECK(q.push(MidiEvent{MidiEventType::NoteOn, 0, 60, 100, 0, 0, {}}));
    ZERO_CHECK(!q.push(MidiEvent{MidiEventType::NoteOff, 0, 60, 0, 0, 0, {}})); // dropped
    ZERO_CHECK(q.overflowed());
    // Consumer still gets the 3 queued events; overflow flag is latched until cleared.
    std::vector<MidiEvent> out;
    ZERO_CHECK(q.drain(out, 16) == 3);
    ZERO_CHECK(q.overflowed());
    q.clearOverflow();
    ZERO_CHECK(!q.overflowed());
}
