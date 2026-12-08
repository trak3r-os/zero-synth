# ZERO-OS USB gadget

The Pi Zero acts as a USB device. The Pi 5 Audioface hosts the Pi Zero
and Tracker. A computer can host the Pi Zero for bench testing.
The synth gadget exposes two interfaces.

- **USB MIDI IN/OUT** (`f_midi`)
- **USB Audio Class 2 stereo** (`f_uac2`) at 44.1 kHz — synth output to
  the Audioface or computer

## Setup

Configure `dwc2` in peripheral mode and boot before running
`sudo scripts/setup-usb-gadget.sh`. The script binds the ConfigFS profile
for the current boot. Use a separate management connection when applying
the synth profile. USB Ethernet and the synth profile currently need the
same controller, so the script reports an occupied controller without
unbinding it. The direct USB SSH bench uses the USB Ethernet profile.

## Validation status

- Linux: expected to work with `snd-usb-audio` + ALSA seq (standard classes).
- macOS / Windows: **not yet validated** — UAC2 is class-compliant so it
  should enumerate without drivers, but this must be tested per platform
  before claiming compatibility. Track results in
  `docs/DEVELOPMENT_STATUS.md`.

Never use the same OTG controller as host and gadget at once. To use the Pi
Zero as a USB **host** instead (Tracker plugged into the OTG data port), switch
to the `standalone` profile with `scripts/set-profile.sh --apply standalone`
plus a reboot — see [USB host mode](USB_HOST.md).
