# ZERO-OS handoff — porting M-VAVE FM-1 synth engines

Follow [GFUNK_HANDOFF.md](GFUNK_HANDOFF.md) first. Work in
`~/Code/zero-synth` under [AGENTS.md](../AGENTS.md). Use the actual state
of the G-funk bank, daemon and panel at the start of this work. Keep
existing engine and parameter IDs and preset behavior.

Port the sound-generating source code of selected FM-1 instruments into
native ZERO-OS engines. Keep Tracker sequencing, the ZERO-OS panel and
presets, and the Pi 5 Audioface USB routes. The target remains the original
ARMv6 Raspberry Pi Zero, 44.1 kHz stereo over the existing ALSA/UAC2 path.
Compile the upstream DSP on Linux with the ZERO-OS host as the adapter.
The FM-1 bootloader, hardware SDK, sequencer, screen, radio and update
protocol are outside this task.

## 1. Port Felucca ANALOG, then PHASE

Start with the separately published [Felucca-Engines source at the revision
used by Felucca](https://github.com/hugelton/Felucca-Engines/tree/9a304aac5b2c29b14f38b8c7777f2dea5531bb92).
The engine sources, shared DSP and table generator at this revision carry
MIT notices. The parent Felucca firmware has its own licensing.
On the review host, `sh tests/run.sh` at this revision reproduced all 122
44.1 kHz reference renders and passed the strict ASan/UBSan runs at 44.1,
48 and 96 kHz. This is the upstream host baseline. ZERO-OS integration and
ARMv6 measurements are pending.

| Order | Source and sound | First playable result |
| --- | --- | --- |
| 1 | [ANALOG](https://github.com/hugelton/Felucca-Engines/blob/9a304aac5b2c29b14f38b8c7777f2dea5531bb92/src/eng_analog.c), dual oscillators, sub, PWM, sync and multimode filter | Ship an analog voice that does warm chord stabs and PWM brass. Add a bass patch if it offers a distinct sound alongside the G-funk bank. Start with a conservative mono mode and validate a small polyphonic chord with the voice cap measured on the Pi Zero. |
| 2 | [PHASE](https://github.com/hugelton/Felucca-Engines/blob/9a304aac5b2c29b14f38b8c7777f2dea5531bb92/src/eng_phase.c), phase distortion and wavefolding | Add a glassy keys patch, a moving digital lead and a metallic stab. Expose phase distortion and the second oscillator or wave through live macros. Make the sonic difference from the existing wavetable and wavefolder engines audible in the demo. |

Use the upstream [minimal host](https://github.com/hugelton/Felucca-Engines/blob/9a304aac5b2c29b14f38b8c7777f2dea5531bb92/tests/fe_host.c)
to understand the render contract. Compile the C99 sources and the minimum
C bridge in a dedicated C target with a narrow C API. Implement the
`SynthEngine` adapter in C++17. Retain the upstream fixed-point control
scaling, DSP and render order for the reference port. Keep voice and patch
state instance-local so the control worker can prepare a second engine
instance while another plays.

The source contract uses rate-specific, build-time tables and a 32-frame
render quantum. Generate the 44,100 Hz tables outside the audio thread
and reproduce them in the build. Accept arbitrary caller blocks by
preserving control timing and handling partial chunks according to the
upstream contract. Check Note On/Off and macro edits near block boundaries
at 32, 64, 128 and 256 frames, including a non-multiple of 32. Report
supported rates accurately. For a renderer at 48 kHz, build matching
tables or have the tool use a supported rate.

Use two independent instances in a regression test. Apply different
patches and notes, process in interleaved calls and check that each
matches its isolated reference output. Compare the upstream single-note
and chord fixtures at equivalent settings before patch voicing.

If the G-funk handoff already delivered a capable virtual analog engine,
compare it with ANALOG and ship a second analog engine only if it adds a
distinct sound such as sync, filter morphing or a useful polyphonic mode.
Continue directly with PHASE if the existing engine already meets the
analog targets.

## 2. Add FM6 and one physical instrument

- **FM6**. Audit Felucca's Apache-2.0
  [`fm6_core.c`](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/firmware/src/fm6_core.c),
  its tables and dependencies using the pinned
  [license inventory](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/LICENSING.md).
  Retain notices for the usable pieces and write a ZERO-OS host adapter.
  The adjacent `eng_fm6.c` glue is GPL-3.0-only. If an essential table
  or dependency cannot be reused under its terms, generate new data from
  documented formulas or use an independently licensed upstream MSFA
  component after checking its files. Use a new engine ID and leave the
  four-operator engine available to existing presets.
- Start FM6 with operator editing, per-voice feedback, three tested
  algorithms and original electric-piano, bell and bass patches. Validate
  note sustain and release with chords. Add further algorithms and,
  separately, user-supplied DX7 voice import once parameter mapping and
  limits are verified. Validate checksums and reject unsupported data
  with a clear error if import is implemented. Use original test patches.
- **PHYSICAL**. Port one model from Felucca's MIT
  [`phys_dsp.c`](https://github.com/hugelton/Felucca/blob/a099e112dafc1654127ad5c9e560257dd0d31159/firmware/src/phys_dsp.c),
  which adapts DaisySP physical models. Start with a modal tine or
  plucked string. The first patches should cover a kalimba-style strike,
  a muted string and a bright mallet. Expose useful controls for
  brightness, decay, excitation and structure. Audit each supporting file
  and write new voice integration. Use
  [FiMba-1's modal instrument description](https://github.com/joakimeriksson/fm1-dock/blob/bda19b5c9b4c72b1581593818c5bd38ca82cb7e8/README.md)
  as a musical reference.

## 3. Audition additional candidates

| Candidate | What to bring across |
| --- | --- |
| **Felucca WHEEL** | A drawbar organ with percussion and controllable key click, useful for funk and chord work. Use its [MIT engine source](https://github.com/hugelton/Felucca-Engines/blob/9a304aac5b2c29b14f38b8c7777f2dea5531bb92/src/eng_wheel.c). Measure the basic voice before adding rotary processing. |
| **FM-1 Windsynth / GATOR** | Pick a Plaits model only if it adds something after PHASE. Port from the [upstream Plaits source](https://github.com/pichenettes/eurorack/tree/f4cfa7697095a28d292bff758beb51deb49b5a86/plaits/dsp) and its pinned dependencies, using the [Windsynth integration](https://github.com/jcroft/fm1-windsynth) as a reference. Check the per-file MIT headers and the upstream STM32 code license. Correct the blanket GPL statement in `docs/ENGINE_PORTING.md` when recording the actual port. |
| **AMB-1** | If a texture voice is still missing, audition the pad or bell in the [MPL-2.0 source](https://github.com/charlesvestal/fm1-amb/blob/9157f7687812ac7128564d96264036e701131587/app/dsp/amb.c). Keep reused files and notices under their terms, and audit their dependencies. Expose a MIDI-playable voice without the generative song engine. |
| **OberVave, FM-106, Scintilla, DUB-1** | Use OberVave for warm polysynth articulation, FM-106 for chorus and PWM, Scintilla for ring-modulated leads, and DUB-1 for stabs with tape-style repeats. These are sound references for this pass. If a direct port becomes worthwhile, bring the exact file list and its license obligations to the owner before changing how ZERO-OS is distributed. [OberVave licensing](https://github.com/zvenson/obervave/blob/9310ae5f19d1354a438600921638cc07ce69db80/LICENSING.md), [Dock module licensing](https://github.com/joakimeriksson/fm1-dock/blob/bda19b5c9b4c72b1581593818c5bd38ca82cb7e8/LICENSING.md), [DUB-1 source](https://github.com/sbegueria/fm1-dub). |

Use source with reuse terms covering ZERO-OS. M-VAVE's official FM1 Open
app and its device engine SDK have separate terms, so its binary SDK
does not supply a portable source core for this work. Ship original
presets, wavetables and phrases, or assets with explicit reuse terms for
the target distribution. Before including third-party material, record
the URL, exact commit, files, notices, generated data, dependencies and
local changes in [THIRD_PARTY.md](../THIRD_PARTY.md). [FM1 Open licensing](https://github.com/m-vave/fm1_open#license).

## Acceptance for each port

1. Register the engine in the existing registry with a stable ID and
   normalized parameter descriptors. Make it selectable through the
   daemon and panel model, renderable through `zero-render-preset`,
   and playable via MIDI through Audioface. Use the existing macro
   mapping conventions and document any per-engine differences.
2. Deliver an original preset for each requested sound and WAV examples
   with the same MIDI and gain reference. Test A440, bend, velocity,
   release, pitch at high notes, patch round-trip, macro sweeps,
   worst-case sum and recovery from panic. Check peaks before the WAV
   writer or PCM limiter. Run sanitizer builds on the C adapter and
   fixed-point math.
3. Keep the engine audio path preallocated and hardware-independent.
   Record compiler, sysroot, ELF attributes, per-engine block time and
   measured voice cap on the original ARMv6 board. Verify the USB path
   with the actual Tracker phrase and report xruns and latency. Record
   upstream host, ZERO-OS host, cross-build and hardware results
   separately in [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md).

Complete and audition ANALOG or PHASE as the first working port before
expanding the list. Keep the existing daemon protections, MIDI routing and
OLED controls in use for each instrument.
