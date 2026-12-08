# Local panel (OLED + controls)

The local panel is a **hardware-independent model** (`src/ui/panel_model.*`)
plus two physical front-ends. The model is exercised by the keyboard
simulator (`tools/zero-panel-sim`) and by unit tests (`suite_panel`); the
OLED/I2C/GPIO driver runs only on the Pi Zero.

The next navigation and telemetry pass is specified in the
[OLED navigation and performance handoff](OLED_NAVIGATION_HANDOFF.md).

## Screens and actions

- **Home**: engine, preset, voices used/available, MIDI activity and an audio
  status cue (`AUDIO OK` / `WAIT HOST` / `OFFLINE` / `XRUN`). Select → Engine,
  Up → Macros, Down → Preset, Left → Performance.
- **Engine**: list of registered engines (sine, westcoast, fm, digital).
  Select switches engine at once; descriptors + macro list are republished
  together so stale edits cannot hit reused IDs.
- **Preset**: factory presets discovered from `presets/<engineId>/*.json`.
  Select loads and applies them (unknown IDs ignored).
- **Macros** (Quick controls): the four macros (stable parameter IDs 21..24)
  with real names (FOLD/RATIO/STRIKE/DECAY etc.), a value bar and real
  value+unit. Select enters edit, Up/Down step 0.02, Select confirms, Back
  restores the value at edit entry.
- **Performance**: overview page (`VOICES`, `RENDER`, `WORST`, `PEAK`,
  `XRUNS`, `LATE`, `SELECT DETAILS`) and a details page (rate, period, clips,
  event drops, generation, `RESET COUNTERS` with a confirmation prompt).
  Turn changes pages, Select enters the focused action, Back returns.
  All values come from the published `PanelTelemetry` snapshot
  (`src/ui/panel_telemetry.h`), never from a live engine pointer; `!` marks
  xruns and `*` a stale snapshot. The worker redraws whenever the telemetry
  generation changes.

Actions come from the confirmed control on this unit — an EC11 encoder with
push key (see `docs/PINOUT.md`):

| Action | EC11 (confirmed wiring) |
| --- | --- |
| Up / Down | rotate — CLK GPIO4 (pin 7), DT GPIO14 (pin 8) |
| Select | short press of KEY — GPIO17 (pin 11) |
| Back | long press (>= 600 ms) of KEY — GPIO17 (pin 11) |

GPIO numbers are BCM; physical pins in parentheses. Lines are active-low
with internal pull-ups. The quadrature decoder (`QuadratureDecoder`) emits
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
`flush()` and never blocks MIDI or audio.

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
   preset and MIDI activity while a Tracker phrase plays (encoder turn
   moves the cursor, short press selects, long press goes back).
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
