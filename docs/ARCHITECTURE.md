# ZERO-OS architecture

## Layer map

```
┌──────────────────────────────────────────────┐
│  UI (OLED + encoder)   UI menus, dynamic     │  ← never on the audio thread
│  Presets / persistence (JSON, atomic writes) │  ← control thread only
├──────────────────────────────────────────────┤
│  MIDI transports: ALSA seq / USB gadget / DIN │  → common MidiEvent stream
│  TRACK3R LINK (SysEx protocol)               │
├──────────────────────────────────────────────┤
│  Engine host: EngineRegistry, VoiceManager,  │  ← audio thread
│  SynthEngine instances (sine, ...)           │
│  DSP: oscillators, envelopes, filters       │
├──────────────────────────────────────────────┤
│  Audio backends: ALSA (real-time), Offline   │  ← ALSA thread renders blocks
│  WAV writer (offline render / tests)         │
└──────────────────────────────────────────────┘
```

## Real-time rules

The audio path (`SynthEngine::process`, audio backend loop) must never
allocate, lock, do I/O, touch GPIO/I2C/display, or load plugins. All buffers
are preallocated in `initialize()` / `open()`. Parameter changes and MIDI
events are applied at block boundaries. Engine switching happens outside the
audio path with a mute/crossfade.

The panel thread and the audio thread share no lock and no engine. Parameter
edits and parsed presets go to the audio thread through `EngineCommandQueue`;
parameter values, output samples for the scope, and telemetry come back through
`ParamMirror`, `ScopeTap` and `AudioTelemetryChannel`. Each of them is bounded
and preallocated. `src/app/panel_channel.h` ties them together; see
[Panel](PANEL.md#how-it-stays-out-of-the-way-of-the-audio).

## Data flow (MVP)

```
MIDI bytes → MidiParser → MidiEvent → SynthEngine::handleEvent/noteOn
                                              │
Audio backend (ALSA or Offline) ──► engine->process(L, R, frames)
                                              │
                              WAV file (offline) or ALSA PCM (real-time)
```

## Engine SDK

`src/core/engine.h` defines `SynthEngine`. Engines expose stable parameter
IDs + descriptors; the UI, MIDI map, presets and TRACK3R LINK all build on
those descriptors, so no per-engine UI code exists. Static engines are
registered in `EngineRegistry::registerBuiltinEngines()`. A versioned C ABI
for dynamic `.so` plugins is specified in `docs/ENGINE_SDK.md` (Phase 6).

## Target constraints

ARMv6, no NEON: DSP uses float32, lookup-free oscillators with polyBLEP,
control-rate parameter updates, preallocated blocks. See
`docs/PERFORMANCE.md`.
