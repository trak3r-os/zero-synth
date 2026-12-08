<div align="center">

# ZERO-OS

**A multi-engine hardware synthesizer for the original Raspberry Pi Zero — the sound companion of the Polyend Tracker running [TRACK3R-OS](https://github.com/trak3r-os).**

[![Release CI](https://github.com/trak3r-os/zero-synth/actions/workflows/ci.yml/badge.svg?event=release)](https://github.com/trak3r-os/zero-synth/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![CMake](https://img.shields.io/badge/build-CMake-064F8C?logo=cmake&logoColor=white)
![Target](https://img.shields.io/badge/target-Raspberry%20Pi%20Zero%20(ARMv6)-C51A4A?logo=raspberrypi&logoColor=white)
![No NEON](https://img.shields.io/badge/ARMv6-no%20NEON-informational)
![Audio](https://img.shields.io/badge/audio-ALSA%20direct-green)
![Engines](https://img.shields.io/badge/engines-19-orange)
![Presets](https://img.shields.io/badge/factory%20presets-62-orange)
![Status](https://img.shields.io/badge/status-pre--alpha%20%C2%B7%20hardware%20validation-yellow)

![ZERO-OS OLED panel screens (simulator render)](docs/images/oled-sheet.png)

<sub>The nine frames above are the firmware's own panel screens (Home and its menu selector, Engine list, macro edit, Performance, xrun, and the Settings screen idle, editing and scrolled), drawn through the same
SSD1306 framebuffer the panel worker flushes to the OLED. They are **simulator renders**,
not photographs of a physical display (see [Verification](#verification-status)).</sub>

</div>

---

ZERO-OS turns a **Raspberry Pi Zero (the original one — BCM2835, ARM1176JZF-S, 1 GHz, 512 MB, no NEON, no Wi-Fi)**
into a standalone synth module. It boots straight into the instrument: no desktop, no keyboard, no monitor.
Notes and macros arrive over MIDI, the sound leaves over ALSA, and a 128×64 OLED with one rotary encoder is the
whole user interface.

> Small hardware. Many sounds. Open architecture.

- **19 synthesis engines** behind one Engine SDK — subtractive, FM, phase distortion, physical modelling, Plaits models, drums, pads…
- **62 factory presets**, versioned JSON, validated against the engine id.
- **Four stable macros per engine (CC 21–24)** so a Tracker track can sweep any engine the same way.
- **Real-time safe audio path**: ALSA directly, preallocated buffers, a bounded MIDI event queue, no allocation or I/O in the audio thread, xruns counted and reported.
- **Hardware-independent core**: the DSP, parameters, presets, panel model and the TRACK3R LINK protocol build and test on any Linux/macOS host.

## Working with the Polyend Tracker

ZERO-OS is designed as a **sound expander for the Tracker**. The Tracker runs [TRACK3R-OS](https://github.com/trak3r-os)
(an open firmware for the Polyend Tracker hardware); a Raspberry Pi 5 "Audioface" hosts both USB devices.

```
                USB MIDI                              USB MIDI (ALSA seq)
 Polyend Tracker ───────────►  Pi 5 Audioface  ───────────►  ZERO-OS (Pi Zero)
 (TRACK3R-OS)   ◄───────────   (USB host)      ◄───────────  engines → ALSA / UAC2
                USB audio                              synthesized audio return
```

What that gives a musician — and how much of it exists today:

| Capability | Status |
| --- | --- |
| Tracker notes, velocity, pitch bend, sustain play the active ZERO-OS engine | Implemented (MIDI parser + ALSA sequencer input). Verified on a real Pi Zero through the ALSA Loopback bench, **not yet with a Tracker attached**. |
| Tracker CC 21–24 sweep the four macros of whichever engine is loaded | Implemented and unit-tested; the same CC numbers work for every engine. |
| ZERO-OS audio returns into the Tracker mixer over USB (UAC2, 44.1 kHz) | Path verified against TRACK3R-OS sources ([integration notes](docs/TRACK3R_INTEGRATION.md)); the UAC2 gadget profile is scripted but **pending a physical test**. |
| **TRACK3R LINK**: save the sounding engine + patch inside a Tracker song, restore it later | Wire protocol (SysEx v2) and the daemon-side snapshot/restore are implemented and tested ([protocol](docs/TRACK3R_LINK_PROTOCOL.md)). Live LINK is **disabled in the installed service** until a thread-ownership issue is fixed (tracked in [DEVELOPMENT_STATUS](docs/DEVELOPMENT_STATUS.md)). |
| **ZERO LINK** — the on-Tracker app (`zero-link.tmod`) with *Capture* / *Restore* | **Not built yet.** It needs the Tracker-side MIDI-out/SysEx host capability ([handoff](docs/TRACK3R_TMOD_HANDOFF.md)). |

### Where ZERO LINK will live on the Tracker

TRACK3R-OS loads apps as `.tmod` modules from the SD card; they are launched from the **MODULES** screen.
The two screens below are real renders from the TRACK3R-OS simulator (`o3sim`) showing that screen and a
running app (the MIDI Monitor, useful to watch ZERO-OS traffic). **ZERO LINK is not among them — it does not
exist yet**; this is the place it will appear.

<p align="center">
  <img src="docs/images/tracker-modules.png" width="48%" alt="TRACK3R-OS MODULES screen (simulator)">
  <img src="docs/images/tracker-midimon.png" width="48%" alt="TRACK3R-OS MIDI Monitor app (simulator)">
</p>

## The panel (OLED + encoder)

One 128×64 SSD1306/SH1106 and one EC11 encoder navigate six screens: **rotate** to move the highlight, **push** to select, **hold** to go back. They are drawn graphically — header band, voice pips, load/peak meters, macro sliders, scrollable lists — through `drawPanel()` in [panel_view.cpp](src/ui/panel_view.cpp). The 16×8 text frame (`PanelModel::renderLines()`) remains for the terminal simulator and tests.

| Screen | What it shows |
| --- | --- |
| **Home** | Engine, preset, live voice count, output meter, MIDI lamp, audio status, and a menu selector (rotate, push to enter) |
| **Engine** | Pick any of the registered engines |
| **Preset** | Factory and user presets of the active engine |
| **Macros** | The four engine macros with bars; encoder edits live |
| **Performance** | Voices, render load, worst block time, peak level, xruns, late blocks — from an audio-owned telemetry snapshot |
| **Settings** | Brightness, auto-dim and minimum-brightness sleep timers, dim level, flip 180°, encoder direction — applied live, saved on confirm |

<p align="center">
  <img src="docs/images/oled-engine.png" width="32%" alt="Engine screen">
  <img src="docs/images/oled-performance-details.png" width="32%" alt="Performance details">
  <img src="docs/images/oled-voice-cap.png" width="32%" alt="Voice cap reached">
</p>

Regenerate every screenshot with `zero-oled-shot --out docs/images` (built with the other tools).
Details: [Panel](docs/PANEL.md), [OLED navigation handoff](docs/OLED_NAVIGATION_HANDOFF.md).

## Engines

| Family | Engines |
| --- | --- |
| Reference / West Coast / FM | `sine`, `westcoast` (complex oscillator), `fm` (4-op, 3 topologies), `fm6` (6-op) |
| Digital / G-funk | `digital` (formant + wavetable), `gfunk` |
| Original synths (this project, MIT) | `chorus_poly` (Juno-style 6-voice), `ladder_mono` (4-pole ladder mono), `layered_pcm` (two-tone layered loops), `padsynth` (spectral pads) |
| Felucca-Engines ports (MIT) | `analog`, `phase`, `lofi`, `trio`, `noise`, `wheel` |
| Physical / modelled / percussive | `physical` (modal, membrane, string), `plaits` (string, modal, particle), `drum` (analog kick, snare, hat) |

Every engine implements the same [Engine SDK](docs/ENGINE_SDK.md), exposes macros on CC 21–24
([map](docs/MACROS_AND_CONTROLS.md)) and ships factory presets ([format](docs/PRESET_FORMAT.md)).
Engines never touch hardware; they only see the SDK interfaces.

## Verification status

Honest accounting, per [AGENTS.md](AGENTS.md): *simulator* and *real hardware* are kept apart.

| Check | Result | Where |
| --- | --- | --- |
| Release build + test suite | 27/27 CTest | Linux x86_64, g++ 13.3 |
| ASan + UBSan build + test suite | 27/27 CTest, 205/205 unit cases | Linux x86_64 |
| Native ARMv6 build of the tree on the board, installed with `scripts/install.sh` | daemon `v6KZ`/`VFPv2`, no ARMv8 instructions; audio thread `SCHED_FIFO` 20 | Pi Zero Rev 1.3 |
| Systemd service, MIDI → engine → ALSA audio | note on sent through ALSA seq; audio captured from the ALSA Loopback, peak 11450/32767, 0 full-scale samples | Pi Zero Rev 1.3 |
| Daemon CPU on the bench (chorus_poly, after notes) | audio thread 8 % user, 0 % system (before the flush-to-zero fix: 82-87 % system) | Pi Zero Rev 1.3 |
| OLED screens | rendered through the real framebuffer code | **simulator only** |
| Physical OLED + encoder, I2S DAC, MIDI DIN | not tested | pending hardware |
| USB gadget (UAC2 + MIDI) with Audioface and a Tracker | not tested | pending hardware |
| **Standalone profile** — Pi Zero as USB host, Tracker as UAC2+MIDI device (44.1 kHz, S16_LE stereo → Tracker USB RETURN) | Daemon-side discovery (stable card id / USB VID:PID, never card index), sequencer connect, and hot-plug reconnect with backoff are implemented and unit-tested (31/31 CTest on x86_64, ALSA and non-ALSA builds). Profile switch `scripts/set-profile.sh` tested in dry-run/apply/idempotency against a temp `config.txt`. **Not run on a Pi Zero with a Tracker** — power delivery over the OTG data port is hardware-pending. | simulator-tested; hardware pending — see [docs/USB_HOST.md](docs/USB_HOST.md) |
| ZERO LINK on the Tracker | not implemented | — |

See [docs/DEVELOPMENT_STATUS.md](docs/DEVELOPMENT_STATUS.md) for the dated evidence and open issues.

## Quick start

### On any Linux or macOS host

```bash
git clone git@github.com:trak3r-os/zero-synth.git && cd zero-synth
scripts/build.sh                     # configure + build (Release)
scripts/test.sh                      # run the test suite
scripts/render-demo.sh demo.wav 4 sine   # MIDI notes -> engine -> WAV
build/tools/zero-render-preset --engine chorus_poly --preset presets/chorus_poly/polar_keys.json --out out.wav
```

`libasound2-dev` is optional on a development host: without it the real-time ALSA backends are skipped and
everything else (DSP, tests, WAV rendering, panel simulator) still builds and runs.

### On the Raspberry Pi Zero (Raspberry Pi OS Lite 32-bit)

```bash
sudo scripts/install-dependencies.sh
scripts/build.sh
sudo scripts/install.sh              # systemd service, tools, factory presets
sudo scripts/setup-hardware.sh       # I2C OLED + encoder
```

The service runs as an unprivileged `zero-os` user; PCM device and engine come from `/etc/zero-os/zero-os.env`.
For a bench test with no sound card, load `snd-aloop`, set `ZERO_PCM=hw:CARD=Loopback,DEV=0` and capture from
`hw:CARD=Loopback,DEV=1`. Full guide: [Installation](docs/INSTALLATION.md), [USB gadget](docs/USB_GADGET.md),
[Hardware and pinout](docs/HARDWARE.md).

### Enclosure

The 3D-printable case (tub, lid and encoder knob, STL) is in [hardware/enclosure/](hardware/enclosure/), with the
OLED and encoder wiring through the case and the one-time GPIO14 setup. The fit of the board, OLED and encoder
has not been checked in this repository yet.

### Try the panel without hardware

```bash
build/tools/zero-panel-sim --engine chorus_poly     # w/s/a/d move, Enter select, t = telemetry scenarios
build/tools/zero-oled-shot --out /tmp/shots          # PNG screenshots of every screen
```

## Architecture

```
MIDI bytes ─► MidiParser ─► MidiEvent ─► (bounded queue) ─► SynthEngine ─► ALSA / WAV
                                              ▲
 OLED + encoder ─► PanelModel ─────────────────┤   TRACK3R LINK (SysEx) ─► snapshot / restore
```

```
src/
├── core/       parameters, Engine SDK, registry, voice manager, MIDI event queue
├── audio/      backend interface, ALSA backend, offline backend, WAV writer
├── midi/       event model, byte parser, ALSA sequencer backend
├── dsp/        oscillators, envelopes, filters
├── engines/    the 19 engines (+ vendored cores behind narrow C bridges)
├── ui/         panel model, SSD1306 framebuffer, GPIO input, panel worker
├── link/       TRACK3R LINK protocol
└── presets/    versioned JSON presets
presets/        62 factory presets, one folder per engine
hardware/       3D-printable enclosure (STL) and its install notes
tools/          zero-os-daemon, zero-render-preset, zero-panel-sim, zero-oled-shot, ...
tests/          unit suites registered with CTest
docs/           architecture, protocol, hardware, status, handoffs
```

Rules that bind every contributor are in [AGENTS.md](AGENTS.md): ARMv6 baseline (no NEON), C++17, ALSA direct,
no Python or desktop stack in the audio path, nothing allocated, logged or locked in the audio thread, and no
claim of "tested" without an executed command.

## Documentation

[Architecture](docs/ARCHITECTURE.md) · [Engine SDK](docs/ENGINE_SDK.md) · [Porting an engine](docs/ENGINE_PORTING.md) ·
[Preset format](docs/PRESET_FORMAT.md) · [MIDI](docs/MIDI_IMPLEMENTATION.md) · [Macros](docs/MACROS_AND_CONTROLS.md) ·
[TRACK3R integration](docs/TRACK3R_INTEGRATION.md) · [LINK protocol](docs/TRACK3R_LINK_PROTOCOL.md) ·
[User manual](docs/USER_MANUAL.md) · [Testing](docs/TESTING.md) · [Performance](docs/PERFORMANCE.md) · [Roadmap](docs/ROADMAP.md)

## License

MIT — see [LICENSE](LICENSE). Vendored third-party DSP (Felucca-Engines, FM6/msfa, Plaits, DaisySP, physical-modelling
code) keeps its own license and attribution in [THIRD_PARTY.md](THIRD_PARTY.md).
