# Performance

Target: Raspberry Pi Zero (ARMv6, 1 GHz, no NEON). All numbers must be
**measured on the device**, never estimated.

## Measured so far (host x86_64, NOT the target)

- Demo render of 4 s stereo 48 kHz sine: max block time reported by
  `zero-render-demo` (see `scripts/benchmark.sh` for the reproducible run).
- Host numbers are recorded only to catch regressions; they say nothing
  about the Pi Zero.

## Strategy for ARMv6

- float32 everywhere internally; no `double` in hot paths.
- polyBLEP oscillators instead of naive band-limited waveforms.
- Control-rate parameter updates (per block, not per sample) where inaudible.
- Preallocated buffers; zero allocation in `process()`.
- 256-frame blocks at 48 kHz → 5.33 ms budget per block; target ≤ 70% CPU
  under nominal load (8 voices sine; more complex engines less).

## To measure on device

CPU load, max block time, xrun count, clip count, boot time, polyphony per
engine — via `zero-usb-diag`, the service journal, and `scripts/benchmark.sh`.
Fill this document with real numbers as they are collected.
