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

## Measured on the Pi Zero (2026-12-09)

Details and limits in [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md); reproduce with
`scripts/latency-bench.sh` and `zero-latency-probe`.

- Daemon xruns with 8 held notes on `sine` over 20 s: 0 with `SCHED_FIFO`, 33-46 without (Loopback, 256-frame blocks).
- MIDI-to-sound latency on the Loopback capture side: about 19-20 ms or about 40-41 ms depending on the run,
  independent of real-time scheduling; cause not established.

## To measure on device

CPU load, max block time, xrun count, clip count, boot time, polyphony per
engine — via `zero-usb-diag`, the service journal, and `scripts/benchmark.sh`.
Fill this document with real numbers as they are collected.
