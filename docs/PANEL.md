# Local panel (OLED + controls)

The local panel is a **hardware-independent model** (`src/ui/panel_model.*`)
plus two physical front-ends. The model is exercised by the keyboard
simulator (`tools/zero-panel-sim`) and by unit tests (`suite_panel`); the
OLED/I2C/GPIO driver runs only on the Pi Zero.

The next navigation and telemetry pass is specified in the
[OLED navigation and performance handoff](OLED_NAVIGATION_HANDOFF.md).

## Screens and actions

- **Home**: a dashboard (engine, preset, voices used/available, output meter,
  MIDI lamp, audio status chip, `CPU nn%`) with a **menu selector** along the bottom.
  Rotate to highlight `ENGINE`, `PRESET`, `MACROS`, `PERF` or `SETTINGS`
  (wraps around, position dots show where you are); push to enter. The
  highlighted entry is remembered when you come back.
  `CPU nn%` is the **audio-thread DSP load** (render time per period, ~250 ms
  window; inverted box at >= 90 %). It is not whole-system CPU. It shows
  `CPU --` when the telemetry snapshot is stale (> 1 s). Source:
  `AudioTelemetryChannel` -> `TelemetryBridge` -> `PanelWorker` (200 ms poll).
  Status: host tests and simulator render only; not yet seen on the real OLED.
- **Engine**: list of registered engines. Push switches the engine that
  plays. In the daemon the panel only asks for it (a `SelectEngine` command):
  the daemon creates and initializes the engine on its control thread, the
  audio thread switches to it at the next block boundary, and the panel then
  moves to that engine, with its descriptors, macros and preset list
  republished together so stale edits cannot hit reused IDs. Until then Home
  shows `ENG >id`; if the engine cannot be created the request is dropped and
  the old engine keeps playing. Choosing the engine that is already playing
  does nothing (the patch is not reset). Without the daemon (simulator) the
  model switches its own engine at once.
- **Preset**: factory presets discovered from `presets/<engineId>/*.json`.
  The cursor starts on the loaded preset. Turning the encoder previews the
  highlighted preset on the engine once the knob has rested for about 100 ms
  (a fast spin loads one preset, not every one it passes); push keeps it and
  goes Home; long push goes Home and reloads the preset that was loaded on
  entry (a factory sound that was never a file preset cannot be restored).
  Unknown IDs in a preset are ignored.
- **Macros** (Quick controls): the four macros (stable parameter IDs 21..24)
  with real names (FOLD/RATIO/STRIKE/DECAY etc.), a value bar and real
  value+unit. Push enters edit, rotation steps the value by 0.02 (clockwise =
  up), push confirms, long push restores the value at edit entry.
- **Performance**: overview page (`VOICES`, `RENDER`, `WORST`, `PEAK`,
  `XRUNS`, `LATE`, `SELECT DETAILS`) and a details page (rate, period, clips,
  event drops, generation, `RESET COUNTERS` with a confirmation prompt).
  Turn changes pages, push enters the focused action, long push returns.
  All values come from the published `PanelTelemetry` snapshot
  (`src/ui/panel_telemetry.h`), never from a live engine pointer; `!` marks
  xruns and `*` a stale snapshot. The worker redraws whenever the telemetry
  generation changes.

