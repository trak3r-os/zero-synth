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
- ALSA Loopback is **not a valid latency bench**: it ran at 100 % of real time at 256-frame periods but only 42 % at 128
  and 13 % at 64, and its 19 ms / 40 ms bimodal latency did not appear on the real USB path.

### Latency over the real USB audio path (UAC2 gadget, one host-side clock)

USB MIDI note-on from a Linux host to the board, USB audio captured on the same host; `sine`, 40 notes per run, probe
period 64 frames (1.45 ms granularity), `SCHED_FIFO` 20.

| Block (`--block`) | Median latency | Runs |
| --- | --- | --- |
| 256 | 29.8, 31.2 ms | 2 |
| 128 | 17.2, 16.7 ms | 2 |
| 64 | 9.9 ms | 1 |

With the board in its persistent audio mode and the service on 128 frames (`chorus_poly`), 30 single notes gave a
median of 16.4 ms before and 16.6 ms after a power cycle.

### Does the engine keep up at a small block? (8-note chord, 20 s, UAC2 path)

Slowest `process()` call (`worst_block_ms`, printed when the daemon stops) against the period length:

| Engine | Block | Budget | Worst block | Daemon xruns |
| --- | --- | --- | --- | --- |
| plaits | 128 / 64 | 2.90 / 1.45 ms | 2.05 / 1.15-1.31 ms | none |
| chorus_poly | 256 | 5.80 ms | 7.81 and 5.74 ms | 138 in one run of two |
| chorus_poly | 128 | 2.90 ms | 4.1-5.3 ms | hundreds in 6 of 7 runs |
| chorus_poly | 64 | 1.45 ms | 1.26-1.42 ms | none in 4 runs, about 2-13 % margin |

`chorus_poly` with 8 simultaneous notes is at the limit of the Pi Zero at every block size, and the pattern across sizes
is not monotonic (cause not found). Only three engines and one chord were tried. The service unit therefore defaults to
256 (`ZERO_BLOCK` in `/etc/zero-os/zero-os.env` overrides it); the bench board runs 128.

The audio-thread DSP load is also shown on the OLED Home screen as `CPU nn%` (not whole-system CPU).

## To measure on device

CPU load, max block time, xrun count, clip count, boot time, polyphony per
engine — via `zero-usb-diag`, the service journal, and `scripts/benchmark.sh`.
Fill this document with real numbers as they are collected.
