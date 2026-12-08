# Engine porting guide

Sources considered: Mutable Instruments eurorack (Plaits/Braids/Rings),
DaisySP, music-synthesizer-for-android, Dexed, MiniDexed, TRACK3R-OS module
SDK, Felucca / FM-1 alternative firmwares.

## Rules

1. Check the license of every file reused; record it in `THIRD_PARTY.md`
   with repo, commit, license, files reused, modifications, measured
   performance.
2. Never run proprietary FM-1 binaries; never emulate its CPU. Extract and
   adapt **algorithms** from open source only.
3. Mutable Instruments code is GPL-3.0 (Braids/Plaits) — compatible with
   this project's MIT only if re-licensed or kept in a separate GPL module;
   decide per engine and record the decision.
4. Port to ARMv6-safe C++17: no NEON, float32, bounded loops, no allocation
   in `process()`.
5. Every ported engine must pass the same DSP regression tests as built-ins
   (frequency, amplitude, continuity, stability) plus a benchmark entry.

## Candidate first ports

- Plaits macro-oscillator models (subset) — GPL-3.0, needs license decision.
- DaisySP oscillators/filters (MIT) — good first port.
- Karplus-Strong (public domain algorithm) — built-in PHYSICAL engine.
