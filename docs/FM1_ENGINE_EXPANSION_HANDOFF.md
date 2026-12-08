# ZERO-OS handoff — expand the FM-1 engine library

Work in `~/Code/zero-synth` under [AGENTS.md](../AGENTS.md). Implement the
largest useful set of **distinct, playable engines** that the audited source
and the original Raspberry Pi Zero can support. Favor direct ports of
licensed DSP and original factory patches. Count variants of the same
algorithm as models or patches. Complete each engine through the registry,
daemon, renderer and panel, then continue with the next viable candidate.

The current registry contains `sine`, `westcoast`, `fm`, `digital`,
`gfunk`, `analog` and `phase`. ANALOG and PHASE already use the pinned
Felucca-Engines MIT bridge. Reuse it and preserve the existing IDs,
normalized presets and macro behavior. The issues with macro aliases,
DEC and mismatched preset IDs from the earlier review have fixes in the
current tree. Start from the code and the latest
[development status](DEVELOPMENT_STATUS.md). [Registry](../src/core/engine_registry.cpp),
[Felucca bridge](../src/engines/felucca/felucca_bridge.c),
[provenance](../THIRD_PARTY.md).

Review baseline on Linux x86_64: Release builds with and without ALSA
passed 134/134 unit cases and 21/21 CTest entries, including the new
[`suite_track3r_link`](../tests/test_track3r_link.cpp).

## 1. Complete all six Felucca-Engines ports

