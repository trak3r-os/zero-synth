# ZERO-OS OLED navigation and performance handoff

Build a panel that lets the musician change sounds during a Tracker song and
see whether the original Raspberry Pi Zero is keeping up. Keep the current
SSD1306 128×64 display and 16-column by 8-row text layout for the first pass.
Use the EC11 rotary encoder and its integrated push switch as the sole physical
control. The simulator exercises the same three input gestures. Verify the
actual encoder wiring and display on the target before marking the panel
complete. A future dedicated Back button can emit the existing Back action.
[Existing panel](PANEL.md), [pinout](PINOUT.md).

## Navigation

| Screen | Display and behavior |
|---|---|
| Home | Show the active engine and preset, voices used and available, recent MIDI activity, and audio status. Turn to focus **Menu**, **Quick controls** or **Performance**, then press to open it. Start with **Menu** focused. |
| Sound | Browse engine and preset catalogs from the current registry. Highlight the active item. Browsing leaves the current patch sounding. Confirm a change, show `LOADING`, then show the selection once the audio owner acknowledges it. Restore the prior display after a rejected load. |
| Quick controls | Show the four CC 21–24 macros with their current values. Press to edit one, turn to preview it, press to keep the value, and hold to cancel according to the conflict rule below. |
| Parameters | Build rows from the Engine SDK descriptors. Display named enum choices, bool states, integer steps and real units. Show a short active label in the list and the full label and value on the edit screen. Mark parameters that need patch preparation and apply them on confirmation. |
| Performance | Show audio load, voices, output peak, missed render deadlines and ALSA xruns. A separate detail view shows rate, period, clips and event drops. Keep it open during playback. |
| Settings | Offer only settings the firmware can apply and persist. Save brightness when that control is implemented. Put **Reset counters** in Performance with a confirmation prompt. |

- In lists, each detent moves the cursor one row. A short press opens the
  focused item or confirms the edit. A long press returns one level or
  cancels the edit. Keep the existing debounced long press as a single event
  and suppress a short press on release. Turn to switch between the two
  Performance pages. Press on the detail page to open **Reset counters**
  and ask for confirmation. Use these same actions in the simulator.
- Keep the selected row in the viewport and mark additional entries above
  or below it. A list remembers its selection when the user returns within
  the same engine. Use stable IDs to restore focus across catalog refreshes.
  Put **Sound**, **Quick controls**, **Parameters**, **Performance** and
  **Settings** in the main menu.
- Use one frame per state. Reserve enough space for the focused row and
  live value. Use a short label in lists and allow the full name on its own
  detail rows. Keep status text still while playing. Use text cues such as
  `AUDIO OK`, `WAIT HOST` and `XRUN` so alerts work on a monochrome display.
- During a knob edit, tag previews with the active patch generation and
  parameter ID. Preview and confirm return the canonical applied value.
  Back restores the entry value if it still owns the latest edit. If MIDI or
  the Tracker has changed that parameter since the preview, refresh to the
  applied value and leave the external edit intact. A patch change cancels
  an in-flight edit and discards its pending previews.

The overview fits the current text grid. Use the same positions and units
in the simulator and on the SSD1306.

```text
PERFORMANCE
VOICES      4/6
RENDER     28 %
WORST     1.8ms
PEAK     -9dBFS
XRUNS         0
LATE          0
TURN FOR DETAILS
```

## Performance data and definitions

| Field | Source and display rule |
|---|---|
| Voices | Read the active engine's count at a render boundary. Show active over measured or configured cap. Include releasing voices if they consume slots. If an engine only reports a total, display that total. A layered voice still counts as one note voice. |
| Render load | Measure elapsed time spent in the block hook, DSP and PCM conversion before ALSA waits. Divide by the negotiated period duration. Display a rolling average and a recent worst block. Label the metric `RENDER` so it represents the audio budget separately from system CPU usage. |
| Late blocks | Count blocks whose measured render work exceeds the negotiated period budget. Report ALSA xruns independently from that estimate, since an underrun can also stem from scheduling or transport. |
| Output | Calculate the peak before the backend clamp and count clipped samples. If the engine has its own clip counter, show that separately from PCM clipping. Hold the peak briefly so an attack remains visible. Format dBFS off the audio thread. Show a silent marker until audio has produced a measurable signal. |
| Transport | Publish the actual PCM sample rate and frames per period, MIDI activity, and counted ingress overflows or drops. Display USB host presence or audio streaming state when the backend can observe it. |
| Validity | Tie data to the current engine and PCM generation. Show a waiting or unavailable state until the first valid measurement. Retain the previous measurement only with a stale indication. Reset counters from a command acknowledged by the audio owner. |

Use the existing ALSA timing and counters as the starting point. The current
backend provides a per-block DSP timing estimate and returns its live stats
by reference. Take the display data from a published snapshot. Use negotiated
values, even when they differ from the requested 44.1 kHz or period.
[Audio stats](../src/audio/audio_backend.h), [ALSA backend](../src/audio/alsa_backend.cpp).

## Thread ownership

1. Make the audio thread the sole owner of the active synth and mutable
   counters. Publish a small fixed-size telemetry snapshot at a bounded
   cadence, starting at 5–10 updates per second. Publish the entire record
   coherently through preallocated slots with explicit ownership or a
   single-producer/single-consumer ring. Keep shared synchronization
   lock-free on 32-bit ARMv6. Check this in the ARM build.
2. The control thread consumes telemetry and caches engine and preset
   metadata. The panel consumes only that data and submits commands through
   its own bounded ingress. Merge MIDI, panel and Tracker commands on the
   control side so the control-to-audio queue has one producer. Retire
   replaced engines on the control side. Keep file parsing, patch
   preparation, parameter formatting and I2C off the audio thread.
3. Keep the display model independent of `SynthEngine*`. The current model
   reads active voices and parameters through a live pointer, and the worker
   only redraws after input or a dirty flag. Replace the live reads and make
   new telemetry invalidate the performance rows. Draw input changes promptly
   and cap periodic I2C writes. Skip unchanged frames or pages. Keep the
   service responsive if the OLED is absent.
   [Panel model](../src/ui/panel_model.cpp),
   [panel worker](../src/ui/panel_worker.cpp),
   [daemon](../src/app/daemon_main.cpp).

## Implementation and acceptance

1. Start with **Home**, a navigable **Performance** view and a scripted
   telemetry sequence in `zero-panel-sim`. Cover offline, idle, sustained
   chord, voice cap, clip, xrun, stale snapshot and reset. Verify every frame
   fits 16×8 and the focus stays visible with more than 16 engines.
2. Integrate the real published telemetry and commit acknowledgements. With a
   note playing, switch a preset, move a macro from the encoder and then from
   MIDI. Verify that displayed values match the active patch and late
   messages affect only their original generation. Exercise queue overflow,
   missing display, reconnected audio and repeated enter/back actions.
3. Complete **Parameters**. Verify enum choices, coarse and fine stepping
   where supported, cancellation, long labels, empty banks, encoder bounce
   and short and long presses. Walk through every screen and test the complete
   edit and recovery flow using only turn, press and hold. Use the existing
   panel test suites as the baseline.
4. On the original Pi Zero, capture results with the SSD1306 and encoder while
   the Tracker plays through Audioface. Compare musical playback with the
   display idle and with rapid navigation. Record period, render budget,
   missed blocks, xruns, voice cap and input-to-display latency. Capture one
   screenshot or panel photo for each main view. Record simulator and actual
   hardware evidence separately. [Development status](DEVELOPMENT_STATUS.md).
