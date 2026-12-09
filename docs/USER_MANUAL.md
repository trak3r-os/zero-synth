# User manual

ZERO-OS boots straight into the instrument. Notes and controllers come in over
MIDI, the sound goes out over ALSA, and the OLED with its encoder is the whole
local interface.

## The panel

One rotary encoder with a push key and a 128×64 OLED.

| Gesture | What it does |
| --- | --- |
| **Turn** | Move the highlight / next-previous item. While a value is being edited: change the value (clockwise = up). |
| **Push** | Select / enter / confirm. |
| **Hold** (600 ms) | Back; while editing: cancel and restore the old value. |

**Home** shows the engine, preset, voices, output meter, MIDI lamp, the
audio status chip and `CPU nn%` (audio-thread DSP load, not whole-system CPU;
`--` when no fresh reading). The selector along the bottom (`< ENGINE >`) lists
`ENGINE`, `PRESET`, `MACROS`, `PERF` and `SETTINGS`: turn to highlight, push to enter.

- **Engine** — all registered engines; push to switch.
- **Preset** — the factory presets of the active engine. The cursor starts on the loaded preset; turn to hear the next one (it loads once the knob rests for about 0.1 s); push to keep it and go back to Home; hold to go back and reload the preset you had on entry.
- **Macros** — the four macros (CC 21–24) with real names and values; push to edit, turn to change, push to confirm (hold to cancel). The bar keeps the confirmed value while the audio thread applies it.
- **Perf** — voices, render load, peak, xruns, late blocks, clips; a second page has rate, period and a confirmed counter reset.
- **Settings** — brightness, auto-dim, dim level, sleep, flip, encoder direction, audio period, USB mode (below).

### Settings

| Row | Values | Notes |
| --- | --- | --- |
| `BRIGHTNESS` | 10–100 % | Applied live while you turn. |
| `AUTO DIM` | off, 1, 2, 5, 10, 15, 30 min | After this idle time the picture drops to the dim level. |
| `DIM LEVEL` | 5–50 % | Brightness while dimmed. |
| `SLEEP` | off, 5, 10, 30, 60, 120 min | Drops to the minimum brightness. The panel is never switched off. |
| `FLIP` | on / off | Rotates the picture 180°. One push toggles it. |
| `ENCODER` | normal / reverse | Swaps the rotation direction. One push toggles it. |
| `PERIOD` | 64, 128, 256, 512 frames | Audio block size, shown as frames/milliseconds (`128/2.9`). Smaller = lower latency but less time to render each block. Applied when you confirm: the audio restarts for a moment and sounding notes stop. Until you pick one it shows the value the daemon started with (`--block` / `ZERO_BLOCK`); once picked, the panel value wins over those. |
| `USB MODE` | ethernet / audio | `audio` has no Ethernet (and no SSH); see [USB gadget](USB_GADGET.md). |

Push confirms and saves a value, hold cancels it. Any input restores the full
brightness. Defaults: 80 %, dim after 2 min, sleep after 10 min. Settings are
kept in `/var/lib/zero-os/panel.conf`.

## MIDI

Notes, velocity, pitch bend and sustain play the active engine. CC 21–24 are the
four macros of whichever engine is loaded; CC 7 is volume. Full map:
[MIDI_IMPLEMENTATION.md](MIDI_IMPLEMENTATION.md), [MACROS_AND_CONTROLS.md](MACROS_AND_CONTROLS.md).

## Host tools

```bash
zero-render-demo out.wav 4 sine        # render a demo phrase
zero-render-preset --engine chorus_poly --preset presets/chorus_poly/polar_keys.json --out out.wav
zero-panel-sim --engine chorus_poly    # the panel in a terminal (w/s/a/d, Enter, Backspace)
zero-oled-shot --out /tmp/shots        # PNG of every panel screen
zero-usb-diag [--json]                 # USB / ALSA diagnostics
```

## Service

`systemctl status zero-os`, `journalctl -u zero-os`. Engine and PCM device come
from `/etc/zero-os/zero-os.env`; the USB role from `/etc/zero-os/zero-os.conf`
(`scripts/set-profile.sh`). See [INSTALLATION.md](INSTALLATION.md).
