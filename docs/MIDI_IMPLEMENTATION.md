# MIDI implementation

## Architecture

All transports produce the same `MidiEvent` stream (`src/core/midi_event.h`):

```
ALSA seq / USB gadget / DIN / simulator
        │  raw bytes
        ▼
MidiParser (src/midi/midi_parser.*)     ← transport-independent, tested
        │  MidiEvent
        ▼
SynthEngine::handleEvent / noteOn / noteOff
```

## Supported messages

Note On/Off (incl. velocity-0 = off), Control Change, Program Change,
Pitch Bend (−8192..8191), Channel Pressure, MIDI Clock/Start/Stop/Continue,
Song Position Pointer, SysEx (bounded buffer), All Notes Off (CC 123),
All Sound Off (CC 120), Sustain (CC 64).

Running status and real-time messages interleaved in channel streams are
handled per MIDI 1.0 spec.

## CC map (initial proposal, configurable)

```
CC 1 Modulation   CC 5 Glide     CC 7 Volume    CC 10 Pan    CC 11 Expression
CC 20 Engine Select
CC 21..28 Macros 1..8
CC 64 Sustain     CC 71 Resonance CC 72 Release CC 73 Attack
CC 74 Cutoff      CC 75 Decay     CC 79 Sustain level
CC 91 Reverb Send CC 93 Chorus Send
```

Conflicts with TRACK3R-OS CC usage must be checked against
`trak3r-os/midi/include/o3os/midi/cc_in.h` before finalizing.

## Bidirectional control

Parameter changes from the encoder are sent back as CC/SysEx (TRACK3R LINK);
changes from the Tracker update the OLED. Feedback loops are prevented by
origin tagging in the host (a change originating locally is not re-sent).
