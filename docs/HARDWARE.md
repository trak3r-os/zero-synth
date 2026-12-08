# Hardware

## Required

- Raspberry Pi Zero (original): BCM2835, ARM1176JZF-S, ARMv6, 1 GHz, 512 MB,
  32-bit Raspberry Pi OS Lite, microSD. **Not** a Zero 2 W.

## Optional peripherals

| Part | Interface | Notes |
|---|---|---|
| OLED SSD1306 128x64 | I2C, addr 0x3C | primary display |
| OLED SH1106 128x64 | I2C, addr 0x3C | alternative controller |
| Rotary encoder EC11 | GPIO (A/B/SW) | with pull-ups, 3.3 V only |
| DAC PCM5102A | I2S (GPIO18/19/20/21) | line out |
| MIDI TRS IN/OUT | UART GPIO14/15 via proper MIDI opto circuit | 3.3 V logic, 5 V-tolerant circuit per MIDI spec |

## Rules

- All GPIO are 3.3 V. Never apply 5 V to a GPIO input.
- Avoid UART pins (GPIO14/15) for GPIO use while MIDI DIN is fitted.
- Avoid GPIO18–21 while the I2S DAC is fitted.
- The USB OTG port cannot be host and gadget simultaneously; switching
  profiles requires a reboot.
