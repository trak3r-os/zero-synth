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

Connect GND too, and power the board as its maker says: some take 3.3 V, others 5 V. On boards with FMT and XSMT
(or XMT) pins or solder jumpers, FMT goes low and XSMT goes high; with XSMT low the DAC stays silent. The output is
line level: use an amplifier, a mixer or powered speakers.

### Enable it

> **Not tested.** These steps come from the code of the synth and from the Raspberry Pi overlay for this chip.
> Nobody has run them on a Pi Zero with a DAC yet. If you do, please open an issue and say how it went.

The synth plays to one ALSA device, set by `ZERO_PCM`. By default that is the USB sound card; here it becomes the DAC.
This is for the default `audioface` profile: `standalone` ignores `ZERO_PCM`.

1. With the power off, wire the DAC as in the table above.
2. Back up the boot configuration: `sudo cp /boot/firmware/config.txt /boot/firmware/config.txt.bak.dac`
3. Add this line at the end of `/boot/firmware/config.txt`, under `[all]`, and reboot:

   ```
   dtoverlay=hifiberry-dac
   ```

4. Run `aplay -l`. The DAC should be listed as `sndrpihifiberry`. If its name is different, use that name in step 5.
5. In `/etc/zero-os/zero-os.env`, set `ZERO_PCM` (change the line if it is already there):

   ```
   ZERO_PCM=hw:CARD=sndrpihifiberry,DEV=0
   ```

6. Restart the synth and read its log:

   ```bash
   sudo systemctl restart zero-os
   journalctl -u zero-os -n 30
   ```

   It should say `ALSA MIDI + audio running on 'hw:CARD=sndrpihifiberry,DEV=0'`.

MIDI still comes in over USB. The computer still sees the USB sound card, but it is silent: the synth plays to one
output at a time.

To go back, set `ZERO_PCM=hw:CARD=UAC2Gadget,DEV=0`, remove the `dtoverlay=hifiberry-dac` line and reboot.

## MIDI DIN (optional, not on this unit)

Would need GPIO15 (RX) and a free TX pin (GPIO14 is taken by the encoder
DT); use the USB gadget MIDI path instead.
