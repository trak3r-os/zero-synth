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
![Tests](https://img.shields.io/badge/tests-237%20cases%20%C2%B7%2031%20suites-brightgreen)
![Sanitizers](https://img.shields.io/badge/ASan%20%2B%20UBSan-clean-brightgreen)

![ZERO-OS OLED panel screens](docs/images/oled-sheet.png)

<sub>The panel screens above are the firmware's own frames (Home and its menu selector, Engine list, macro edit, Performance, xrun alert, and the Settings screen idle, editing and scrolled), drawn through the same
SSD1306 framebuffer that is flushed to the OLED. They are renders of that code, not photographs.</sub>

</div>

---

ZERO-OS turns a **Raspberry Pi Zero (the original one: BCM2835, ARM1176JZF-S, 1 GHz, 512 MB, no NEON, no Wi-Fi)**
into a standalone synth module. It boots straight into the instrument: no desktop, no keyboard, no monitor.
Notes and macros arrive over MIDI, the sound leaves over ALSA, and a 128×64 OLED with one rotary encoder is the
whole user interface.

> Small hardware. Many sounds. Open architecture.

- **19 synthesis engines** behind one Engine SDK: subtractive, FM, phase distortion, physical modelling, Plaits models, drums, pads.
- **62 factory presets**, versioned JSON, validated against the engine id.
- **Four stable macros per engine (CC 21–24)**, so a Tracker track can sweep any engine the same way.
- **Real-time safe audio path**: ALSA directly, preallocated buffers, a bounded MIDI event queue, no allocation or I/O in the audio thread, xruns counted and reported.
- **Graphical OLED panel** with an encoder menu, a live audio-thread `CPU` readout and a Settings screen (brightness, auto-dim, sleep, flip, encoder direction, USB mode).
- **Two USB profiles**: gadget behind an Audioface, or standalone with the Tracker plugged straight into the Pi Zero.
- **Configurable audio block** (`--block`, `ZERO_BLOCK`, or Settings > PERIOD on the panel, applied without a restart): about 30 / 17 / 10 ms MIDI-to-sound at 256 / 128 / 64 frames on the real USB path, with the limits listed in [Performance](docs/PERFORMANCE.md).
- **3D-printable enclosure** (STL) with an OLED window, screw bosses and vents.
- **Hardware-independent core**: DSP, parameters, presets, panel model and the TRACK3R LINK protocol build and test on any Linux/macOS host.

## Working with the Polyend Tracker

ZERO-OS is a **sound expander for the Tracker**. The Tracker runs [TRACK3R-OS](https://github.com/trak3r-os)
(an open firmware for the Polyend Tracker hardware) and plays ZERO-OS like an external instrument; the audio comes
back into the Tracker mixer over USB.

Pick the profile that matches your cabling (`scripts/set-profile.sh`, then reboot):

| Profile | Cabling | Use it when |
| --- | --- | --- |
| `audioface` (default) | Pi Zero is a **USB gadget** (UAC2 audio + MIDI) plugged into a Raspberry Pi 5 "Audioface", which hosts both USB devices | You already run the rpi-audio Audioface |
| `standalone` | Pi Zero is the **USB host**; the Tracker plugs into its OTG port. The Tracker's PCM and MIDI port are found by stable identity, never by card index, and a hot-plug reconnect with backoff keeps the daemon alive when the cable moves | Just a Tracker and a Pi Zero |

```
                USB MIDI                              USB MIDI (ALSA seq)
 Polyend Tracker ───────────►  Pi 5 Audioface  ───────────►  ZERO-OS (Pi Zero)
 (TRACK3R-OS)   ◄───────────   (USB host)      ◄───────────  engines → ALSA / UAC2
                USB audio                              synthesized audio return
```

| Capability | How it works |
| --- | --- |
| Notes, velocity, pitch bend and sustain play the active engine | MIDI parser plus ALSA sequencer input |
| CC 21–24 sweep the four macros of whichever engine is loaded | The same CC numbers for every engine ([map](docs/MACROS_AND_CONTROLS.md)) |
| ZERO-OS audio returns into the Tracker mixer | UAC2, 44.1 kHz, S16_LE stereo ([integration notes](docs/TRACK3R_INTEGRATION.md)) |
| **TRACK3R LINK**: store the sounding engine and patch with a Tracker song, restore it later | SysEx wire format v2 with daemon-side snapshot and restore ([protocol](docs/TRACK3R_LINK_PROTOCOL.md)); the installed service has LINK on (`--no-link` disables it) |

**The Tracker side of LINK.** TRACK3R-OS loads apps as `.tmod` modules from the SD card, launched from the
**MODULES** screen. An app that talks to ZERO-OS needs MIDI-out and SysEx-in plus a per-song data blob;
TRACK3R-OS `v1.4.2-b1` provides both (module ABI 1.14 and 1.15, see the
[handoff](docs/TRACK3R_TMOD_HANDOFF.md)). The app is in [tracker/zero-link/](tracker/zero-link/README.md): it builds into a
`.tmod` and runs on the host against the real LINK endpoint, but **has not been run on a Tracker** and needs live LINK
enabled on the Pi first.
The two screens below are real renders from the TRACK3R-OS simulator (`o3sim`): the MODULES screen and a running
app (the MIDI Monitor, handy to watch ZERO-OS traffic).

<p align="center">
  <img src="docs/images/tracker-modules.png" width="48%" alt="TRACK3R-OS MODULES screen (simulator)">
  <img src="docs/images/tracker-midimon.png" width="48%" alt="TRACK3R-OS MIDI Monitor app (simulator)">
</p>

## The panel (OLED + encoder)

One 128×64 SSD1306 and one EC11 encoder navigate six screens: **turn** to move the highlight, **push** to select,
**hold** to go back. They are drawn graphically (header band, voice pips, load/peak meters, macro sliders,
scrollable lists) through `drawPanel()` in [panel_view.cpp](src/ui/panel_view.cpp). A 16×8 text frame
(`PanelModel::renderLines()`) drives the terminal simulator and the tests.

| Screen | What it shows |
| --- | --- |
| **Home** | Engine, preset, live voice count, output meter, MIDI lamp, audio status chip, `CPU nn%` (audio-thread DSP load, not whole-system CPU), and the menu selector |
| **Engine** | Pick any of the registered engines |
| **Preset** | Factory presets of the active engine |
| **Macros** | The four engine macros with sliders; the encoder edits live |
| **Performance** | Voices, render load, worst block time, peak level, xruns, late blocks, from an audio-owned telemetry snapshot |
| **Settings** | Brightness, auto-dim and minimum-brightness sleep timers, dim level, flip 180°, encoder direction, audio period (64 / 128 / 256 / 512 frames), USB mode (Ethernet or audio; audio has no Ethernet and no SSH). Applied live, saved on confirm |

<p align="center">
  <img src="docs/images/oled-home-menu.png" width="32%" alt="Home screen with the menu selector">
  <img src="docs/images/oled-settings-edit.png" width="32%" alt="Settings: editing the brightness">
  <img src="docs/images/oled-macro-edit.png" width="32%" alt="Macro editing">
</p>

The panel never switches the display off: after the dim time it drops to the dim level, and after the sleep time to
the minimum brightness. Any input restores full brightness. Full behaviour and wiring: [Panel](docs/PANEL.md),
[User manual](docs/USER_MANUAL.md).

## Hardware

| Part | Notes |
| --- | --- |
| Raspberry Pi Zero (original, Rev 1.3) | Raspberry Pi OS Lite 32-bit; ARMv6, hard-float, no NEON |
| SSD1306 OLED 128×64, I2C 0x3C | SDA GPIO2 (pin 3), SCL GPIO3 (pin 5), 3.3 V on pin 1 |
| EC11 encoder with push key | CLK GPIO4 (pin 7), DT GPIO14 (pin 8), KEY GPIO17 (pin 11), GND pin 9; internal pull-ups |
| USB OTG port | Gadget (UAC2 + MIDI) or host, depending on the profile |

GPIO14 is the serial console by default: `scripts/free-uart.sh` gives it up (backing up the boot files). The
[pinout](docs/PINOUT.md) and [hardware notes](docs/HARDWARE.md) have the details.

### Enclosure

[hardware/enclosure/](hardware/enclosure/) holds the print-ready STL files: a tub (133 × 118 × 36.2 mm) with
screw bosses and side vents, a lid (133 × 118 × 4.9 mm) with the OLED window and screw holes, and an
encoder knob (18 × 18 × 12 mm). The image is a render of those STL files.

![ZERO-OS enclosure: tub, lid and knob](docs/images/enclosure.png)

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

## Quick start

### On any Linux or macOS host

```bash
git clone git@github.com:trak3r-os/zero-synth.git && cd zero-synth
scripts/build.sh                     # configure + build (Release)
scripts/test.sh                      # run the test suite
scripts/render-demo.sh demo.wav 4 sine   # MIDI notes -> engine -> WAV
build/tools/zero-render-preset --engine chorus_poly --preset presets/chorus_poly/polar_keys.json --out out.wav
build/tools/zero-panel-sim --engine chorus_poly     # the panel in a terminal
build/tools/zero-oled-shot --out /tmp/shots         # PNG of every panel screen
```

`libasound2-dev` is optional on a development host: without it the real-time ALSA backends are skipped and
everything else (DSP, tests, WAV rendering, panel simulator) still builds and runs.

### On the Raspberry Pi Zero (Raspberry Pi OS Lite 32-bit)

```bash
sudo scripts/install-dependencies.sh
scripts/build.sh
sudo scripts/install.sh              # systemd service, tools, factory presets
sudo scripts/enable-panel.sh         # I2C + start the daemon with --panel
sudo scripts/free-uart.sh            # GPIO14 for the encoder (gives up the UART console)
sudo reboot
```

The service runs as an unprivileged `zero-os` user; PCM device and engine come from `/etc/zero-os/zero-os.env`, the
USB role from `/etc/zero-os/zero-os.conf`. For a bench test with no sound card, load `snd-aloop`, set
`ZERO_PCM=hw:CARD=Loopback,DEV=0` and capture from `hw:CARD=Loopback,DEV=1`. A native build on the Pi Zero takes a
while (one core), so cross-compiling or an incremental build is the usual route.
Guides: [Installation](docs/INSTALLATION.md), [USB gadget](docs/USB_GADGET.md), [USB host](docs/USB_HOST.md),
[Hardware and pinout](docs/HARDWARE.md).

## Architecture

```
MIDI bytes ─► MidiParser ─► MidiEvent ─► (bounded queue) ─► SynthEngine ─► ALSA / WAV
                                              ▲
 OLED + encoder ─► PanelModel ─────────────────┤   TRACK3R LINK (SysEx) ─► snapshot / restore
```

```
src/
├── core/       parameters, Engine SDK, registry, voice manager, MIDI event queue, config
├── audio/      backend interface, ALSA backend, offline backend, WAV writer
├── midi/       event model, byte parser, ALSA sequencer backend
├── usb/        Tracker discovery by stable identity, reconnect state machine
├── dsp/        oscillators, envelopes, filters
├── engines/    the 19 engines (+ vendored cores behind narrow C bridges)
├── ui/         panel model and view, SSD1306 framebuffer, GPIO input, settings, panel worker
├── link/       TRACK3R LINK protocol
└── presets/    versioned JSON presets
presets/        62 factory presets, one folder per engine
hardware/       3D-printable enclosure (STL) and its install notes
tools/          zero-os-daemon, zero-render-preset, zero-panel-sim, zero-oled-shot, zero-usb-diag, ...
tests/          unit suites registered with CTest
docs/           architecture, protocol, hardware, status, handoffs
```

Rules that bind every contributor are in [AGENTS.md](AGENTS.md): ARMv6 baseline (no NEON), C++17, ALSA direct,
no Python or desktop stack in the audio path, nothing allocated, logged or locked in the audio thread, and no
claim of "tested" without an executed command.

## Quality and verification

| Check | Result | Where |
| --- | --- | --- |
| Release build and test suite | 36 suites, 285 cases pass | Linux x86_64 |
| ASan + UBSan build and test suite | 36 suites, 285 cases pass, no reports | Linux x86_64 |
| Native ARMv6 build, installed with `scripts/install.sh` | `v6KZ` / `VFPv2` binary, no ARMv8 instructions; audio thread `SCHED_FIFO` 20; the panel and settings tests pass on the board | Pi Zero Rev 1.3 |
| systemd service, MIDI → engine → ALSA audio | A note sent through ALSA seq was captured from the ALSA Loopback (peak 11450/32767, no full-scale samples) | Pi Zero Rev 1.3 |
| Daemon and unit tests built natively on the board (ALSA on), telemetry and panel tests included | 270 passed, 0 failed (no CMake or ALSA dev package on the board: generated Makefile, see the status doc) | Pi Zero Rev 1.3 |
| MIDI-to-sound latency over the real USB audio path (UAC2 gadget, host-side clock, `sine`) | About 30 ms at 256 frames, 17 ms at 128, 10 ms at 64 (2, 2 and 1 runs); no missed notes. ALSA Loopback is not a valid bench for this | Pi Zero Rev 1.3 + Linux host |
| 8-note chord, 20 s, USB audio path | `plaits` clean at 128 and 64; `chorus_poly` clean at 64 with 2-13 % margin on its slowest block, xruns at 128 and in one of two runs at 256 | Pi Zero Rev 1.3 |
| Service on the UAC2 gadget: reopen when the host is not capturing, automatic `f_midi` wiring | Same process, 0 restarts, resumes playing when the host captures; USB MIDI notes reached the engine and came back as audio (peaks 0.12-0.14) | Pi Zero Rev 1.3 + Linux host |
| Persistent USB AUDIO mode (`usb_mode=audio`) and the way back | Applied through the `zero-usb-mode` units and **kept after a power cycle** (checked from the host: AUDIO mode has no SSH); switching back with the OLED (Settings > USB MODE > ETHERNET) restored SSH | Pi Zero Rev 1.3 + Linux host |
| Daemon CPU on the bench (`chorus_poly`, after notes) | Audio thread 8 % user, 0 % system (82-87 % system before the flush-to-zero fix) | Pi Zero Rev 1.3 |
| OLED and encoder | Display and encoder navigation confirmed working on the bench unit by its owner | Pi Zero Rev 1.3 |
| Standalone profile, discovery and reconnect | Unit-tested against fixtures of `/proc/asound`, sysfs and a boot config; the profile script is tested in dry-run, apply and idempotency | Host |

Not covered by a physical test in this repository: the `CPU` readout on the OLED, macOS and Windows hosts, a boot without the USB host connected, a Tracker attached to the Pi Zero (either profile), the I2S DAC
and MIDI DIN options, the enclosure fit, and the `zero_link.tmod` app on a Tracker (it builds and passes host tests only). The dated evidence and the
open issues are in [DEVELOPMENT_STATUS](docs/DEVELOPMENT_STATUS.md).

## Documentation

[Architecture](docs/ARCHITECTURE.md) · [Engine SDK](docs/ENGINE_SDK.md) · [Porting an engine](docs/ENGINE_PORTING.md) ·
[Preset format](docs/PRESET_FORMAT.md) · [MIDI](docs/MIDI_IMPLEMENTATION.md) · [Macros](docs/MACROS_AND_CONTROLS.md) ·
[Panel](docs/PANEL.md) · [Pinout](docs/PINOUT.md) · [TRACK3R integration](docs/TRACK3R_INTEGRATION.md) ·
[LINK protocol](docs/TRACK3R_LINK_PROTOCOL.md) · [User manual](docs/USER_MANUAL.md) · [Testing](docs/TESTING.md) ·
[Performance](docs/PERFORMANCE.md) · [Project map](docs/ROADMAP.md)

## License

MIT — see [LICENSE](LICENSE). Vendored third-party DSP (Felucca-Engines, FM6/msfa, Plaits, DaisySP, physical-modelling
code) keeps its own license and attribution in [THIRD_PARTY.md](THIRD_PARTY.md).
