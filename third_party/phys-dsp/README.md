# Physical modeling DSP (vendored subset)

Vendored from https://github.com/hugelton/Felucca at commit
`a099e112dafc1654127ad5c9e560257dd0d31159` — **MIT** (see `LICENSE`, the
permission notice from the file header).

- `phys_dsp.c` — unmodified upstream file. SPDX header: `MIT`, Copyright
  (c) 2020 Electrosmith, Corp, Emilie Gillet (DaisySP's `Resonator`,
  `ModalVoice`, `String`, `StringVoice`, `Dust`, `DcBlock`, `OnePole`),
  ported to fixed-point C for Felucca 2026 by Leo Kuroshita (Hügelton
  Instruments). Fixed-point models at FS = 44100 Hz with a 32-sample control
  block: a modal resonator (`px_modal_*`, bar/tine/mallet), a struck circular
  membrane (`px_memb_*`), and a string (`px_string_*`), each with per-block
  coefficient setup and per-sample run. Self-contained: own sin/exp2/tan/atan
  polynomials, no external tables, no includes; all functions static.
- `LICENSE` — the MIT permission notice carried by the file.

The parent firmware's `eng_phys.c` glue is GPL-3.0-only and is NOT vendored;
ZERO-OS drives this file through its own original bridge
(`src/engines/physical/phys_bridge.c`).