The [Felucca-Engines snapshot already pinned in ZERO-OS](https://github.com/hugelton/Felucca-Engines/tree/9a304aac5b2c29b14f38b8c7777f2dea5531bb92)
has four MIT engines beyond ANALOG and PHASE. Port all four from this
revision. Keep the 44.1 kHz tables and 32-frame bridge, and validate both
the upstream render contract and the ZERO-OS integration.

| Port order | Engine | What to implement and audition |
| --- | --- | --- |
| 1 | `lofi` | Pulse, triangle, saw, shift-register noise and 4-bit wave memory. Preserve the stepped envelope and the upstream `amp` hook. Make pitch sweep and sample-hold behavior audible in a chip bass and a broken lead. Keep the arpeggiator off in factory patches meant for Tracker sequencing. |
| 2 | `trio` | Three oscillators, ring modulation, hard sync, combined waveforms and multimode filter. Voice a funk brass stab, a ring-modulated lead and a sync bass. Compare it with the existing ANALOG bank so the difference is audible. |
| 3 | `noise` | Filtered noise, clocked LFSR, random impulses and sample hold. Voice a dusty percussion hit and a pitched metallic texture. Test deterministic seeded renders, note tracking and bounded output at the highest resonance. |
| 4 | `wheel` | Drawbar organ with key click, harmonic percussion and drive. Start with dry organ and funk-comping presets, then measure rotary processing. The pinned source uses shared `drw_t`, `drw_v` and the host's `trk` array. Put drawbar/rotor and voice state into each engine instance through an attributed MIT adaptation before integration. Test simultaneously prepared instances and percussion's single-trigger behavior. |

Use the [upstream minimal host](https://github.com/hugelton/Felucca-Engines/blob/9a304aac5b2c29b14f38b8c7777f2dea5531bb92/tests/fe_host.c)
to check when `note_on`, `block`, `amp`, `render` and any `post` hooks
run. Reproduce the upstream reference before adjusting its gain or exposing
controls. Copy only the needed files, retain notices, and document original
files and local changes in `THIRD_PARTY.md`. Describe waveform labels and
integer steps explicitly so every promised value is reachable from the panel.

## 2. Bring in more sound families

Complete the DSP and an audible patch bank for each row. FM6 and PHYSICAL
still follow [their focused handoff](FM1_NEXT_PORTS_HANDOFF.md). If a
dependency audit stalls one port, advance another.

| Candidate | Source path and first delivery |
| --- | --- |
| `fm6` | Use Felucca's Apache-2.0 [FM6 core](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/firmware/src/fm6_core.c) or the pinned Apache-2.0 [Google MSFA implementation](https://github.com/google/music-synthesizer-for-android/tree/f67d41d313b7dc85f6fb99e79e515cc9d208cfff/app/src/main/jni). Audit the exact dependencies and rate tables. Felucca's parent glue and generator carry GPL-3.0-only headers, and the core's FM buses need instance-local scratch. Ship a real six-operator voice with a small verified algorithm set, keys, bell and bass. Expand algorithms and user DX7 patch import after native patches work. |
| `physical` | Use Felucca's MIT [physical DSP source](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/firmware/src/phys_dsp.c) with an original adapter. Deliver modal tine and mallet first, then membrane or plucked string as actual working models. Set resonator and delay memory bounds at creation. Use [FiMba-1](https://github.com/jadamsowers/fm1-fimba) for auditioning modal instrument behavior. |
| FM-1 Windsynth / GATOR models | Port selected DSP directly from the pinned [Mutable Instruments Plaits tree](https://github.com/pichenettes/eurorack/tree/f4cfa7697095a28d292bff758beb51deb49b5a86/plaits/dsp) and its pinned `stmlib` submodule `e3bd7c9cc00e4364166f9905c0509b6ffd0535ec`. Start with Harmonic Additive and String Machine. Continue with Swarm, Wave Terrain, Particle and Chord if each compiles and adds a useful sound. Prefer one shared adapter with stable model IDs. Audit per-file MIT notices, tables, assets and dependencies. Derive pitch and controls at 44.1 kHz and replace any Cortex-M-only paths with portable equivalents. [Windsynth reference](https://github.com/jcroft/fm1-windsynth), [GATOR integration reference](https://github.com/joakimeriksson/fm1-dock). |
| `drum` | Take Felucca/X0X as a musical reference. Build a small sequencer-friendly kit from original voices or audited files in the [pinned DaisySP tree](https://github.com/daisyaudio/DaisySP/tree/2c72eaf9eac5fc0dca1919d65d606da907832618/Source/Drums). Give kick, snare and hats distinct MIDI notes, velocity and choke behavior. Add clap and tom once the core kit is stable. [X0X](https://github.com/charlesvestal/fm1-x0x). |
| `sample` and granular models | Plan for the playing styles in Felucca SAMPLE, SLICE and GRAIN. Start with one-shot, pitched sample playback and slices in one sampler. Use original implementation and user WAVs or original/explicitly licensed samples. Add a granular voice with bounded grain count, interpolation, pitch and density after the sample path works. Load and validate files on the control side. [Felucca engine source tree](https://github.com/hugelton/Felucca/tree/a099e112dafc1654127ad5c9e560257dd0d31159/firmware/src). |
| `ambient` | Audition the pad and bell in [AMB-1's pinned MPL-2.0 DSP](https://github.com/charlesvestal/fm1-amb/blob/9157f7687812ac7128564d96264036e701131587/app/dsp/amb.c). Audit the subset and its dependencies. If it is reusable under its file-level terms, retain notices and matching source. Start with one playable pad or bell and expose its timbre and envelope. Keep phrase generation in the Tracker. |

Plaits, Felucca and the current ZERO-OS engines overlap in virtual analog,
phase distortion, formants, FM and folded waveforms. Add another variant
only after showing that the new algorithm or controls offer an audible
capability. Treat seeded particles and noise as instruments with bounded
voices, releases and repeatable render fixtures.

## 3. Keep auditioning the wider FM-1 scene

Use the [FM1 Dock module inventory](https://github.com/joakimeriksson/fm1-dock/blob/bda19b5c9b4c72b1581593818c5bd38ca82cb7e8/LICENSING.md)
to trace each engine to its original files. The following are sound and
workflow references until their proposed DSP subsets and distribution terms
are reviewed:

| Firmware | Feature worth carrying over |
| --- | --- |
| OberVave, FM-106, Scintilla, CS-1 and Melodee Prophet | Warm poly articulation, PWM chorus, ring modulation and expressive layered brass. Reuse ANALOG/TRIO and add only distinct voice or effect work. [OberVave](https://github.com/zvenson/obervave), [Melodee](https://github.com/keremimo/melodee). |
| X0X and DUB-1 | Accent/slide acid voice and performance-ready tape-echo stabs. Keep sequencing in the Tracker. Implement one good acid voice and one shared effect path where the source terms permit. [X0X](https://github.com/charlesvestal/fm1-x0x), [DUB-1](https://github.com/sbegueria/fm1-dub). |
| MONK-1 and FiMba-1 | Expressive choir vowels and velocity-sensitive tine articulation. Extend Digital or PHYSICAL when it makes a clear difference. [MONK-1](https://github.com/charlesvestal/fm1-monk), [FiMba-1](https://github.com/jadamsowers/fm1-fimba). |
| JIANT FM and Prysm | Audition grain clouds, pitched bytebeat and wavetable FM. Compare with the sampler, PHASE and FM before choosing a separate engine. [JIANT FM](https://github.com/workeffortwaste/JIANT), [Prysm](https://github.com/NicholasPratt/Prysm). |

Treat all entries as source-level Linux DSP work. Keep binary-only M-VAVE
SDK engines, hardware boot code and third-party factory ROM banks out of
the source port under the project rules. For GPL-covered candidates, a
direct port that changes distribution obligations calls for an owner
decision. A separate library name or plugin file alone does not settle
those obligations. Keep that decision off the critical path by continuing
with verified-source candidates and independently implemented ideas.
[Official FM1 Open licensing](https://github.com/m-vave/fm1_open#license),
[Felucca license inventory](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/LICENSING.md).

## Integration needed for a larger library

- Fix the OLED Engine and Preset list viewport. The cursor already moves
  through the entire catalog, while the draw code always displays the first
  six rows. Keep the selected row visible and test more than six engines
  and presets with both control layouts. The current panel can create a
  local engine when it selects a new ID. Send a selection command to the
  daemon in live mode and show the acknowledged active engine.
  [Panel model](../src/ui/panel_model.cpp).
- Keep MIDI, panel and future Song Link commands safe under concurrent
  input. The current panel and MIDI reader can both push to the queue
  declared single-producer/single-consumer. Use one producer per queue
  or a single control-side dispatcher. Decode and validate presets,
  prepare new engine instances and allocate buffers off the audio thread.
  The render thread applies prepared changes at block boundaries and
  publishes bounded snapshots for the panel. Keep versioned preset IDs
  compatible with the [existing Song Link codec](../src/link/track3r_link.cpp)
  and the [Tracker app handoff](TRACK3R_TMOD_HANDOFF.md).
  [Daemon](../src/app/daemon_main.cpp),
  [queue contract](../src/core/midi_event_queue.h).
- Tune factory patches for simultaneous notes and automation. Keep one
  live engine at a time under this handoff. Set four meaningful macros per
  engine or model using the existing CC 21–24 conventions, and make the
  daemon, OLED, preset loader and renderer agree on each value.

## Acceptance and continuation

For every model, record the upstream project, commit, file-level notices,
dependencies, patches, host commands and target status in
[`THIRD_PARTY.md`](../THIRD_PARTY.md) and
[`DEVELOPMENT_STATUS.md`](DEVELOPMENT_STATUS.md). Use one original patch
that demonstrates its characteristic sound and a second where it matters
musically. Generate comparable 44.1 kHz stereo WAVs with matched MIDI,
velocity and macro sweeps. Check intended audible changes, headroom before
limiting, pitch, note release, panic, high notes, patch round-trip,
out-of-quantum blocks and independent live instances. Run Release with
ALSA and ASan/UBSan on the host as each batch lands.

Build against an ARMv6 hard-float Raspberry Pi OS sysroot. Once the Zero
boots from a working SD card, measure per-engine maximum block time,
comfortable voice count, xruns, USB hotplug and MIDI-to-audio latency
through **Tracker → Pi 5 Audioface → ZERO-OS → Tracker USB Return**.
Continue host ports while board measurements are pending. A host test
can establish an engine's behavior. The original Zero establishes its
real-time voice cap.

Start with LOFI and TRIO, complete NOISE and WHEEL, then keep progressing
through FM6, PHYSICAL and the model banks above. When one candidate
cannot progress, record the exact blocker and continue with the next
independent engine. The handoff is finished when each viable entry has a
playable, tested implementation or a concrete remaining blocker.
