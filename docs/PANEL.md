# Local panel (OLED + encoder)

A 128x64 monochrome OLED and one rotary encoder with a push key are the whole
local interface. The panel is a **hardware-independent model**
(`src/ui/panel_model.*`) drawn by `PanelView` (`src/ui/panel_view.*`); only the
SSD1306 transport and the GPIO reader need a Pi. Everything on this page can be
tried in the simulator and is covered by the unit tests.

![Every screen of the panel](images/oled-sheet.png)

These are renders of the firmware's own framebuffer (`zero-oled-shot`), not
photographs. **The screens described here have not been seen on a real OLED yet**;
see [What has and has not been checked](#what-has-and-has-not-been-checked).

## Controls

| Gesture | Meaning |
| --- | --- |
| **Turn** | Next / previous item. While a value is being edited: more / less. |
| **Turn fast** | In a value: bigger steps, up to ten times. In the ENGINE and PRESET lists a flick jumps from family to family or category to category. |
| **Push** | Enter, choose, confirm. |
| **Double push** | On a SOUND page: roll random values for this page only. |
| **Hold** (600 ms) | Back; in an edit: undo it. On HOME: next scope picture. |

Clockwise is "next" and "more". `ENCODER` in Settings swaps the direction. Every
gesture works at any time: an animation never makes you wait, it goes on from
wherever it is towards the new target, and the newest input is always in the
next frame.

The five-button layout keeps Up/Down/Left/Right: Up/Down move like the knob,
Right is push, Left is hold.

## Screens

### Home

Engine in large type, the sound that is loaded, a live picture of the output, a
level line with peak hold, one pip per voice, and the audio load in the corner.
The lamp at the top left fills while MIDI arrives. The row at the bottom is the
menu: turn to choose, push to enter. It wraps around and remembers its place.

- The **pencil** after the name means that the sound was changed since it was
  loaded; the **figure** before it means that it is one of your own presets.
- The **load** (`28%`) is the time the audio thread needs per block, not the
  CPU use of the whole system. It turns into an inverted box from 90 %, shows
  `--` when the reading is older than a second, and makes room for `XRUN` during
  the 8 s after an audio dropout, `AUDIO OFF` or `NO HOST`.
- When a controller moves one of the four **macros** (CC 21-24 or TRACK3R LINK)
  its name, value and bar take the place of the scope for 1.3 s.
- After choosing an engine Home shows `Loading` until the audio side has switched.
- **Hold** steps through the scope pictures. The choice is kept in the settings.

| Scope | Picture |
| --- | --- |
| `LINE` | The waveform: about two and a half periods, triggered, with automatic gain |
| `FILL` | The same with a shaded body (default) |
| `MIRROR` | The level of the last two seconds, mirrored, rolling to the left |
| `SPECTRUM` | 31 bands over seven octaves, with peak hold |
| `XY` | Left against right. The right channel is a quarter period late, so that a mono sound draws a figure too |

### Engine

One card per engine: its emblem, name, what it is in a few words, and how many
voices it has. Engines are grouped by family; the strip at the bottom shows
where you are. A flick jumps to the next family. Push asks for the engine. A
card with the large emblem confirms it for 0.6 s and disappears earlier with the
first touch.

In the daemon the panel only asks (a `SelectEngine` command). The control thread
builds the engine, the audio thread switches to it at the next block, and then
the panel moves over, with its parameters, macros and presets. If that fails the
request is dropped and the old engine keeps playing. Choosing the engine that is
already playing changes nothing.

### Preset

Factory presets grouped by category (BASS, LEAD, PAD ...), then your own ones
under `USER`. The category of the highlighted preset is the title; a flick jumps
to the next one. Turning **plays the highlighted preset** once the knob has
rested for a tenth of a second. Push keeps it; hold goes back to the sound you
had, edits included. Push on the preset that is already loaded undoes the
changes made to it.

Files that belong to another engine, or that cannot be read, are left out of the
list and named in the journal.

### Random

A die. Push rolls it: a new sound for the engine that is playing, bred from its
presets and auditioned silently before it is offered (loudness, brightness,
clicks, DC, and at most 60 % of the Pi's audio time for a six-note chord). The
old sound plays on until the new one has landed. Turn to choose how:

| Choice | What it does |
| --- | --- |
| `NEW` | A new sound |
| `MUTATE` | A close relative of what is playing |
| `WILD` | Further out |
| one per section (`FILTER`, `ENV`, ...) | Only this part changes |
| `UNDO` | Back to the sound before, up to eight steps |
| `SAVE` | Keeps the sound as a user preset, under its rolled name |

Hold while the die is in the air: keep the sound that is playing.

### Sound

**Every parameter** of the engine, up to six to a page, with a picture that shows
what they do together: the envelope (ADSR/AHDSR, with the stage being edited
filled in), the filter response (type, slope, resonance), the waveform, the FM
algorithm, and dials for everything else. The pictures illustrate the settings;
they are not measurements of the engine's output.

Turn: pages. Push: into the page. Turn: parameters, running on into the next
page. Push: edit, heard immediately. Push again: done. Hold: undo the edit, then
back to the pages, then Home. Choices with names (waveforms, modes) open as a
list. Fine steps are 0.5 % of the range; turning fast covers the range in a
moment.

**Double push** on a page rolls random values for its section. Hold right after
it takes them back.

### Macros

The four macros of the engine (CC 21-24, parameter ids 21-24) as dials, with the
selected one in large type. Push edits, push confirms, hold undoes.

### Save

`Save as USER 01` stores every parameter in the first free number (99 per
engine). While one of your own presets is loaded, `Replace` and `Delete` are
offered as well, and both ask first, with `NO` preselected. Factory presets can
not be changed or deleted. Files go to `$STATE_DIRECTORY/presets/<engine>/`
(`/var/lib/zero-os/presets` under systemd), else `~/.zero-os/presets`; see
[Preset format](PRESET_FORMAT.md). A write is atomic (temporary file, `fsync`,
rename). If the card is full or read only the panel says so and the journal says
why.

### Performance

Load with its recent history, voices, peak in dB, and the counters XRUN, LATE and
CLIP, inverted as soon as they are not zero. Turn or push for the details: sample
rate, period, worst block, lost events, and `RESET COUNTERS` (asks first).

### Settings

| Row | Values |
| --- | --- |
| `BRIGHTNESS` | 10-100 %, live while turning |
| `AUTO DIM` | off, 1-30 min without a touch |
| `DIM LEVEL` | 5-50 % |
| `SLEEP` | off, 5-120 min: down to the minimum brightness |
| `FLIP` | the picture turned by 180 degrees |
| `ENCODER` | normal / reverse |
| `PERIOD` | audio block of 64, 128, 256 or 512 frames, with its length in ms |
| `USB MODE` | ethernet / audio (see [USB gadget](USB_GADGET.md): audio has **no Ethernet and no SSH**) |
| `SCOPE` | line, fill, mirror, spectrum, XY |
| `SAVER` | off, terrain, stars |

Push edits a value (`FLIP` and `ENCODER` toggle at once), push confirms and
saves, hold restores the old one.

`PERIOD` is saved only once a value was picked. The daemon then ends the audio
session and reopens the device with the new period without restarting the
process; sounding notes stop. Until then the row shows the value the daemon was
started with (`--block` / `ZERO_BLOCK`). Which periods a device can keep up with
is a property of the device; see [Performance](PERFORMANCE.md).

The file is `key=value` text in `$STATE_DIRECTORY/panel.conf`
(`/var/lib/zero-os/panel.conf`), else `~/.zero-os-panel.conf`, written atomically
and only when a choice is confirmed. The two new keys are `scope=` and `saver=`.
Files from earlier versions load unchanged, and an earlier version ignores the
new keys.

### Dimmed, screensaver, sleep

After the `AUTO DIM` time the panel drops to the dim level and, unless `SAVER` is
off or PERFORMANCE is open, shows a screensaver that moves with the sound: a
landscape of the last waveforms, or a flight through stars. It also protects the
OLED: in the test run the busiest pixel is lit 40 % of the time (the test fails
above 60 %).

After the `SLEEP` time only the emblem and the name of the engine are left, at
contrast 0, and they change place slowly. The panel is **never switched off**: at
contrast 0 it is still faintly readable. Any touch restores the full brightness
and is handled normally. MIDI does not count as a touch.

## How it stays out of the way of the audio

The Pi Zero has one core. The audio thread is `SCHED_FIFO` 20, MIDI and control
run at normal priority, and the panel thread at nice +10.

- **Nothing changed, nothing drawn.** A silent Home costs no frame and no byte.
- **Frame rates**: 25 per second while something is moving across the screen (a
  page slides in 0.14 s), 16 for scope and scrolling text, 10 for the
  screensaver, 5 for other things while dimmed.
- **Only what differs goes over I2C.** The display keeps a copy of the
  controller's memory and sends the changed column ranges of each 8-pixel page.
  After a failed write it initializes the controller again and sends the whole
  frame, because an OLED that lost its supply comes back switched off. One page
  every two seconds is rewritten even if unchanged, so a glitch on the bus cannot
  leave a wrong pixel for good.
- **Drawing allocates nothing** (tested with a counting allocator).
- **Slow jobs are cut into slices** of about 14 ms between two frames: reading a
  bank of presets, rolling a sound. The knob stays alive meanwhile. The exception
  is the creation of the silent engine the randomizer listens to, which blocks the
  panel once per engine (never the audio); see the table.

Between the threads there are only lock-free, bounded, allocation-free paths
(`src/app/panel_channel.h`):

| Path | Direction | Notes |
| --- | --- | --- |
| `EngineCommandQueue` | panel to engine | Parameter edits and whole patches. A slot per parameter keeps only the newest value, so a full queue delays a turn of the knob but never loses its **last** value. JSON is parsed on the panel thread. |
| `ParamMirror` | engine to panel | The audio thread copies one parameter value every 64 frames. The panel never calls into the live engine. |
| `ScopeTap` | engine to panel | Every 4th sample of the output, box-averaged, in stereo. Off (one relaxed load per block) while no screen shows it. |
| `PanelTelemetry` | engine to panel | Load, voices and counters; see [Performance](PERFORMANCE.md) |

### What it costs

Measured on the Pi Zero with `zero-ui-bench` (2026-12-26, engine `chorus_poly`,
CPU time of the thread, built with `-O3` for ARMv6). The I2C column is computed
from the number of bytes at 400 kHz, not measured.

| Picture | per frame | CPU | I2C per frame |
| --- | --- | --- | --- |
| Home, scope `LINE` / `FILL` | 0.41 / 0.43 ms | 0.7 % | 3.0 ms |
| Home, `MIRROR` / `SPECTRUM` / `XY` | 0.14 / 0.45 / 0.51 ms | 0.2 / 0.8 / 0.9 % | 1.2 / 1.9 / 2.9 ms |
| Home, turning the menu | 0.44 ms | 1.1 % | 6.9 ms |
| Engine / Preset, turning | 0.10 / 0.11 ms | 0.3 % | 13.5 / 13.0 ms |
| Sound, turning pages / editing | 0.22 / 0.13 ms | 0.6 / 0.3 % | 12.6 / 11.3 ms |
| Random, die in the air (without the audition) | 0.49 ms | 1.2 % | 5.6 ms |
| Screensaver terrain / stars | 0.81 / 0.37 ms | 0.8 / 0.4 % | 12.5 / 14.2 ms |

| Slow job on the panel thread | Pi Zero |
| --- | --- |
| Reading a bank of 80 presets (70 parameters each) | 16 ms in 21 slices, the longest 1.8 ms |
| Loading one preset | 1.0 ms |
| Building the silent engine before the first roll | about 3 ms; `padsynth` 47 ms, `layered_pcm` 110 ms |
| One roll, `chorus_poly` / `fm6` | 0.5-1.0 / 0.6 s of CPU, in slices of at most 17 ms |

Not measured: the CPU time of the kernel's I2C driver.

### I2C speed

A whole frame takes about 25 ms at 400 kHz and 95 ms at the Pi's default of
100 kHz. The panel measures the bus: when a whole frame needs more than 55 ms,
pages change without sliding and everything else works the same. For smooth
movement add this line to `/boot/firmware/config.txt` and reboot:

```
dtparam=i2c_arm_baudrate=400000
```

No script of this project sets it. The SSD1306 is specified for 400 kHz; long or
thin wires may not be.

## Wiring

Confirmed on the bench unit; see [Pinout](PINOUT.md).

| Part | Connection |
| --- | --- |
| OLED SSD1306, I2C address `0x3C` on `/dev/i2c-1` | SDA GPIO2 (pin 3), SCL GPIO3 (pin 5) |
| EC11 `CLK` | GPIO4 (pin 7) |
| EC11 `DT` | GPIO14 (pin 8) |
| EC11 `KEY` | GPIO17 (pin 11) |

GPIO numbers are BCM. The lines are active-low with internal pull-ups (the key
reads LOW while pressed). `QuadratureDecoder` emits one detent per full cycle and
ignores bounce; `KeyDebouncer` maps a short press to push on release and a hold
of 600 ms to back, without a push on release. Both are pure logic, tested in
`suite_panel_hw`. `GpioPanelInput` reads the edge events of `/dev/gpiochip0` on its
own thread, which sleeps while nothing moves, and feeds a bounded queue of 64
actions, never the audio thread. If the kernel refuses edge events it samples the
pins every millisecond instead.

Measured on the Pi Zero (2026-12-26) on three free pins, with a second program
moving them like an encoder:

| | Edge events | Sampling every 1 ms (before) |
| --- | --- | --- |
| 40 detents at 0.8 ms per edge | 40 | 26 |
| 100 detents next to an audio-like load | 100 | 31 |
| 10 short and 5 long presses | 10 and 5 | not compared |
| CPU at rest | 0.05 % | 7.5 % |

The display never blocks MIDI or audio. If it does not answer when the daemon
starts, the daemon runs without a panel. If it is lost later, the journal says so
once, the knob keeps working, and the panel tries again twice a second.
`FLIP` uses the controller's own scan direction (`0xA0/0xC0` against `0xA1/0xC8`).

## Simulator

```bash
zero-panel-sim --engine chorus_poly            # 16x8 text, one frame per key
zero-panel-sim --engine chorus_poly --picture  # the OLED picture in real time (UTF-8, 130 columns)
```

`n`/`p` turn, Enter pushes, Backspace holds, `g` switches between text and
picture, space holds a chord (it moves the scope; the simulator makes no sound),
`r` renders a phrase with the current sound to `/tmp/zero-panel.wav`, `t` steps
through scripted telemetry (offline, idle, chord, voice cap, clip, xrun, stale,
reset), `q` quits from Home. SAVE writes to `/tmp/zero-panel-presets` unless
`--user-presets` says otherwise.

The text frame (`PanelModel::renderLines()`) carries the same information and is
what most unit tests read.

```bash
zero-oled-shot --out docs/images --sheet docs/images/oled-sheet.png  # every screen as PNG
zero-oled-shot --cards docs/images/engines.png                       # the card of every engine
mkdir /tmp/tour && zero-oled-shot --movie /tmp/tour --scale 5        # the animated tour, as frames
ffmpeg -framerate 25 -i /tmp/tour/frame-%04d.png -vf "split[a][b];[a]palettegen=max_colors=8:reserve_transparent=0[p];[b][p]paletteuse=dither=none:diff_mode=rectangle" docs/images/panel-tour.gif
zero-ui-bench                                                        # the numbers above
```

## Code map

| File (`src/ui/`) | Contents |
| --- | --- |
| `panel_model` | State and behaviour of every screen, text frame |
| `panel_view`, `param_graphs`, `panel_scenes` | Frames, SOUND graphics, splash / die / screensaver |
| `gfx`, `gfx_font` | Canvas, own fonts (four sizes), icons, dithered shades |
| `motion.h` | Eased values that can be redirected at any time |
| `engine_catalog`, `engine_emblems`, `fm_graph` | Family, text and emblem per engine, FM algorithms. An engine without a drawing gets a badge made from its id. |
| `param_pages` | Descriptors to pages, labels, units, knob steps |
| `browse.h`, `preset_list`, `user_presets` | Flicks, the sorted list, files |
| `sound_roller` | RANDOM on top of `core/patch_randomizer` |
| `scope_view` | Samples to pictures |
| `panel_worker`, `ssd1306`, `gpio_panel_input`, `panel_settings` | Loop, display, knob, settings and idle timer |

To add an engine nothing here has to change: family, tagline and voices come from
its `EngineInfo`, the pages from its parameter descriptors. For a picture of its
own draw 24x24 pixels of ASCII art in `engine_emblems.cpp`.

## Tracker access (same macros, other transport)

CC 21-24 are the macros 21-24 of the active engine, CC 7 is the volume, CC 64
sustain. See [Macros and controls](MACROS_AND_CONTROLS.md).

## What has and has not been checked

| | Status |
| --- | --- |
| Behaviour, layout (no clipped or overlapping text on any page of any engine), byte budgets, bus errors, threads under ThreadSanitizer | host tests, with a simulated SSD1306 that receives the real byte stream |
| CPU time per frame, preset list, randomizer | measured on the Pi Zero (`zero-ui-bench`) |
| The previous panel (list screens, macro edit, preset preview) and the wiring | confirmed on the bench unit by its owner, 2026-12-08 to 2026-12-11 |
| New panel running on the bench unit | installed 2026-12-26: no I2C errors in the journal, and an engine was chosen with the real knob |
| Encoder reader on real pins | measured on the Pi Zero, table above |
| How the new screens look on the real OLED, legibility at arm's length, brightness of the shades | **not judged yet** |
| Feel of the knob: flick threshold, acceleration, the 300 ms double push | **not judged yet** |
| Real I2C traffic of partial frames, at 100 and at 400 kHz | **not measured** |

To check on the unit, in this order:

1. Boot. A short splash, then Home. Play a phrase: lamp, level, pips and scope
   move; no xruns appear in PERFORMANCE while turning the knob quickly.
2. Hold on Home five times: all five scope pictures, no stray pixels left behind.
3. ENGINE: turn slowly (one card per detent), then flick (family to family).
   Choose another engine: the card, then Home, then the new sound.
4. PRESET: turn, wait, listen; hold: the old sound is back.
5. SOUND: edit CUTOFF during a held note, no clicks; double push, then hold.
6. RANDOM: roll while a chord is held; the chord plays on, then the sound changes.
7. SAVE, then switch the unit off and on: `USER 01` is in the list.
8. Wait for the dim time: the screensaver. The first touch acts at once.

## Enabling the panel on the Pi Zero (2026-12-08)

The installed service starts headless. On the bench unit the display and
encoder needed four things, done on 2026-12-08 and checked on the board:

1. `scripts/enable-panel.sh` - I2C on in `config.txt` (backed up), `i2c-dev`,
   and a systemd drop-in that adds `--panel` and the `i2c`/`gpio` groups.
2. `scripts/free-uart.sh` - the encoder DT line is GPIO14, which the PL011
   serial console owns by default: it removes `console=serial0,115200` from
   `cmdline.txt`, sets `dtparam=uart0=off` and disables the getty (both files
   backed up). **This gives up the UART login console.**
3. Reboot.

Checked after the reboot: `/dev/i2c-1` exists, an I2C scan of bus 1 finds
`0x3C`, `/dev/ttyAMA0` is gone, and `/sys/kernel/debug/gpio` shows GPIO4,
GPIO14 and GPIO17 held by `zero-os-panel` as inputs at level high. Not checked:
what the OLED actually displays and whether turning the encoder moves the
cursor (no camera, no hands on the knob).

## Encoder fix and Settings screen (2026-12-08)

The first on-board tests of the encoder showed an OLED picture but no response
to the knob. The decisive cause was found last, with `strace` on the running
daemon; the others were found earlier by reading the code:

0. **GPIO ABI mismatch (the real reason nothing ever moved).** The lines were
   requested with the GPIO v2 ABI but read with the v1 ioctl, because the code
   tested for a macro that does not exist (`GPIO_V2_GET_LINE_VALUES_IOCTL`; the
   real name is `GPIO_V2_LINE_GET_VALUES_IOCTL`). Every poll returned `EINVAL`
   and was ignored, so no edge ever reached the decoder. Request and read now
   share one compile-time switch, `start()` proves one successful read before
   reporting the panel as running, and a persistent read failure is logged.
   After the fix `strace` shows `GPIO_V2_LINE_GET_VALUES_IOCTL ... = 0` with
   `bits=0x7` at rest.

1. `GpioPanelInput` passed the raw KEY level to the debouncer, which treats
   "true" as pressed — but the key is active-low, so the push was inverted
   (it read as held at rest). It now feeds `!level`.
2. Rotation was mapped to Up/Down, which on Home *jumped between screens*
   instead of moving a highlight, so turning looked like nothing happened.
   Rotation is now `Next`/`Prev`; Home is a highlight-and-push menu.
3. The GPIO line request ran inside the poll thread, so a failure left a
   "running" panel that never saw an edge. The request now happens in
   `start()` and a failure is reported (and printed).

Edges captured from the real knob on the Pi (service stopped, kernel edge
events) were replayed through `QuadratureDecoder`: 13 detents (7 one way, 6
the other) from 57 edges, so the decoder was not at fault. That sequence is now
a unit test (`PanelHw.DecoderMatchesEdgesCapturedFromTheRealEncoder`).
