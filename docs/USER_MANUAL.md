# User manual

ZERO-OS boots straight into the instrument. Notes and controllers come in over
MIDI, the sound goes out over ALSA, and the OLED with its encoder is the whole
local interface.

## The panel

One rotary encoder with a push key and a 128×64 OLED.

| Gesture | What it does |
| --- | --- |
| **Turn** | Next / previous. While a value is being edited: more / less (clockwise = more). |
| **Turn fast** | A value moves in bigger steps; the engine and preset lists jump from group to group. |
| **Push** | Enter / choose / confirm. |
| **Double push** | On a page of SOUND: random values for this page. |
| **Hold** (600 ms) | Back; while editing: undo. On Home: next scope picture. |

![Every screen of the panel](images/oled-sheet.png)

**Home** shows the engine, the sound, the output as a live picture, its level,
the voices in use and the audio load (`28%`, not whole-system CPU; `--` when no
fresh reading). Turn to choose from the row at the bottom, push to enter:

- **ENGINE** — a card per engine, grouped by family. Push to switch.
- **PRESET** — factory presets by category, your own ones at the end. Turning
  plays the highlighted one as soon as the knob rests; push keeps it; hold brings
  back the sound you had.
- **RANDOM** — push to roll a new sound. Turn first to choose: `NEW`, `MUTATE`
  (close to the current sound), `WILD`, or only one section such as `FILTER`.
  `UNDO` goes back up to eight sounds, `SAVE` keeps the one you hear. A roll takes
  a second or more; the old sound plays on meanwhile, and hold cancels it.
- **SOUND** — every parameter of the engine, page by page. Turn to a page, push,
  turn to a parameter, push, turn to change it, push to confirm or hold to undo.
  Double push on a page rolls it; hold right after that takes it back.
- **MACROS** — the four macros (CC 21–24) as dials. Push, turn, push.
- **SAVE** — stores the sound as `USER 01`, `USER 02`, ... While one of them is
  loaded you can also replace or delete it. Factory presets are never changed.
- **PERF** — load, voices, peak, dropouts, late blocks, clips. Turn for the
  details and to reset the counters.
- **SETTINGS** — below.

A pencil next to the name of the sound means that you have changed it since it
was loaded.

### Settings

| Row | Values | Notes |
| --- | --- | --- |
| `BRIGHTNESS` | 10–100 % | Applied live while you turn. |
| `AUTO DIM` | off, 1, 2, 5, 10, 15, 30 min | After this idle time the picture drops to the dim level and the screensaver starts. |
| `DIM LEVEL` | 5–50 % | Brightness while dimmed. |
| `SLEEP` | off, 5, 10, 30, 60, 120 min | Drops to the minimum brightness. The panel is never switched off. |
| `FLIP` | on / off | Rotates the picture 180°. One push toggles it. |
| `ENCODER` | normal / reverse | Swaps the rotation direction. One push toggles it. |
| `PERIOD` | 64, 128, 256, 512 frames | Audio block size, shown as frames/milliseconds (`128/2.9`). Smaller = lower latency but less time to render each block. Applied when you confirm: the audio restarts for a moment and sounding notes stop. Until you pick one it shows the value the daemon started with (`--block` / `ZERO_BLOCK`); once picked, the panel value wins over those. |
| `USB MODE` | ethernet / audio | `audio` has no Ethernet (and no SSH); see [USB gadget](USB_GADGET.md). |
| `SCOPE` | line, fill, mirror, spectrum, XY | The picture on Home. Holding the key there steps through them as well. |
| `SAVER` | off, terrain, stars | What the dimmed panel shows. |

Push confirms and saves a value, hold cancels it. Any input restores the full
brightness. Defaults: 80 %, dim after 2 min, sleep after 10 min. Settings are
kept in `/var/lib/zero-os/panel.conf`, your presets in `/var/lib/zero-os/presets`.

If the picture jumps from page to page instead of sliding, the I2C bus runs at
its slow default: see [I2C speed](PANEL.md#i2c-speed).

## MIDI

Notes, velocity, pitch bend and sustain play the active engine. CC 21–24 are the
four macros of whichever engine is loaded; CC 7 is volume. Full map:
[MIDI_IMPLEMENTATION.md](MIDI_IMPLEMENTATION.md), [MACROS_AND_CONTROLS.md](MACROS_AND_CONTROLS.md).

## Host tools

```bash
zero-render-demo out.wav 4 sine        # render a demo phrase
zero-render-preset --engine chorus_poly --preset presets/chorus_poly/polar_keys.json --out out.wav
zero-panel-sim --picture               # the panel in a terminal (n/p, Enter, Backspace, g = picture/text)
zero-oled-shot --out /tmp/shots        # PNG of every panel screen (--sheet FILE: all in one)
zero-ui-bench                          # CPU time and I2C bytes per frame of every screen
zero-usb-diag [--json]                 # USB / ALSA diagnostics
```

## Service

`systemctl status zero-os`, `journalctl -u zero-os`. Engine and PCM device come
from `/etc/zero-os/zero-os.env`; the USB role from `/etc/zero-os/zero-os.conf`
(`scripts/set-profile.sh`). See [INSTALLATION.md](INSTALLATION.md).
