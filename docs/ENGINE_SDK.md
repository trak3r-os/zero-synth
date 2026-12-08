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

## Current engine notes

- **SINE** (id `sine`, v0.2.0): 8 voices; MACRO1 is wired to vibrato depth
  (5 Hz, up to ±1 st); MACRO2..8 are reserved (loadable from presets, no DSP
  target yet). Detune is ±12 st, default 0 st (A4 = 440 Hz). Glide is a
  per-sample exponential slew, independent of block size.
