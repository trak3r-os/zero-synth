# Enclosure (3D print)

Three binary STL files, ready to slice: each one lies on the bed the right way round, starting at 0, 0, 0.
Sizes are bounding boxes, in millimetres.

| File | Size (X × Y × Z) | Print orientation |
| --- | --- | --- |
| [print_tub.stl](print_tub.stl) | 133 × 118 × 36.2 | Open side up, as exported |
| [print_lid.stl](print_lid.stl) | 133 × 118 × 4.9 | Face down, as exported |
| [print_knob.stl](print_knob.stl) | 18 × 18 × 12 | Hollow side up, as exported |

The tub and the knob need no supports. In the lid, the 2.5 mm wide frame round the screen hangs 1.2 mm above the
bed; add supports there if your printer lets it droop.

**Nobody has printed this version.** The fit was checked on the computer only, with models of the parts below.
Print the lid and the knob first and try your parts on them.

## Fasteners

| Where | Screw | Hole |
| --- | --- | --- |
| Lid to tub (4) | M3 × 12 countersunk, up to 16 long | 2.6 mm, 14 mm deep; the screw cuts its own thread |
| Pi Zero on its bosses (4) | M2.5 × 5 | 2.3 mm, 3.5 mm deep |
| OLED under the lid (4) | M2 × 4 self-tapping | 1.8 mm, 3.4 mm deep |
| Encoder | its own M7 nut, above the lid | 7.4 mm |

## Parts it is drawn for

- **Raspberry Pi Zero v1.3**, connectors to the rear wall, positions from the
  [Raspberry Pi drawing](https://datasheets.raspberrypi.com/rpizero/raspberry-pi-zero-mechanical-drawing.pdf).
  The heights of the connectors are usual values: the drawing does not give them.
- **OLED module** of about 27 × 28 mm with holes 23.5 × 23.8 mm apart.
- **EC11 encoder** with a 6 mm D shaft (4.5 mm over the flat), about 15 mm long. From the underside of its board to
  the face the neck stands on there is room for 9 mm; the design counts with 8.2.

The microSD card has no opening: put it in before the board. The floor is closed, so do not stack this box on the
`rpi-audio` case: it would cover the fan grille of that one.

## What changed on 2026-12-27

The first files (2026-12-08) had faults that showed when they were measured against the drawing:

| | First files | Now |
| --- | --- | --- |
| USB opening | 3.1 mm off | centred on the connector |
| HDMI opening | 5.6 mm off | centred on the connector |
| Height of the three openings | centred 0.3 mm above the board, too low for the connectors | 1.45 mm (USB, power) and 1.75 mm (HDMI) |
| Room for the grips of the plugs | none | pockets 1.2 mm deep in the outside of the wall |
| Board to rear wall | 0 mm | 0.3 mm (the bosses moved forward) |
| Lid screws | 3.4 mm holes right through the floor, no thread | blind 2.6 mm holes |
| Encoder hole in the lid | 6.5 mm, less than the 7 mm neck | 7.4 mm |
| OLED posts | 0.2 mm into the glass | cut back, 0.3 mm of air |
| Knob | bore without a flat, it slipped on the shaft | D bore 6.15 mm, hollow underneath for the nut |
| Lid and knob | exported at their place in the finished box | exported lying on the bed |

Everything else is as before.

**Provenance.** The first files came from the `rpi-audio` enclosure work, with the OLED cut-outs taken from the owner's
own V5 panel. The source of these ones is `tools/zero-case/zero-synth-case.scad` in
[o3chords-web](https://github.com/trak3r-os/o3chords-web/tree/main/tools/zero-case) (OpenSCAD, GPL-3.0-or-later);
`make.py` next to it exports the STL files and repeats the checks. The same files, with step-by-step pictures:
[o3chords.com/zero-synth/build.html](https://o3chords.com/zero-synth/build.html#case).

## GPIO installation (what goes through the case)

The panel needs only five signals plus power; wiring is the same as in
[docs/PINOUT.md](../../docs/PINOUT.md) (BCM GPIO numbers, physical header pins
in brackets).

| Part | Pin on the part | Pi Zero |
| --- | --- | --- |
| SSD1306 OLED 128×64 (I2C, 0x3C) | VCC | 3.3 V [1] |
| | GND | GND [6] |
| | SDA | GPIO2 [3] |
| | SCL | GPIO3 [5] |
| EC11 encoder with push key | CLK | GPIO4 [7] |
| | DT | GPIO14 [8] |
| | KEY (push) | GPIO17 [11] |
| | GND | GND [9] |

Notes for the build:

- The encoder lines use the Pi's internal pull-ups; no external resistors are
  needed. The push key is active-low (reads low while pressed).
- **GPIO14 is the serial console TX by default.** Run
  `sudo scripts/free-uart.sh` once (it backs up `cmdline.txt` and `config.txt`,
  gives up the UART login console, and needs a reboot), otherwise the encoder DT
  line does not work. `sudo scripts/enable-panel.sh` turns on I2C and adds
  `--panel` to the service.
- Keep the 3.3 V OLED supply on pin 1; do not use 5 V.
- Controls once assembled: turn the knob to move the highlight, push to select,
  hold (600 ms) to go back. See [docs/PANEL.md](../../docs/PANEL.md).
- If the knob turns the wrong way for how you mounted it, flip `ENCODER` in the
  Settings screen, or `FLIP` if the display is mounted upside down.
