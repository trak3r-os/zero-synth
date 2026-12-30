# Hardware

## Required

- Raspberry Pi Zero (original): BCM2835, ARM1176JZF-S, ARMv6, 1 GHz, 512 MB,
  32-bit Raspberry Pi OS Lite, microSD. **Not** a Zero 2 W.

## Optional peripherals

| Part | Interface | Notes |
|---|---|---|
| OLED SSD1306 128x64 | I2C, addr 0x3C | the only supported display; there is no driver for the SH1106 |
| Rotary encoder EC11 | GPIO4 (CLK), GPIO14 (DT), GPIO17 (KEY) | with pull-ups, 3.3 V only; see [PINOUT](PINOUT.md) |
| DAC PCM5102A | I2S: GPIO18 (BCK), GPIO19 (LRCK), GPIO21 (DIN); SCK to GND | line out, not tested; wiring and setup in [PINOUT](PINOUT.md#i2s-dac-pcm5102a-optional-not-tested-on-this-unit) |
| MIDI TRS IN/OUT | UART GPIO14/15 via proper MIDI opto circuit | 3.3 V logic, 5 V-tolerant circuit per MIDI spec; not together with the encoder, which uses GPIO14 |

## Rules

- All GPIO are 3.3 V. Never apply 5 V to a GPIO input.
- Avoid UART pins (GPIO14/15) for GPIO use while MIDI DIN is fitted.
- Avoid GPIO18–21 while the I2S DAC is fitted.
- The USB OTG port cannot be host and gadget simultaneously; switching
  profiles requires a reboot. Use `scripts/set-profile.sh` (see
  [USB host / standalone](USB_HOST.md) and [USB gadget](USB_GADGET.md)).

## USB OTG data port — two profiles

| Profile | Role | Connect | Power |
|---|---|---|---|
| `audioface` (default) | USB gadget (UAC2 + MIDI) | Pi Zero OTG → rpi-audio Audioface (Pi 5 host) | from the host |
| `standalone` | USB host | Pi Zero **DATA** micro-USB port → Polyend Tracker (TRACK3R-OS, AUDIO mode + USB RETURN) | **hardware-pending**: Pi VBUS capability on the data port and Tracker acceptance of device-port power are NOT verified; never connect the Tracker's own PSU and the Pi's PSU together until backfeed is measured. See [USB_HOST.md](USB_HOST.md) for the measurement procedure. |
