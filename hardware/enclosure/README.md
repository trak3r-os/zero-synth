# Enclosure (3D print)

Three binary STL files, ready to slice. Sizes are measured from the files
(bounding boxes), in millimetres.

| File | Size (X × Y × Z) | Print orientation |
| --- | --- | --- |
| [print_tub.stl](print_tub.stl) | 133 × 118 × 36.2 | Open side up, as exported |
| [print_lid.stl](print_lid.stl) | 133 × 118 × 4.9 | Upside down (the exporter laid it on its flat face), as exported |
| [print_knob.stl](print_knob.stl) | 18 × 18 × 12 | As exported |

The lid and the tub share the same 133 × 118 footprint. In the lid file the
part sits at Z = 33.7 to 38.6 mm and the knob at Z = 39.6 to 51.6 mm, i.e. in
assembled position above the tub, so slicers that do not auto-drop to the bed
need "place on bed" for the lid and knob.

**Provenance.** Exported from the `rpi-audio` enclosure work
(`out/ret/print/`, derived from `rpi-audio-enclosure.v9.scad`, with the OLED
cut-outs taken from the owner's own V5 panel). The `.scad` sources stay in that
repository; only the print files are copied here.

**Not verified in this repository:** that a Raspberry Pi Zero, the OLED and the
EC11 encoder fit the tub, where the screw bosses and cut-outs are, the
tolerances, or a test print. Print one tub and check the fit before printing a
batch.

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
