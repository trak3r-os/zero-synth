# USB Host — TRACK3R Mode

The Pi Zero acts as USB **host**; the Polyend Tracker running TRACK3R-OS is
the USB **device** (verified: TRACK3R-OS implements UAC2 device + USB MIDI
device, Full Speed, 44.1 kHz, see `docs/TRACK3R_INTEGRATION.md`).

## What ZERO-OS receives from the Tracker

- USB MIDI: Note On/Off, velocity, CC, Program Change, pitch bend, Clock/
  Start/Stop/Continue, SysEx — via ALSA sequencer once the Tracker enumerates.
- USB Audio UAC2 IN (optional, future): the Tracker stem tap.

## What ZERO-OS sends back

- USB MIDI OUT: parameter feedback, TRACK3R LINK SysEx.
- USB Audio UAC2 OUT (the Tracker's "return" engine source): ZERO-OS synth
  audio into the Tracker mixer at **44.1 kHz**.

## Setup

```bash
sudo scripts/setup-usb-host.sh    # checks role + attached devices
scripts/diagnose.sh                # full diagnostics
```

Plug the Tracker into the Pi Zero OTG port (micro-USB), power the Pi Zero
from a reliable 5 V supply. The Tracker appears as `usb-audio` + `usb-midi`
ALSA clients. Profile switching to gadget mode requires reboot.
