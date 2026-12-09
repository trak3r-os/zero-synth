# Testing

```bash
scripts/build.sh
scripts/test.sh                 # full ctest run
cd build && ctest -R suite_midi --output-on-failure   # one suite
build/tests/zero_tests --filter SineEngine             # one test
```

## Suites (the first group is older; the full count is printed by `zero_tests`)

- `MidiParser` (8): notes, running status, CC/PC, pitch bend range,
  real-time interleave, SysEx accumulation + bounding, SPP, garbage.
- `Parameters` (4): normalize/clamp, enumerated mapping, reset.
- `VoiceManager` (6): allocation, stealing, release preference, sustain,
  all-notes-off, retrigger.
- `Oscillator` (3), `Envelope` (1), `Filter` (2): DSP regression — frequency
  estimate, ADSR shape, DC gain, HF attenuation, NaN/inf/stability.
- `Registry`, `SineEngine` (5), `OfflineBackend`, `Preset` (4).

## Engine stress and the engine-check tool

`EngineStress` (15 cases, `ctest -R suite_engine_stress`) runs against **every
registered engine** and every factory preset: parameter extremes (all pinned,
one at a time, out-of-range, NaN/inf), the whole MIDI range, voice floods and
the `maxVoices` cap, sample-rate/block-size matrix (`initialize()` must agree
with the rate range in `info()`), re-initialisation, release to silence,
output independent of host block size, DC offset, parameter read-back and two
instances not interfering. Build it with sanitizers to catch memory/UB bugs the
asserts cannot see:

```bash
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=undefined" \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=undefined" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-san -j && build-san/tests/zero_tests
```

`zero-latency-probe` + `scripts/latency-bench.sh rt|nonrt ENGINE` measure MIDI-to-sound latency and daemon
xruns on the board through a second daemon on an ALSA Loopback subdevice (not part of `ctest`).

`zero-engine-check [--presets presets] [--out DIR] [--engine ID]` renders a
fixed 5 s phrase (arpeggio, chord, low note, all released by 4.8 s, 10 s total)
through every engine and preset, writes one WAV each and prints peak / RMS / DC /
tail / real-time factor with a mechanical verdict. It enables flush-to-zero like
the daemon's audio thread (`--no-ftz` shows the cost without it). The same
command runs on the dev host and on the Pi, so the numbers are comparable. The
verdicts are signal checks (finite, <= 1.0, not silent, small DC, decays after
note-off, faster than real time): they do not judge how an engine sounds.

## Panel

`Panel` (`tests/test_panel.cpp`) and `PanelHw` (`tests/test_panel_hw.cpp`) cover the panel model, the worker loop and the
settings file without any hardware. Two cases use a deferred command sink that behaves like the daemon's (the edit reaches
the engine one block later): `Panel.ConfirmedMacroValueSurvivesTheAsyncCommandPath` and
`Panel.PresetTurnPreviewsAfterTheKnobRestsPushKeepsAndGoesHome`. The worker polls are simulated by calling
`pollPending()` / `pollPreview()` directly.

## Simulator vs hardware

All current tests run on the host (simulator). They do **not** prove
real-time behavior on the Pi Zero. Hardware tests (OLED, encoder, USB, ALSA
xruns) are listed as pending in `docs/DEVELOPMENT_STATUS.md` and must be run
on the device before claiming hardware support. The results of every check so far, by
machine, are in [VERIFICATION](VERIFICATION.md).
