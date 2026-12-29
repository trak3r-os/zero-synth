# Pinout (confirmed on the bench unit)

## OLED (SSD1306, I2C) — confirmed

| OLED | Pi Zero |
|---|---|
| VCC | 3.3 V — physical pin 1 |
| GND | GND — physical pin 6 |
| SDA | GPIO2 — physical pin 3 |
| SCL | GPIO3 — physical pin 5 |

I2C bus `/dev/i2c-1`, address configurable, default **0x3C**.

## Encoder (EC11 with push key) — confirmed

| Encoder | Pi Zero | Physical pin |
|---|---|---|
| CLK | GPIO4 | 7 |
| DT | GPIO14 | 8 |
| KEY (push) | GPIO17 | 11 |
| GND | GND | 9 |

Internal pull-ups, active-low. One logical detent per click; short press =
Select, long press (>= 600 ms) = Back. **Note:** GPIO14 was previously
proposed as MIDI DIN TX — that optional DIN MIDI is dropped on this unit
(USB gadget MIDI is the transport); do not use GPIO14 for both.

## I2S DAC (PCM5102A, optional, not tested on this unit)

| DAC | Pi Zero | Physical pin |
|---|---|---|
| BCK | GPIO18 (PCM_CLK) | 12 |
| LRCK | GPIO19 (PCM_FS) | 35 |
| DIN | GPIO21 (PCM_DOUT) | 40 |
| SCK | GND | not a GPIO |

DIN is the data input of the DAC, so it goes to the data **output** of the Pi, GPIO21. GPIO20 (PCM_DIN) is the
Pi's own input: leave it free.

## MIDI DIN (optional, not on this unit)

Would need GPIO15 (RX) and a free TX pin (GPIO14 is taken by the encoder
DT); use the USB gadget MIDI path instead.
