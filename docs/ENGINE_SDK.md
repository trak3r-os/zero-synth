# Engine SDK

## C++ interface (static engines, current)

`src/core/engine.h` — every engine implements `SynthEngine`:

- `initialize(sampleRate, maxBlockSize)` — preallocate everything here.
- `noteOn/noteOff(note, velocity, sampleOffset)` — **v1 engines quantize
  `sampleOffset` to the next block boundary** (SINE ignores it). True
  sample-accurate timing is a host-side responsibility in a later phase;
  engines that need it must implement it themselves.
- `handleEvent(MidiEvent)` — CC, pitch bend, clock…
- `setParameter(id, normalized)` / `getParameter(id)` — normalized 0..1,
  stable numeric IDs defined by the engine.
- `parameterDescriptors()` — drives UI, MIDI map, presets, TRACK3R LINK.
- `process(left, right, frames)` — the real-time render call.

`EngineInfo` carries id, name, version, author, license, category, maxVoices,
supported sample-rate range.

## C ABI for external plugins (planned, Phase 6)

A versioned C ABI (`sdk/zero_engine_abi.h`) will let third parties ship `.so`
engines without sharing a C++ ABI across toolchains:

- `uint32_t zero_abi_version()` must return `ZERO_ENGINE_ABI_VERSION`.
- Opaque `zero_engine_t*` handle; functions for info, params, note on/off,
  process with preallocated buffers.
- Engines are switched outside the audio path with a short crossfade.

First generation ships **static engines only** (simpler validation), as
decided in the roadmap.

## Building blocks for new engines

- `src/engines/va_engine_base.{h,cpp}` — `VaEngineBase`. Owns everything that is
  not sound design: descriptors, parameter smoothing, MIDI, voice allocation and
  stealing, sustain, mono and legato priority, a control clock of 16 samples, DC
  blocking and the output limiter. A derived engine starts, controls and renders
  voices. `p()` is the smoothed value, `target()` the value as set, `pi()` an
  enum index. In `voiceStart()` read `target()` for anything latched per note
  (glide time, envelope times): `p()` may still be on its way.
- `src/engines/fx_rack_engine.{h,cpp}` — wraps any engine in the effects rack
  (parameter ids 101..109). The registry applies it to every built-in engine.
- `src/dsp/` — oscillators, ladder / diode / state-variable filters, envelopes,
  effects, modal banks, strings, waveguides, reed, horn, flap and glottal models,
  and `fast_math.h` with cheap replacements for libm.
- `src/core/patch_randomizer.{h,cpp}` — breeds patches for any engine from its
  presets and auditions them on a scratch instance. An engine needs no code for
  it, only descriptors with a `group` and a few presets.

`process()` **adds** into the buffers it is given; the caller clears them.

What a new engine must pass: the `EngineStress` suite (runs for every registered
engine), `zero-engine-check --presets presets --engine ID`, and
`zero-engine-bench --engine ID --presets presets` **on a Pi Zero** (the project
keeps every factory preset at or below 60 % of the CPU at full polyphony).
