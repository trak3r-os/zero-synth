# Third-party material

## Vendored code

### Felucca-Engines (all six cores: ANALOG, PHASE, LOFI, TRIO, NOISE, WHEEL) — MIT

- **Source**: https://github.com/hugelton/Felucca-Engines
- **Commit**: `9a304aac5b2c29b14f38b8c7777f2dea5531bb92`
- **License**: MIT (see `third_party/felucca-engines/LICENSE`;
  Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments).
  The parent Felucca firmware has its own licensing and is NOT vendored.
- **Files reused** (in `third_party/felucca-engines/`): `src/felucca_engine.h`,
  `src/dsp.c`, `src/eng_analog.c`, `src/eng_phase.c`, `src/eng_lofi.c`,
  `src/eng_trio.c`, `src/eng_noise.c`, `src/eng_wheel.c`,
  `tools/gen_engine_tables.py`, and the generated `fe_tables_44100.h`
  (44.1 kHz tables, produced by the vendored generator).
- **Local changes** (attributed MIT adaptation, documented in the file
  headers): `src/eng_wheel_state.h` (new) + `src/eng_wheel.c` — upstream keeps
  WHEEL's drawbar/rotor and per-voice state in the file-scope arrays
  `drw_t[NPART]` / `drw_v[NPART][NVOICE]` and finds the part as `t - trk`;
  ZERO-OS runs NPART = 1 per instance and needs independent instances, so the
  state types moved to `eng_wheel_state.h` and each instance carries them in
  its own `track_t` (`wheel`, `wheel_v[]`); `eng_wheel.c` accesses
  `t->wheel` / `t->wheel_v[vi]` instead. Second local change: `src/dsp.c`
  `mulq15()` forms its product in 64 bits (was a signed 32-bit multiply that
  overflowed, undefined behaviour, in NOISE's pink/brown colour mix, e.g.
  `70835 * 32760`; found with UBSan by the `EngineStress` suite, 2026-12-08);
  results are identical whenever the old product did not overflow. Third:
  the generated `fe_tables_44100.h` `pitch_inc()` clamps its argument to the
  documented 0..2047 (TRIO's interval/detune sums go past it; the shift
  `10 - o` then went negative, undefined). The generator
  `tools/gen_engine_tables.py` emits this function: it is patched the same way
  so a regeneration does not lose the clamp. No DSP arithmetic changed: a host
  built from the vendored adapted WHEEL renders bit-identical to upstream's
  `tests/golden.txt` wheel lines (verified on the review host). All other
  vendored files are unmodified. The ZERO-OS host adapter
  (`src/engines/felucca/felucca_bridge.c` + `felucca_port_engine.*`) is
  original code that includes the vendored sources in the order the upstream
  README requires and drives them through a narrow C API (now with the
  upstream `amp` hook wired in for LOFI's stepped envelope).
- **Verification**: upstream `tests/run.sh` at this commit reproduced all
  122 golden 44.1 kHz reference renders byte for byte and passed strict
  ASan/UBSan at 44.1/48/96 kHz on the review host before vendoring; the
  vendored copy was re-verified the same way, and the ZERO-OS bridge passes
  a strict ASan/UBSan probe (chords, sweeps, panic, non-32 blocks) across all
  six engines.
- **Dependencies**: none (fixed-point C99, no libc calls in the render path).
  Tables are pregenerated for 44.1 kHz; other rates need the vendored
  generator at build time.

### FM6 core (msfa C port) — Apache-2.0

- **Source**: https://github.com/hugelton/Felucca
- **Commit**: `a099e112dafc1654127ad5c9e560257dd0d31159`
- **License**: Apache-2.0 (see `third_party/fm6-core/LICENSE`; SPDX header in
  the file: Copyright 2012 Google Inc., 2016-2025 Pascal Gauthier, C port for
  Felucca 2026 Leo Kuroshita, Hügelton Instruments). The msfa core is the
  6-operator FM engine of Dexed (`Source/msfa`).
- **Files reused** (in `third_party/fm6-core/`): `fm6_core.c` — **unmodified**
  upstream file. NOT vendored: the parent firmware's `eng_fm6.c` glue and
  `tools/gen_tables.py` are GPL-3.0-only; ZERO-OS uses its own original
  bridge instead.
- **Generated tables**: `third_party/fm6-core/fm6_tables_44100.h`, produced
  by our original MIT generator `tools/gen_fm6_tables.py` implementing the
  msfa start-up formulas (Apache-2.0, Google Inc.: `Exp2::lookup`,
  `Freqlut::lookup`, `Lfo` unit/lforatio + rate table, `PitchEnv::unit_`,
  note `osc_freq` detune/fine curves, AMS constants) at FS = 44100 Hz,
  CTL = 32.
- **Host adapter** (original, MIT): `src/engines/fm6/fm6_bridge.c` includes
  the vendored core in one C99 translation unit with the MIT Felucca-Engines
  `SINE` table (`fe_tables_44100.h`) and drives it through a narrow `fm6_*`
  API; `src/engines/fm6_engine.{h,cpp}` is the C++17 `SynthEngine`
  (`fm6`, 6 voices, 44.1 kHz only, parameter ids base 0x10000).
- **Verification**: host tests `tests/test_fm6.cpp` (suite `Fm6`, 11 cases):
  A440 pitch, +2 st bend, release, sustain pedal, panic, two-instance
  isolation, block-size independence, bounded 6-voice chord, macro aliases,
  factory presets. Full suite 172/172 in Release and strict ASan/UBSan.

### Physical-modeling DSP (resonator / membrane / string) — MIT

- **Source**: https://github.com/hugelton/Felucca
- **Commit**: `a099e112dafc1654127ad5c9e560257dd0d31159`
- **License**: MIT (see `third_party/phys-dsp/LICENSE`; SPDX header in the
  file: Copyright (c) 2020 Electrosmith, Corp, Emilie Gillet — DaisySP's
  `Resonator`/`ModalVoice`/`String`/`StringVoice`/`Dust`, ported to
  fixed-point C for Felucca 2026 by Leo Kuroshita, Hügelton Instruments).
- **Files reused** (in `third_party/phys-dsp/`): `phys_dsp.c` — **unmodified**
  upstream file. NOT vendored: the parent firmware's `eng_phys.c` glue is
  GPL-3.0-only. The file is self-contained (own sin/exp2/tan polynomials, no
  external tables, no includes; all functions static).
- **Host adapter** (original, MIT): `src/engines/physical/phys_bridge.c`
  includes the vendored source in one C99 translation unit and drives the
  three models (MODAL bar/tine, MEMB membrane, STRING) through a narrow
  `phys_*` API with per-voice instance-local state and 32-sample blocks;
  `src/engines/physical_engine.{h,cpp}` is the C++17 `SynthEngine`
  (`physical`, 6 voices, 44.1 kHz only, parameter ids base 0x20000, voices
  reaped below -84 dBFS).
- **Verification**: host tests `tests/test_physical.cpp` (suite `Physical`,
  10 cases): all three models sound, pitch octave ratio, strike-to-silence
  with voice reaping, velocity-to-timbre, decay extremes, retrigger, panic,
  two-instance isolation, block-size independence, bounded chord, macro
  aliases, factory presets. Full suite 187/187 in Release and strict
  ASan/UBSan.

### Plaits DSP subset (string / modal / particle models) — MIT

- **Source**: https://github.com/pichenettes/eurorack @
  `f4cfa7697095a28d292bff758beb51deb49b5a86`, `stmlib` submodule
  https://github.com/pichenettes/stmlib @ `e3bd7c9cc00e4364166f9905c0509b6ffd0535ec`
  (both MIT, Emilie Gillet / Mutable Instruments).
- **Files reused** (in `third_party/plaits/`): the three model engines
  (`string_engine`, `modal_engine`, `particle_engine`), their dependency
  closure (`physical_modelling/`, `noise/`, `fx/`, `dsp/engine/engine.h`),
  the stmlib subset (`stmlib.h`, `dsp/{dsp,units,polyblep,filter,cosine_oscillator,parameter_interpolator,atan,hysteresis_quantizer,limiter}.h`,
  `dsp/units.cc`, `utils/{random,random.cc,buffer_allocator}.h`, `LICENSE`),
  and `plaits/resources.h`.
- **Local changes** (attributed, MIT permits): `plaits/dsp/dsp.h` runs at
  44100 Hz instead of the upstream 48000/47872.34 (marked in the file);
  `plaits_luts.cc` is our extraction of only `lut_stiffness`/`lut_svf_shift`
  from the 378 KB upstream `resources.cc` (not vendored).
  Not vendored: `voice.cc`/`voice.h` (the upstream 16-engine wrapper).
- **Host adapter** (original, MIT): `src/engines/plaits_engine.{h,cpp}` drives
  the model engines directly through `Engine::Render(EngineParameters, ...)`
  with 12-sample block buffering, per-voice arenas and a typed holder
  (plaits::Engine's dtor is non-virtual upstream). Engine `plaits`,
  6 voices, 44.1 kHz, parameter ids base 0x30000. Built with `-DTEST`
  (stmlib's portable host path, no ARM asm).
- **Verification**: suite `Plaits` (7 cases) in `tests/test_plaits.cpp`.

### DaisySP drums (kick / snare / hi-hat) — MIT

- **Source**: https://github.com/daisyaudio/DaisySP @
  `2c72eaf9eac5fc0dca1919d65d606da907832618` — MIT (Copyright (c) 2020
  Electrosmith, Corp, Emilie Gillet; `third_party/daisysp/LICENSE`).
- **Files reused** (in `third_party/daisysp/`): `Drums/analogbassdrum.*`,
  `Drums/analogsnaredrum.*`, `Drums/hihat.*`, `Filters/svf.*`,
  `Synthesis/oscillator.*`, `Utility/dsp.h`. Only `Utility/dsp.h` is changed
  (attributed, MIT permits): the `vmaxnm`/`vminnm` inline asm is limited to
  Cortex-M7 and ARMv8 (`ZERO_HAS_VMAXNM`), because the upstream guard
  (`__arm__`) also matched the Pi Zero's ARMv6, which has no such instruction.
  `Utility/custom_dsp.h` is our empty replacement for the upstream user hook
  that `dsp.h` includes at its end.
- **Host adapter** (original, MIT): `src/engines/drum_engine.{h,cpp}` —
  engine `drum`, note-mapped kit (<38 kick, 38..41 snare, >=42 hat), 6 voices,
  8..96 kHz, parameter ids base 0x40000, voices reaped below -54 dBFS.
- **Verification**: suite `Drum` (7 cases) in `tests/test_drum.cpp`.

### Auditioned, not ported

- **AMB-1** (charlesvestal/fm1-amb @ `9157f768`, MPL-2.0): the DSP is a
  generative ambient piece (`en_play` grows chords/loops/drums; no per-note
  voice API), which does not fit ZERO-OS's note-based `SynthEngine` — the
  handoff itself keeps phrase generation out of the engine. Not vendored.

## Original work

Everything else in this repository is original work under the MIT license,
including:

- the West Coast wavefolder (`src/dsp/wavefolder.h`), low-pass gate chain,
  and the FM/digital/gfunk engines (`src/engines/`);
- the digital wavetables (`src/engines/digital_engine.cpp`, generated at
  init, band-limited by construction) and the vowel formant tables
  (classic average formant values, original arrangement);
- the original synth engines `chorus_poly`, `ladder_mono`, `layered_pcm`
  and `padsynth` (`src/engines/chorus_poly_engine.*`,
  `ladder_mono_engine.*`, `layered_pcm_engine.*`, `padsynth_engine.*`),
  including the generated loop/sample tables (layered_pcm's 8-table bank
  and padsynth's seeded spectral profiles, both produced at initialize by
  original additive generators with splitmix32 seeds);
- all presets in `presets/` and all demo renders in `samples/`.

No DSP code was ported from Plaits/Braids, DaisySP, Dexed, STK or any other
FM-1 firmware; the four-operator FM engine and the four synth engines are
original designs inspired by the M-VAVE FM-1 / Juno-60 / Minimoog / JV-1080
feature sets — inspiration only, no code or wavetable data reused. The
PADsynth table method (public-domain description) is implemented in
original code in `src/engines/padsynth_engine.cpp`.

Future ports (Plaits, DaisySP, Dexed, FM6, physical models, AMB-1, ...) are
governed by `docs/ENGINE_PORTING.md`, `docs/FM1_ENGINE_PORTS_HANDOFF.md` and
`docs/FM1_ENGINE_EXPANSION_HANDOFF.md`; each will be registered here with:

- original repository and commit used
- license
- files reused and modifications
- dependencies, limitations, measured performance
