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

Macro names per engine:

| Engine | 21 | 22 | 23 | 24 |
| --- | --- | --- | --- | --- |
| `westcoast` | FOLD (wavefolder drive) | RATIO (mod:carrier) | STRIKE (LPG pulse) | DECAY (LPG decay) |
| `fm` | RATIO (fine ratio ×) | INDEX (mod index) | FEEDBACK (bounded ≤ 0.9) | DECAY (env decay ×) |
| `digital` | VOWEL (formant morph / wavetable morph) | STRIKE (excitation punch) | DECAY (amp decay, applied on next trigger) | RESON (formant Q / fold drive) |
| `gfunk` | GLIDE (portamento 0..2 s) | VIBRATO (delayed depth) | BRIGHT (cutoff scale) | RELEASE (release time, live) |
| `analog` (FM-1 port) | CUT (filter cutoff) | RES (resonance) | DRV (drive) | MIX (osc mix) |
| `phase` (FM-1 port) | DCW (phase-distortion depth) | FOLD (sine wavefolder) | WAVE2 (alternating wave) | DTN (second-line detune) |

The `analog`/`phase` engines use parameter IDs 1..8 for the upstream EDIT
params E0..E7, 9..12 for ATK/DEC/SUS/REL, 13 FTYPE (analog LP/BP/HP), 14
VOLUME; CC 21..24 drive the macros above by aliasing those EDIT params.

Concrete modulation routes implemented per engine:

- **velocity → timbre**: West Coast PM index and FM modulation index scale
  with velocity (plus level); Digital excitation brightness scales with
  velocity + STRIKE;
- **envelope → timbre**: West Coast LPG envelope closes volume and filter
  cutoff together; Digital amp envelope gates the model output;
- **LFO → musical target**: West Coast LFO modulates the wavefolder drive;
  G-Funk voice has delayed vibrato (ramps in ~0.4 s after each note-on) on
  frequency, ±0.5 st max at full depth.

The OLED main edit page shows the active engine's four macros (IDs 21..24)
with their actual labels and values. Lead patches on `gfunk` default to
GLIDE / VIBRATO / BRIGHT / RELEASE; bass patches reuse the same IDs (short
GLIDE, no VIBRATO, BRIGHT as cutoff, RELEASE as tail).

All macro/parameter changes are smoothed per sample (10 ms one-pole), so
Tracker automation of CC 21..24 is click-free and block-size independent.
