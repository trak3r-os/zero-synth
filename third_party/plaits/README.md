# Plaits DSP subset (vendored)

Vendored from https://github.com/pichenettes/eurorack at commit
`f4cfa7697095a28d292bff758beb51deb49b5a86` (Plaits DSP) and its pinned
`stmlib` submodule https://github.com/pichenettes/stmlib at commit
`e3bd7c9cc00e4364166f9905c0509b6ffd0535ec` — all **MIT** (Emilie Gillet /
Mutable Instruments; see `stmlib/LICENSE` and the per-file headers).

Vendored files (unmodified except one attributed change):

- `plaits/dsp/dsp.h` — **local change**: `kSampleRate`/`kCorrectedSampleRate`
  48000/47872.34 → 44100 (ZERO-OS runs at 44.1 kHz), marked in the file.
- `plaits/dsp/engine/engine.h`, `string_engine.*`, `modal_engine.*`,
  `particle_engine.*` — the three models we drive (STRING, MODAL, PARTICLE).
- `plaits/dsp/physical_modelling/` (`delay_line.h`, `string.*`,
  `string_voice.*`, `modal_voice.*`, `resonator.*`),
  `plaits/dsp/noise/` (`particle.h`, `dust.h`, `clocked_noise.h`,
  `fractal_random_generator.h`, `smooth_random_generator.h`),
  `plaits/dsp/fx/` (`fx_engine.h`, `diffuser.h`, `low_pass_gate.h`).
- `plaits/resources.h` + `plaits_luts.cc` — **our extraction**: only
  `lut_stiffness` (66) and `lut_svf_shift` (258) from the 378 KB upstream
  `resources.cc`, the two LUTs the vendored code references. The full
  wavetable/chord tables are NOT vendored.
- `stmlib/` — `stmlib.h`, `dsp/{dsp,units,polyblep,filter}.h`,
  `utils/{random,buffer_allocator}.h`, `LICENSE`.

Not vendored: `voice.cc`/`voice.h` (the upstream 16-engine wrapper with the
full resources) — ZERO-OS drives the model engines directly through their
`Engine::Render(EngineParameters, ...)` interface with its own original
adapter (`src/engines/plaits_engine.{h,cpp}`).
