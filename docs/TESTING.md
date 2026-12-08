# Testing

```bash
scripts/build.sh
scripts/test.sh                 # full ctest run
cd build && ctest -R suite_midi --output-on-failure   # one suite
build/tests/zero_tests --filter SineEngine             # one test
```

## Suites (36 tests, all passing on host)

- `MidiParser` (8): notes, running status, CC/PC, pitch bend range,
  real-time interleave, SysEx accumulation + bounding, SPP, garbage.
- `Parameters` (4): normalize/clamp, enumerated mapping, reset.
- `VoiceManager` (6): allocation, stealing, release preference, sustain,
  all-notes-off, retrigger.
- `Oscillator` (3), `Envelope` (1), `Filter` (2): DSP regression — frequency
  estimate, ADSR shape, DC gain, HF attenuation, NaN/inf/stability.
- `Registry`, `SineEngine` (5), `OfflineBackend`, `Preset` (4).

## Simulator vs hardware

All current tests run on the host (simulator). They do **not** prove
real-time behavior on the Pi Zero. Hardware tests (OLED, encoder, USB, ALSA
xruns) are listed as pending in `docs/DEVELOPMENT_STATUS.md` and must be run
on the device before claiming hardware support.
