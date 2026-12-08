# DaisySP drums subset (vendored)

Vendored from https://github.com/daisyaudio/DaisySP at commit
`2c72eaf9eac5fc0dca1919d65d606da907832618` — **MIT** (Copyright (c) 2020
Electrosmith, Corp, Emilie Gillet; see `LICENSE` and the per-file headers).

- `Drums/analogbassdrum.{h,cpp}` (kick), `Drums/analogsnaredrum.{h,cpp}`
  (snare), `Drums/hihat.{h,cpp}` (closed/open hat).
- Dependencies: `Filters/svf.{h,cpp}`, `Synthesis/oscillator.{h,cpp}`,
  `Utility/dsp.h`, `Utility/custom_dsp.h` (our empty replacement for the
  upstream user hook that dsp.h includes at its end).
- All files unmodified. Driven by the original adapter
  `src/engines/drum_engine.{h,cpp}` (engine id `drum`).
