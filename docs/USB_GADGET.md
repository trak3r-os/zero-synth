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

## Bench: record the UAC2 audio on a computer while keeping SSH

The Pi's USB-Ethernet link (`g_ether`) and the synth gadget share one controller, and
the Pi Zero has no other management link. `scripts/uac2-bench.sh` swaps `g_ether` for
one ConfigFS composite gadget carrying **ECM Ethernet + UAC2 + MIDI**, reusing the same
MAC addresses and `usb0` IPv4 so the host's USB-Ethernet interface and the SSH session
survive:

```bash
# on the Pi (needs root; runtime only, nothing in /boot or /etc is touched)
sudo scripts/uac2-bench.sh up --revert-after 30   # dead-man timer restores g_ether
scripts/uac2-bench.sh status
# render something to play, e.g. the engine sweep:
build/tools/zero-engine-check --presets presets --out ~/wavs

# on the computer the Pi is plugged into
scripts/uac2-capture.sh --pi USER@10.12.194.1 --pi-wavs /home/USER/wavs
# -> per file: arecord on the "ZERO-OS Synth" card, aplay on the Pi into the gadget,
#    tools/uac2_compare.py aligns and compares: EXACT / CLOSE / FAIL

sudo scripts/uac2-bench.sh down                   # or wait for the timer / reboot
```

What this proves, and what it does not: it exercises the Pi's UAC2 *USB audio path*
(gadget -> host sound card) with audio the engines rendered on the Pi. It does not run
the daemon's ALSA backend into the gadget (the installed daemon plays to the PCM in
`ZERO_PCM`), and it says nothing about macOS/Windows hosts. `down` restores `g_ether`
with the saved MACs; if anything goes wrong, a reboot always returns the board to its
normal `g_ether` state.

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
