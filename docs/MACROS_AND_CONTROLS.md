# Macros, MIDI CC map and local panel

Every engine exposes **four macros** with stable parameter IDs **21..24**
and names that describe their real DSP function. They are reachable from:

- the **Tracker** (TRACK3R-OS) via MIDI CC — CC numbers equal the parameter
  IDs, so **CC 21..24** drive macros 21..24 on the active engine;
- the **local panel** (OLED + encoder or five buttons), see
  `docs/PANEL.md`;
- presets (normalized values for IDs 21..24).

Common MIDI map (all engines):

| MIDI | Action |
| --- | --- |
| Note On/Off | voices (velocity drives level + timbre) |
| CC 7 | engine VOLUME descriptor |
| CC 21..24 | engine macros 21..24 (stable IDs) |
| CC 64 | sustain pedal |
| CC 120 / 123 | all sound off / all notes off |
| Pitch bend | ±2 semitones |

The macro names of all engines, and every other parameter with its id and range,
are in [ENGINES.md](ENGINES.md), generated from the code.

For most engines a macro is a second handle on a parameter that also has an id of
its own (CUTOFF, for instance): both ids always read the same value.

CC 1 (mod wheel) and channel pressure are vibrato and brightness on most synths;
the simulators give the wheel a job of their own (throttle, echo feedback, squeeze).

Effects rack: ids 101..109 exist on every engine (FX DRIVE, FX BASS, FX CHORUS,
FX PHASER, DLY TIME, DLY FDBK, DLY MIX, REV SIZE, REV MIX). They are stored in
presets and in TRACK3R LINK snapshots, and are off unless a preset turns them on.

Concrete modulation routes implemented per engine:

- **velocity → timbre**: West Coast PM index and FM modulation index scale
  with velocity (plus level); Digital excitation brightness scales with
  velocity + STRIKE;
- **envelope → timbre**: West Coast LPG envelope closes volume and filter
  cutoff together; Digital amp envelope gates the model output;
- **LFO → musical target**: West Coast LFO modulates the wavefolder drive;
  G-Funk voice has delayed vibrato (ramps in ~0.4 s after each note-on) on
  frequency, ±0.5 st max at full depth.

The MACROS screen shows the active engine's four macros (IDs 21..24) with their
actual labels and values, and Home shows a macro for a moment when a controller
moves it. All other parameters are on the SOUND screen. Lead patches on `gfunk` default to
GLIDE / VIBRATO / BRIGHT / RELEASE; bass patches reuse the same IDs (short
GLIDE, no VIBRATO, BRIGHT as cutoff, RELEASE as tail).

Parameter changes are smoothed (about 8 ms), so Tracker automation of CC 21..24
is click-free and block-size independent. When the engine is silent there is
nothing to click: values that arrive together with a note count from its first
sample, so a preset change or a tracker step never bends the note it belongs to.