- **Settings**: `BRIGHTNESS` (10-100 %), `AUTO DIM` (off / 1-30 min idle),
  `DIM LEVEL` (5-50 %), `SLEEP` (off / 5-120 min idle: drops to minimum brightness), `FLIP` (rotate the
  picture 180 degrees), `ENCODER` (normal / reverse rotation), `PERIOD` (audio block of 64 / 128 / 256 / 512
  frames, shown as `frames/ms`), `USB MODE` (ethernet / audio) and `BACK`.
  Rotate to move the highlight, push on a stepped value to edit it (`< 80% >`):
  rotation changes it **live** on the OLED, push confirms and saves, long push
  cancels and restores the old value. `FLIP` and `ENCODER` toggle with one push.
  Defaults: 80 %, dim after 2 min to 10 %, minimum brightness after 10 min.

  `PERIOD` is saved as `block=N` in the settings file, only once the user picked a value. When
  confirmed, the panel thread tells the daemon (`PanelWorker::setSettingsListener`), which ends the
  audio session and reopens the device with the new period at once (no process restart; sounding notes
  stop and the engine is re-initialised). At start the daemon uses the saved `block=` if present, else
  `--block` / `ZERO_BLOCK`, and the row shows the running value until a choice is made.
  Which periods a device can actually run in real time is a property of the device: ALSA Loopback only
  keeps real time at 256 and 512; see [Performance](PERFORMANCE.md).

  The idle timer is reset by any encoder or key activity. The panel is **never
  switched off**: the deepest stage is contrast 0 (still faintly readable), and
  any input restores the full brightness and is handled normally. Stage changes
  and failed OLED command writes are printed to the journal. Settings are stored as `key=value` text in
  `$STATE_DIRECTORY/panel.conf` (`/var/lib/zero-os/panel.conf` under systemd),
  else `~/.zero-os-panel.conf`, written atomically and only when a change is
  confirmed. MIDI traffic does not count as activity yet (the MIDI lamp is not
  wired to the host's MIDI path either).

Actions come from the confirmed control on this unit — an EC11 encoder with
push key (see `docs/PINOUT.md`):

| Action | EC11 (confirmed wiring) |
| --- | --- |
| Next / Prev | rotate — CLK GPIO4 (pin 7), DT GPIO14 (pin 8); clockwise = Next |
| Select | short press of KEY — GPIO17 (pin 11) |
| Back | long press (>= 600 ms) of KEY — GPIO17 (pin 11) |

Next/Prev mean "next item" in menus and lists and "increase" while a value is
being edited. The five-button layout keeps Up/Down/Left/Right (Up/Down move
the highlight like Prev/Next, Left/Right act as Back/Select inside screens).
If the knob turns the wrong way for your wiring, flip `ENCODER` in Settings.

GPIO numbers are BCM; physical pins in parentheses. Lines are active-low
with internal pull-ups (the key reads LOW while pressed). The quadrature decoder (`QuadratureDecoder`) emits
one logical detent per full cycle and ignores bounce; the key debouncer
(`KeyDebouncer`) maps short press to Select and long hold to Back only (no
Select on release). Both are pure logic, unit-tested in `suite_panel_hw`;
`GpioPanelInput` polls `/dev/gpiochip0` on its own thread and feeds a
bounded queue — never the audio thread. (A five-button alternative layout
remains documented in the handoff; this unit uses the encoder.)

## Display

128x64 SSD1306 at I2C address **0x3C** on `/dev/i2c-1` — **SDA GPIO2
(pin 3), SCL GPIO3 (pin 5)**, confirmed on the bench unit. The model renders
a 16x8 character grid (`PanelModel::renderLines()`); `Ssd1306Display` maps
it to the 128x64 framebuffer with the project's own 5x7 font
(`src/ui/ssd1306.cpp`) and `flush()` pushes pages over I2C on the UI worker
thread (`PanelWorker`). An absent or slow display returns false from
`flush()` and never blocks MIDI or audio. Contrast (`0x81`), display on/off
(`0xAE`/`0xAF`) and 180-degree flip (`0xA0/0xC0` vs `0xA1/0xC8`) are sent only
when the value changes.

## Tracker access (same macros, other transport)

CC 21..24 → macro IDs 21..24 of the active engine, CC 7 → VOLUME, CC 64 →
sustain. See `docs/MACROS_AND_CONTROLS.md`.

## Host simulator

```bash
./build/tools/zero-panel-sim --presets presets --engine westcoast
# w/s/a/d navigate, Enter select, Backspace back, r render phrase to WAV,
# t steps the scripted telemetry sequence (offline, idle, sustained chord,
# voice cap, clip, xrun, stale snapshot, reset), q quits from Home
```

## Physical test steps (pending — no Pi Zero available in this session)

Confirmed wiring on the bench unit (see `docs/PINOUT.md`): OLED SSD1306 at
0x3C on i2c-1 (SDA GPIO2/pin3, SCL GPIO3/pin5); EC11 encoder CLK GPIO4/pin7,
DT GPIO14/pin8, KEY GPIO17/pin11. Run `zero-os-daemon --panel ...` on the Pi.

1. Boot with `--panel`; confirm the Home screen on the OLED shows engine,
   preset and MIDI activity while a Tracker phrase plays (turning moves the
   menu highlight, short press enters, long press goes back).
2. Navigate Engine → westcoast → Preset → Bongo Sync; play notes from the
   Tracker and confirm the four macros on screen respond to CC 21..24.
3. Edit FOLD with the encoder during a sustained note: no clicks (10 ms
   per-sample smoothing), value shown matches the CC value sent.
4. Check encoder bounce/detent reversal and key bounce against the same
   navigation cases as the simulator (`suite_panel_hw` covers the logic).
5. Power-cycle: confirm no stuck notes and that the last engine/preset is
   restored from the state snapshot.

## Graphical view (2026-12-08)

The OLED is drawn by `drawPanel()` ([panel_view.cpp](../src/ui/panel_view.cpp)):
a filled header band with the audio status chip and a MIDI lamp, voice pips,
load and peak meters, macro sliders with a percent readout, lists with a
scrollbar, and footer hints for the encoder directions. It uses the
`Ssd1306Display` primitives (`drawLine`, `drawRect`, `fillRect`,
`invertRect`, `drawTextScaled`), all clipped to 128x64. The text frame from
`PanelModel::renderLines()` is unchanged and still drives `zero-panel-sim`.
Evidence so far is the host test suite and simulator renders
(`zero-oled-shot`); it has **not** been shown on a physical display.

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
