# ZERO-OS continuation handoff — ANALOG and PHASE review, then FM6 and PHYSICAL

Review date: 2026-12-08. Work in `~/Code/zero-synth` under
[`AGENTS.md`](../AGENTS.md). Continue
[the FM-1 ports handoff](FM1_ENGINE_PORTS_HANDOFF.md) from section 2 after
the focused fixes below.

## What was delivered

- `analog` and `phase` are registered ZERO-OS engines alongside `sine`,
  `westcoast`, `fm`, `digital` and `gfunk`. Their C99 bridge hosts Felucca's
  fixed-point engines. The C++17 adapter uses 44.1 kHz tables and buffers
  arbitrary caller blocks into 32-frame quanta. Tests cover two interleaved
  instances, equivalent blocks, pitch, velocity, release, panic and the
  eight-voice output ceiling in the host render.
- The vendored Felucca-Engines MIT payload is pinned to
  `9a304aac5b2c29b14f38b8c7777f2dea5531bb92`. This review compared the
  license, four C source/header files and generator byte for byte with the
  upstream checkout and regenerated the identical 44.1 kHz header.
  Running the upstream host with the vendored files overlaid reproduced
  all 122 golden renders. The ZERO-OS adapter has its own regressions.
  [Provenance](../THIRD_PARTY.md),
  [C bridge](../src/engines/felucca/felucca_bridge.c),
  [adapter tests](../tests/test_felucca_ports.cpp).
- Factory presets are Warm Stab, PWM Brass and Sync Bass for ANALOG, and
  Glass Keys, Moving Lead and Metal Stab for PHASE. The review re-rendered
  all 18 WAV variants in a temporary directory. They were 44.1 kHz stereo
  S16, the highest peak was 0.8144 full scale and the rail count was zero.
  Offline daemon smoke renders for Warm Stab and Glass Keys were audible.
  [Render script](../scripts/render-ports-demo.sh).
- Fresh x86_64 Release with ALSA against real libasound and a separate
  ALSA-free Debug build with strict ASan/UBSan each passed **115/115 unit
  cases and 20/20 CTest entries**. ARMv6 cross-build, physical voice caps,
  panel behavior and the full Audioface/Tracker audio path remain pending.

## 1. Fix shared integration before extending it

1. **Unify macro aliases.** The adapter stores a write to ID 21–24, then
   sends the existing EDIT target value to the DSP. A MIDI CC writes the
   EDIT target and leaves the reported macro value stale. The review
   reproduced both paths, and all six plain/macro WAV pairs were byte
   identical. Route CC, panel, preset, renderer and get/set through one
   canonical value per target. Keep the existing IDs. Define how a v1
   preset containing both IDs resolves conflicts, preserving the audible
   values of the shipped patches, where EDIT currently takes precedence.
   Test direct writes and CC at endpoints and intermediate values, preset
   round-trip, panel value and a measurable output difference.
   [Alias implementation](../src/engines/felucca/felucca_port_engine.cpp).
2. **Make DEC audible.** The bridge stores DEC but its decay stage uses a
   fixed shift. A held ANALOG note rendered identically with DEC at 0 and
   1. Apply the declared decay control to time toward sustain and test
   two very different settings with the same held note.
   [Envelope implementation](../src/engines/felucca/felucca_bridge.c#L173).
3. **Reuse preset validation.** The daemon rejected mismatched engine IDs
   along its normal loader path, while `zero-render-preset --engine analog
   --preset presets/phase/glass_keys.json` succeeded in the probe. Have the
   renderer and panel call the same validated loader and reject a mismatch
   before applying any parameter. Check that the normal render still
   loads a matching preset. [Preset renderer](../tools/render_preset.cpp).
4. **Preserve real-time thread ownership.** The daemon block hook constructs
   and reserves an event vector on each audio block. Allocate the event
   storage before starting the worker, preserve the bounded drain and keep
   UI parameter/preset writes on the same command path as MIDI. The panel
   worker currently receives a direct pointer to the live engine. Verify
   both paths with a host integration test. The C bridge also assigns a
   file-scope `fe_cur`; the current ANALOG and PHASE sources use the track
   pointer passed to them. Remove unnecessary shared writes or pass explicit
   context before extending the bridge to a core that uses host globals.
   The existing isolation test interleaves calls on one thread.
   [Daemon block hook](../src/app/daemon_main.cpp),
   [bridge](../src/engines/felucca/felucca_bridge.c#L29).

## 2. First new engine — FM6

Audit [Felucca's Apache-2.0 FM6 core](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/firmware/src/fm6_core.c)
at `a099e112dafc1654127ad5c9e560257dd0d31159`. It expects a 32-frame
quantum, a Q15 sine table with an endpoint guard, and FM6-specific rate
constants and lookup tables. Inventory their provenance and formats.
The parent firmware's `eng_fm6.c` glue and `tools/gen_tables.py` both carry
GPL-3.0-only headers. Use original ZERO-OS glue and derive any needed
tables from independently reusable sources or documented formulas.
Compare pitch and envelope times to a host reference before voicing
patches. Record the exact source, dependencies, tables, notices and changes
in `THIRD_PARTY.md`. [Pinned license inventory](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/LICENSING.md).

- Add a separate `fm6` engine ID. Map the six operator ratios, levels and
  envelopes and three representative algorithms through stable parameter IDs.
  Keep the existing `fm` presets compatible. Give the panel four practical
  live macros and the core an operator-editing path.
- Move the core's mutable `fm6_bus` scratch into per-instance storage.
  Keep operator phase, feedback and voice envelope state separate for
  each voice. Prepare patches off-thread and deliver changes at render
  boundaries through the existing control path.
- Deliver an original electric piano, inharmonic bell and percussive bass.
  Test A440, bend, independent sustained notes, Note Off, CC64, panic,
  macro automation, gain and fixed-quantum behavior. Include two-instance
  tests before raising polyphony. User-supplied DX7 SysEx import can follow
  after the native patch mapping and validation work.

## 3. Second new engine — PHYSICAL

Start with the modal resonator and exciter from Felucca's
[MIT `phys_dsp.c`](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/firmware/src/phys_dsp.c).
Its adjacent `eng_phys.c` has a GPL-3.0-only header. Extract the licensed
DSP subset, audit supporting tables and use an original adapter.

Ship a playable modal tine first, with original kalimba and bright mallet
presets. Add a muted string when the actual string model is integrated.
Surface Brightness, Decay, Strike and Structure on the existing panel
and MIDI macro map. Test strike-to-silence behavior, pitch versus note,
velocity-to-timbre, bounded decay extremes, fast retrigger, panic and
instance independence. Allocate resonator and any future delay-line state
during setup.

## Completion evidence

Integrate each engine with the registry, daemon, panel and
`zero-render-preset`. Run Release with ALSA and the sanitizer suite
after each slice. Generate comparable original presets and WAVs with
measured unclipped output and demonstrate audible macro sweeps.

Build against an ARMv6 hard-float Raspberry Pi OS sysroot. Check the ELF
attributes and runtime dependency baseline. Measure block time, voice caps,
xruns, hotplug recovery and latency on the original Pi Zero. Use the
existing routing, **Tracker MIDI → Pi 5 Audioface → ZERO-OS → Audioface →
Tracker USB Return**, at 44.1 kHz stereo. Update
[`DEVELOPMENT_STATUS.md`](DEVELOPMENT_STATUS.md) with commands and record
host, cross-build and hardware results separately.

WHEEL, Plaits/Windsynth and AMB-1 remain audition candidates from the
previous brief. Pick the next one after FM6 and PHYSICAL have audible
renders and a measured hardware budget.
