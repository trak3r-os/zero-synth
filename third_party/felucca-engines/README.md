# Felucca-Engines (vendored subset)

Vendored from https://github.com/hugelton/Felucca-Engines at commit
9a304aac5b2c29b14f38b8c7777f2dea5531bb92 — MIT licensed (see LICENSE).

Files kept: `src/felucca_engine.h`, `src/dsp.c`, `src/eng_analog.c`,
`src/eng_phase.c`, `tools/gen_engine_tables.py`, and the generated
`fe_tables_44100.h` (44.1 kHz tables, `python3 tools/gen_engine_tables.py`).

ZERO-OS builds the ANALOG and PHASE engines from these files through the
narrow C bridge in `src/engines/felucca/felucca_bridge.c`. The upstream
reference renders (`tests/golden.txt`, 122 renders) were reproduced byte for
byte on the review host before vendoring. See THIRD_PARTY.md.
