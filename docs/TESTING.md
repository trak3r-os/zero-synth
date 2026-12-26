# Testing

```bash
scripts/build.sh
scripts/test.sh                 # full ctest run
scripts/test-parallel.sh        # every case once, in parallel processes; much faster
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

`EngineStress` (`ctest -R suite_engine_stress`) runs against **every
registered engine** and every factory preset: parameter extremes (all pinned,
one at a time, out-of-range, NaN/inf), the whole MIDI range, voice floods and
the `maxVoices` cap, sample-rate/block-size matrix (`initialize()` must agree
with the rate range in `info()`), re-initialisation, release to silence,
output independent of host block size, DC offset, parameter read-back and two
instances not interfering, and settings that arrive with the first note counting
from its first sample. Build it with sanitizers to catch memory/UB bugs the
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

None of these need hardware. The display tests talk to a simulated SSD1306 that
interprets the real command and data bytes, so what they compare is what would be
on the glass.

| Suite (`tests/test_panel*.cpp`) | Covers |
| --- | --- |
| `Panel` | The model: navigation, edits, engine and preset choice, settings, the asynchronous command path (a deferred sink answers a block later, like the daemon) |
| `PanelHw` | Quadrature decoder, key, settings file, idle timer, worker loop |
| `PanelLink` | Everything between the panel and the audio thread: edits, patches, value mirror, scope tap; `AllThreadsAtOnce` runs them together |
| `PanelDisplay` | Partial flushes, recovery from bus errors, frames and bytes per second of every scope picture and every movement, nothing drawn in silence, behaviour on a slow bus |
| `PanelScreens` | Pages of every engine, units, steps, filter / envelope / algorithm drawings, no cut or overlapping text on any screen of any engine, user presets on disk |
| `PanelBrowse` | Preset categories, header scan against the full parser, flicks |
| `PanelRandom` | RANDOM, undo, saving a rolled sound |
| `PanelMotion` | Movements end soon and on the right picture, never delay an input, allocate nothing; the screensaver never stands still |

`--filter Panel` runs all of them. The layout check is in `tests/panel_fixture.h`
(`layoutIsClean`): call it for a new screen.

ThreadSanitizer, for the paths between the threads (`setarch -R` works around
the address space layout of newer kernels):

```bash
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_FLAGS=-fsanitize=thread -DCMAKE_C_FLAGS=-fsanitize=thread \
  -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread
cmake --build build-tsan -j --target zero_tests
TSAN_OPTIONS=exitcode=66 setarch -R build-tsan/tests/zero_tests --filter PanelLink
```

`PanelHw` reports three races there that are in the tests themselves: they look at
the model or the display while the worker thread is still running.

`zero-ui-bench [--engine ID] [--roll ENGINE]...` prints the CPU time and the I2C
bytes per frame of every screen, and the time of the slow jobs. Numbers from a PC
say nothing about the Pi; run it there. `zero-oled-shot --sheet FILE` draws every
screen into one picture: look at it after every change to the panel.

`scripts/test-parallel.sh BUILD_DIR JOBS [REGEX]` runs the cases in parallel, one
process each (`PanelHw` stays in one process, its cases share a settings file).

## Simulator vs hardware

All current tests run on the host (simulator). They do **not** prove
real-time behavior on the Pi Zero. Hardware tests (OLED, encoder, USB, ALSA
xruns) are listed as pending in `docs/DEVELOPMENT_STATUS.md` and must be run
on the device before claiming hardware support. The results of every check so far, by
machine, are in [VERIFICATION](VERIFICATION.md).
