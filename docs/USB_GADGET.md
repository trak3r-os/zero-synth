# ZERO-OS USB gadget

The Pi Zero acts as a USB device. The Pi 5 Audioface hosts the Pi Zero
and Tracker. A computer can host the Pi Zero for bench testing.
The synth gadget exposes two interfaces.

- **USB MIDI IN/OUT** (`f_midi`)
- **USB Audio Class 2 stereo** (`f_uac2`) at 44.1 kHz — synth output to
  the Audioface or computer

In the audioface profile the daemon connects the gadget's `f_midi` sequencer client to
its own MIDI port by itself (both directions, re-checked every 2 s), and it keeps
retrying to open the UAC2 PCM (backoff 1 s up to 10 s) while the host is not
streaming, instead of exiting. Bench-tested on a Linux host only
([DEVELOPMENT_STATUS](DEVELOPMENT_STATUS.md)).

## Setup

Configure `dwc2` in peripheral mode and boot before running
`sudo scripts/setup-usb-gadget.sh`. The script binds the ConfigFS profile
for the current boot. Use a separate management connection when applying
the synth profile. USB Ethernet and the synth profile currently need the
same controller, so the script reports an occupied controller without
unbinding it. The direct USB SSH bench uses the USB Ethernet profile.

## Choosing the USB mode from the panel

Settings > **USB MODE** (push to edit, rotate to change, push to confirm, Back to cancel):

- **ETHERNET** (default): USB Ethernet only (`g_ether`), the SSH/bench link.
- **AUDIO**: the production gadget, USB MIDI + UAC2 stereo 44.1 kHz. **No Ethernet**: a USB SSH
  session ends; switch back on the panel.

The panel only writes `usb_mode=ethernet|audio` into its settings file
(`/var/lib/zero-os/panel.conf`); the UI and the daemon run unprivileged and cannot change the
gadget. `zero-usb-mode.path` notices the change and starts `zero-usb-mode.service` (root), which
runs `scripts/usb-mode.sh apply`. The same unit runs at boot, so the saved mode survives reboots.
`usb-mode.sh` is idempotent, runtime-only (nothing in `/boot` or `/etc`), reads exactly one
strictly matched line from the settings file, rolls back to `g_ether` if a switch fails half-way,
does nothing in the `standalone` profile (the Pi is the USB host there), and restarts
`zero-os.service` after a change so the daemon re-opens or drops the UAC2 sound card.

```bash
sudo scripts/usb-mode.sh status                 # active mode and what the panel asked for
sudo scripts/usb-mode.sh audio --dry-run        # show the plan only
sudo scripts/usb-mode.sh ethernet               # force a mode by hand (e.g. from the console)
```

The settings file is the source of truth: a mode forced by hand lasts only until the next `apply`
(the next time the panel saves a setting, or a reboot).

`scripts/install.sh` installs the script and both units. Status (details and dates in
`docs/DEVELOPMENT_STATUS.md`): the panel row is simulator-tested; on the real board the explicit
`audio`/`ethernet` switch, the `.path` trigger (rewriting `panel.conf` started the service), the saved
`usb_mode=audio` being applied after a **power cycle**, and audio + MIDI working afterwards were verified
(units copied by hand, not through `install.sh`; checked from a Linux host only, because AUDIO mode has no
SSH). The way back with the OLED (Settings > USB MODE > ETHERNET) was also run on the board and SSH returned.
**Not tested on hardware:** a boot without the host connected, macOS and Windows hosts.

**Getting back in after AUDIO is saved:** the Pi Zero has no Wi-Fi, so a board saved in AUDIO mode has no
network access. Use Settings > USB MODE > ETHERNET on the OLED, or mount the SD card's root filesystem on
another computer and change `usb_mode=audio` to `usb_mode=ethernet` in `/var/lib/zero-os/panel.conf`.

The gadget links UAC2 **before** MIDI on purpose: with MIDI first a Linux host created the MIDI
port but no audio PCM (`bogus bTerminalLink`).

## Bench: record the UAC2 audio on a computer while keeping SSH

The Pi's USB-Ethernet link (`g_ether`) and the synth gadget share one controller, and
the Pi Zero has no other management link. `scripts/uac2-bench.sh` swaps `g_ether` for
one ConfigFS composite gadget carrying **ECM Ethernet + UAC2 + MIDI**, reusing the same
MAC addresses and `usb0` IPv4 so the host's USB-Ethernet interface and the SSH session
survive:

```bash
# on the Pi (needs root; runtime only, nothing in /boot or /etc is touched)
sudo scripts/uac2-bench.sh check                  # optional: build the gadget WITHOUT binding it (link untouched)
sudo scripts/uac2-bench.sh up --revert-after 30   # dead-man timer restores g_ether; a failed switch rolls back by itself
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

- Linux x86_64 host, real Pi Zero (2026-12-09): the UAC2 stream was captured bit-exact (14/14 WAVs
  through the Ethernet+UAC2+MIDI bench gadget, 1 WAV through the audio-only production gadget);
  the MIDI port enumerates. The daemon's own ALSA backend into the gadget is not yet exercised.
- macOS / Windows: **not yet validated** — UAC2 is class-compliant so it
  should enumerate without drivers, but this must be tested per platform
  before claiming compatibility. Track results in
  `docs/DEVELOPMENT_STATUS.md`.

Never use the same OTG controller as host and gadget at once. To use the Pi
Zero as a USB **host** instead (Tracker plugged into the OTG data port), switch
to the `standalone` profile with `scripts/set-profile.sh --apply standalone`
plus a reboot — see [USB host mode](USB_HOST.md).
