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
![Engines](https://img.shields.io/badge/engines-36-orange)
![Presets](https://img.shields.io/badge/factory%20presets-2132-orange)
![Tests](https://img.shields.io/badge/tests-699%20cases%20%C2%B7%2067%20suites-brightgreen)
![Sanitizers](https://img.shields.io/badge/ASan%20%2B%20UBSan-clean-brightgreen)

<img src="docs/images/panel-tour.gif" width="660" alt="A tour of the panel: boot, live scope, engine browser, a random sound, sweeping a filter, spectrum">

<sub>Every picture of the panel on this page is made of the firmware's own frames, drawn by the code that drives the OLED,
with the engine really playing (`zero-oled-shot`). They are renders, not photographs.</sub>

**[Page and sounds](https://o3chords.com/zero-synth/)** · **[Engines](#engines)** · **[Panel](#the-panel-oled--encoder)** · **[On the board](#measured-on-the-board)** · **[Quick start](#quick-start)** · **[Documentation](#documentation)**

</div>

---

ZERO-OS turns a **Raspberry Pi Zero (the original one: BCM2835, ARM1176JZF-S, 1 GHz, 512 MB, no NEON, no Wi-Fi)**
into a standalone synth module. It boots straight into the instrument: no desktop, no keyboard, no monitor.
Notes and macros arrive over MIDI, the sound leaves over ALSA, and a 128×64 OLED with one rotary encoder is the
whole user interface.

> Small hardware. Many sounds. Open architecture.

- **36 synthesis engines** behind one Engine SDK: virtual-analog classics (dual-filter VA, super saw, three-oscillator ladder mono, five-voice poly mod, DCO chorus poly, twin-VCO flagship, acid bass line, string machine), FM, wavetables, macro-oscillators, physical models, drums, and **simulators** (engines, rotors, dub sirens, gadgets, animals, weather, a singing throat and a very rude trombone).
- **An effects rack on every engine**: drive, bass, chorus, phaser, delay and reverb, stored with the preset.
- **2132 factory presets** in 16 categories, 32 to 97 per engine. Plain versioned JSON.
- **A randomizer for every engine**: it breeds new patches from the engine's own presets, listens to them silently and rejects the broken ones before you hear anything.
- **Four stable macros per engine (CC 21–24)**, so a Tracker track can sweep any engine the same way.
- **Real-time safe audio path**: ALSA directly, preallocated buffers, a bounded MIDI event queue, no allocation or I/O in the audio thread, xruns counted and reported.
- **Graphical OLED panel** for one encoder: live scope, an engine browser with emblems, presets by category, a page with its own picture for **every** parameter (envelopes, filter curves, FM algorithms), a random sound generator with undo, user presets, performance readout and settings.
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

One 128×64 SSD1306 and one EC11 encoder: **turn** to move, **push** to enter or confirm, **hold** to go back or undo.
Turning fast takes bigger steps and jumps from group to group in the lists.

| Screen | What it does |
| --- | --- |
| **Home** | Engine, sound, live scope (line, fill, mirror, spectrum or XY; hold to change), level, voices, MIDI lamp, `CPU nn%` (audio-thread DSP load, not whole-system CPU) and the menu |
| **Engine** | A card with an emblem per engine, grouped by family |
| **Preset** | Factory presets by category, then your own. Turning plays the highlighted one once the knob rests; push keeps it, hold brings back the sound you had |
| **Random** | A die: a new sound, a mutation of the current one, or new values for one section, auditioned before you hear it. Eight steps of undo |
| **Sound** | Every parameter of the engine in pages, with envelope, filter, waveform and FM algorithm drawings that follow the knob. Double push rolls a page |
| **Macros** | The four engine macros (CC 21–24) as dials |
| **Save** | Stores the sound as a user preset; replaces or deletes one |
| **Performance** | Load with its history, voices, worst block time, peak level, xruns, late blocks |
| **Settings** | Brightness, auto-dim, dim level, sleep, flip, encoder direction, audio period, USB mode (audio has no Ethernet and no SSH), scope picture, screensaver |

<p align="center">
  <img src="docs/images/oled-home-menu.png" width="32%" alt="Home screen with the menu">
  <img src="docs/images/oled-sound-env-edit.png" width="32%" alt="Sound: editing the decay of an envelope">
  <img src="docs/images/oled-random-landed.png" width="32%" alt="Random: a new sound has landed">
</p>

<details>
<summary><b>Every screen of the panel</b> (47 pictures)</summary>

![Every screen of the panel](docs/images/oled-sheet.png)

</details>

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
screw bosses, side vents and openings for the connectors, a lid (133 × 118 × 4.9 mm) with the OLED window, and
a knob (18 × 18 × 12 mm) for a 6 mm D shaft. The image is a render of those STL files. Nobody has printed them yet.

![ZERO-OS enclosure: tub, lid and knob](docs/images/enclosure.png)

## Engines

![The cards of the 36 engines, as the panel shows them](docs/images/engines.png)

| Family | Engines |
| --- | --- |
| Virtual analog | `viper` (two morphing oscillators, two filters with saturation between them, unison), `hypersaw` (stacks of nine saws, pump), `ladder_mono` (three oscillators, stereo ladder), `oracle` (five voices, sync, poly mod), `chorus_poly` (DCO poly with bucket-brigade chorus), `jove` (two VCOs, cross-mod, sync), `acid` (diode ladder, accent, slide), `gfunk` (portamento leads and basses), `soline` (string machine), `analog`, `phase` |
| FM | `fm` (4 operators, 9 algorithms), `fm6` (6 operators, 32 algorithms) |
| Digital | `mutant` (20 oscillator models), `wavescan` (24 wavetables, 7 warps), `digital` (formants and wavetables), `padsynth` (spectral pads), `layered_pcm` (attack and loop layers), `sine` (drawbars, subs), `westcoast` (complex oscillator, wavefolder, low-pass gate), `lofi`, `trio`, `noise`, `wheel` |
| Physical | `physical` (bars, heads and strings; struck, plucked, bowed, blown), `plaits` (string, modal, particle) |
| Drums | `beatbox` (8 analog-modelled kits), `drum` (kick, snare, hats) |
| Simulators | `motor` (13 kinds of combustion engine), `rotor` (helicopter, jet, train, siren...), `dubsiren` (air horns, siren box, tape echo, spring), `gizmo` (31 gadgets: robots, phones, modem, Geiger...), `critter` (32 animals and monsters), `elements` (24 kinds of weather, water, fire, ice...), `tract` (a throat and mouth that sing, talk and beatbox), `brown` (the Brown Trombone) |

`analog`, `phase`, `lofi`, `trio`, `noise` and `wheel` wrap the MIT Felucca-Engines cores, `fm6` the Apache-2.0 msfa core and
`plaits` part of the MIT Plaits DSP; the others are original code. Engines inspired by classic instruments reproduce
the kind of circuit, not a particular product: no samples, ROMs or proprietary code.

Macros, parameters and preset counts of every engine: [Engines](docs/ENGINES.md) (generated from the code).
Every engine implements the same [Engine SDK](docs/ENGINE_SDK.md) and exposes four macros on CC 21–24
([map](docs/MACROS_AND_CONTROLS.md)). Engines never touch hardware; they only see the SDK interfaces.

The sounds were designed and checked by measurement (levels, spectra, tuning, CPU on a real Pi Zero). Nobody has
gone through them by ear yet.

## Measured on the board

One ARMv6 core at 1 GHz, without NEON, runs all of this. Measured on a Pi Zero Rev 1.3 on 2026-12-26:

| | |
| --- | --- |
| Load of an engine, every voice sounding | 6 % (`drum`) to 45 % (`hypersaw`) with its start patch |
| Load of the 2132 presets, effects included | Half of them below 30 %, the heaviest 58 % |
| Each engine for 14 s in real time (256 frames, ALSA Loopback) | 0 xruns; slowest block 3.8 ms of the 5.8 ms available |
| Drawing the panel | At most 1.3 % of the CPU |
| Reading the encoder | 0.05 % at rest, no detent lost at 0.8 ms per edge |

Not measured yet: the new engines over the USB sound card and at 64 or 128 frames. Numbers per engine and how they
were taken: [Performance](docs/PERFORMANCE.md).

## Quick start

### On any Linux or macOS host

```bash
git clone git@github.com:trak3r-os/zero-synth.git && cd zero-synth
scripts/build.sh                     # configure + build (Release)
scripts/test.sh                      # run the test suite
scripts/render-demo.sh demo.wav 4 sine   # MIDI notes -> engine -> WAV
build/tools/zero-render-preset --engine chorus_poly --preset presets/chorus_poly/polar_keys.json --out out.wav
build/tools/zero-panel-sim --picture                # the panel in a terminal, in real time
build/tools/zero-oled-shot --out /tmp/shots         # PNG of every panel screen
build/tools/zero-random-patch --engine viper --presets presets --out /tmp/rolls --count 8  # breed new patches
scripts/test-parallel.sh                            # the same tests, all cores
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
├── dsp/        oscillators, envelopes, filters, effects, physical and voice models
├── engines/    the 36 engines (+ vendored cores behind narrow C bridges)
├── ui/         panel model and view, SSD1306 framebuffer, GPIO input, settings, panel worker
├── link/       TRACK3R LINK protocol
└── presets/    versioned JSON presets
presets/        2132 factory presets, one folder per engine
hardware/       3D-printable enclosure (STL) and its install notes
tools/          zero-os-daemon, zero-render-preset, zero-engine-bench, zero-panel-sim, zero-oled-shot, ...
tests/          unit suites registered with CTest
docs/           architecture, protocol, hardware, status, handoffs
```

Rules that bind every contributor are in [AGENTS.md](AGENTS.md): ARMv6 baseline (no NEON), C++17, ALSA direct,
no Python or desktop stack in the audio path, nothing allocated, logged or locked in the audio thread, and no
claim of "tested" without an executed command.

## Quality and verification

Simulator results are kept apart from real-hardware ones, and nothing is called "tested" without an executed command.
The host suite is 67 suites, 699 cases; the same suites also
run under ASan + UBSan. Every check, the machine it ran on and what is still not covered by
a physical test are in [Verification](docs/VERIFICATION.md); how to run the suites is in [Testing](docs/TESTING.md).

## Documentation

[Architecture](docs/ARCHITECTURE.md) · [Engine SDK](docs/ENGINE_SDK.md) · [Engines](docs/ENGINES.md) · [Porting an engine](docs/ENGINE_PORTING.md) ·
[Preset format](docs/PRESET_FORMAT.md) · [MIDI](docs/MIDI_IMPLEMENTATION.md) · [Macros](docs/MACROS_AND_CONTROLS.md) ·
[Panel](docs/PANEL.md) · [Pinout](docs/PINOUT.md) · [TRACK3R integration](docs/TRACK3R_INTEGRATION.md) ·
[LINK protocol](docs/TRACK3R_LINK_PROTOCOL.md) · [User manual](docs/USER_MANUAL.md) · [Testing](docs/TESTING.md) · [Verification](docs/VERIFICATION.md) ·
[Performance](docs/PERFORMANCE.md) · [Project map](docs/ROADMAP.md)

<!-- o3chords: the nine notes -->
## One note of a chord

Every project at [o3chords.com](https://o3chords.com/) is a note, and three notes make a chord. zero-synth is the G of C major.

| Chord | | | |
|---|---|---|---|
| **C major** | **C** · [o3Chords](https://o3chords.com/)<br>a chord instrument you build | **E** · [rpi-audio](https://o3chords.com/rpi-audio/)<br>a USB audio box on a Raspberry Pi 5 | **G** · **zero-synth**<br>a synth on a Raspberry Pi Zero |
| **F major** | **F** · [track3r-os](https://o3chords.com/track3r-os/)<br>firmware for the Polyend Tracker | **A** · [o3-303](https://o3chords.com/o3-303/)<br>the Tracker as an acid bass machine | **C** · [o3-voc03er](https://o3chords.com/o3-voc03er/)<br>the Tracker as a vocoder |
| **G major** | **B** · [o3-sdk](https://o3chords.com/o3-sdk/)<br>the kit to write your own | **D** · [ScratchTJ](https://o3chords.com/scratchtj/)<br>a scratch deck you can print | **G** · [KuboShow](https://o3chords.com/kuboshow/)<br>live visuals and projection mapping |

## License

MIT — see [LICENSE](LICENSE). Vendored third-party DSP (Felucca-Engines, FM6/msfa, Plaits, DaisySP, physical-modelling
code) keeps its own license and attribution in [THIRD_PARTY.md](THIRD_PARTY.md).
