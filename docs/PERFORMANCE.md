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

## Load of every engine and preset on the Pi Zero (2026-12-26)

`zero-engine-bench --presets presets` on the board, one core at 1 GHz, 44.1 kHz. Load is the CPU time to render
divided by the time rendered, with every voice of the engine sounding, and the best of six quarter-second slices. "Default" is the engine as it starts, without effects;
presets include the effects they use. Single blocks can take longer; the slowest block of the daemon is in the notes below the table.

| Engine | Voices | Default | Presets, median | Heaviest preset |
| --- | --- | --- | --- | --- |
| `sine` | 8 | 9.9 % | 20.4 % | 42.7 % (`prism_pick`) |
| `westcoast` | 6 | 20.8 % | 28.7 % | 52.3 % (`night_machinery`) |
| `fm` | 8 | 23.0 % | 30.8 % | 55.8 % (`chrome_brass`) |
| `digital` | 4 | 16.9 % | 22.0 % | 56.0 % (`paper_violins`) |
| `gfunk` | 1 | 8.2 % | 17.9 % | 25.2 % (`sunset_whistle`) |
| `chorus_poly` | 6 | 26.8 % | 33.7 % | 41.4 % (`ice_pick`) |
| `ladder_mono` | 1 | 10.2 % | 19.7 % | 29.0 % (`gate_runner`) |
| `oracle` | 5 | 27.7 % | 37.9 % | 54.9 % (`radio_storm`) |
| `layered_pcm` | 6 | 27.0 % | 38.7 % | 51.5 % (`trance_lattice`) |
| `padsynth` | 6 | 28.8 % | 48.0 % | 56.4 % (`ember_coast`) |
| `analog` | 8 | 15.4 % | 18.3 % | 54.3 % (`quad_wall`) |
| `phase` | 8 | 13.7 % | 20.2 % | 49.4 % (`window_pane`) |
| `lofi` | 8 | 11.4 % | 20.2 % | 38.2 % (`menu_chords`) |
| `trio` | 8 | 15.6 % | 25.0 % | 51.6 % (`hyper_trio`) |
| `noise` | 8 | 16.1 % | 37.7 % | 53.3 % (`metal_choir`) |
| `wheel` | 8 | 12.6 % | 30.7 % | 54.7 % (`rotor_collapse`) |
| `fm6` | 10 | 22.3 % | 31.1 % | 46.9 % (`star_collapse`) |
| `physical` | 6 | 20.1 % | 27.2 % | 36.5 % (`street_organ`) |
| `plaits` | 6 | 26.5 % | 42.4 % | 56.2 % (`glass_harmonium`) |
| `drum` | 6 | 6.3 % | 10.8 % | 20.6 % (`gong_shadow`) |
| `beatbox` | 12 | 33.0 % | 38.5 % | 48.9 % (`space_lagoon`) |
| `soline` | 16 | 26.4 % | 35.6 % | 46.9 % (`parlour_keys`) |
| `viper` | 6 | 39.5 % | 30.8 % | 54.6 % (`aurora_skin`) |
| `hypersaw` | 8 | 44.9 % | 44.9 % | 55.3 % (`tunnel_stab`) |
| `jove` | 8 | 37.0 % | 44.5 % | 56.1 % (`bell_foundry`) |
| `acid` | 1 | 15.2 % | 17.3 % | 26.1 % (`random_walker`) |
| `mutant` | 8 | 25.3 % | 35.4 % | 49.0 % (`gated_heaven`) |
| `wavescan` | 8 | 41.4 % | 39.0 % | 53.7 % (`pulse_engine`) |
| `motor` | 3 | 18.1 % | 18.7 % | 50.0 % (`iron_comet`) |
| `rotor` | 4 | 14.3 % | 19.5 % | 50.0 % (`drone_halo`) |
| `critter` | 8 | 21.7 % | 28.5 % | 51.4 % (`elephant_section`) |
| `elements` | 8 | 29.0 % | 37.8 % | 58.1 % (`reactor_leak`) |
| `dubsiren` | 4 | 38.1 % | 17.9 % | 41.6 % (`war_horn`) |
| `gizmo` | 6 | 19.3 % | 21.8 % | 30.5 % (`saucer_departs`) |
| `brown` | 6 | 30.6 % | 29.6 % | 44.6 % (`swamp_pad`) |
| `tract` | 6 | 28.3 % | 40.1 % | 54.3 % (`horror_breath`) |

- All 2132 presets: median 29.2 %, 128 above 50 %, none above 60 %.
- The daemon in real time (ALSA Loopback, 256 frames, `SCHED_FIFO`), each engine for 14 s with 8-note chords, fast notes
  and four moving macros: 0 xruns, 0 clips. Slowest block 3.77 ms of 5.80 ms (`tract`). Default patches only.
- The whole effects rack adds about 13 to 16 %.
- Not measured: the new engines over the USB sound card, and periods of 64 or 128 frames.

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

(Before the engine was rewritten on 2026-12-26.) `chorus_poly` with 8 simultaneous notes was at the limit of the Pi Zero at every block size, and the pattern across sizes
was not monotonic (cause not found). Only three engines and one chord were tried. The service unit therefore defaults to
256 (`ZERO_BLOCK` in `/etc/zero-os/zero-os.env` overrides it); the bench board runs 128.

The audio-thread DSP load is also shown on the OLED Home screen as `CPU nn%` (not whole-system CPU).

## To measure on device

CPU load, max block time, xrun count, clip count, boot time, polyphony per
engine — via `zero-usb-diag`, the service journal, and `scripts/benchmark.sh`.
Fill this document with real numbers as they are collected.
