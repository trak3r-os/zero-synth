# USB Host — standalone profile (Pi Zero hosts the Tracker)

In the **standalone** profile the Pi Zero (original, ARMv6) is the USB
**host** and the Polyend Tracker running TRACK3R-OS is the USB **device**
(verified: TRACK3R-OS implements UAC2 device + USB MIDI device, Full Speed,
44.1 kHz, device-only — see `docs/TRACK3R_INTEGRATION.md`; this is the only
physically possible USB direction between the two).

```
[5 V power supply] ──► Raspberry Pi Zero ──micro-USB OTG cable──► Polyend Tracker
                        (OTG DATA port)                            (TRACK3R-OS)
```

The intent: power only the Pi Zero; plug the Tracker into the Pi's OTG data
port; the Pi enumerates it over USB. **See the power warnings below before
connecting anything.**

## Profile selection (explicit, reboot required)

The Pi Zero has a single OTG controller that is either host or gadget at boot.
Switch profiles with:

```bash
scripts/set-profile.sh standalone        # dry-run: prints the exact diff, writes nothing
sudo scripts/set-profile.sh --apply standalone   # backs up, writes, prints "REBOOT REQUIRED"
sudo reboot
# back to the Audioface gadget profile:
sudo scripts/set-profile.sh --apply audioface && sudo reboot
```

The script is idempotent (running it twice changes nothing), backs up
`/boot/firmware/config.txt` and `cmdline.txt` to timestamped
`*.bak.zero-os.<unix-ts>` copies before any write, and only touches the
marked block in `config.txt` plus the `profile=` line in
`/etc/zero-os/zero-os.conf` — nothing else. The daemon reads the profile from
`/etc/zero-os/zero-os.conf` (`systemd/zero-os.service` passes
`--config /etc/zero-os/zero-os.conf`).

The `audioface` profile (Pi Zero as USB gadget towards the rpi-audio
Audioface, Pi 5 host) is unchanged and keeps working — see
`docs/USB_GADGET.md`.

## What ZERO-OS receives from the Tracker

- USB MIDI via ALSA sequencer, connected automatically at startup:
  Tracker → ZERO-OS (Note On/Off, velocity, CC, pitch bend, Program Change,
  Clock/Start/Stop/Continue) and ZERO-OS → Tracker (parameter feedback and
  TRACK3R LINK SysEx, `docs/TRACK3R_LINK_PROTOCOL.md`).

## What ZERO-OS sends back

- USB Audio UAC2 OUT → the Tracker's "USB RETURN" engine source (its mixer
  input): ZERO-OS stereo synth audio at **44,100 Hz, S16_LE, 2 channels**.
  **The Tracker must be in AUDIO mode with USB RETURN enabled**, otherwise
  no UAC2 interface exists and the audio path cannot open.

## Device discovery (daemon, control thread only)

- The Tracker's ALSA PCM is found by **stable identity** — card id/name from
  `/proc/asound/cards`, cross-checked against USB VID:PID in sysfs
  (`/sys/class/sound/cardN/device`) when configured — never by card index.
  The PCM name used is `hw:<card-id>,0` (e.g. `hw:TRACK3R,0`), which survives
  re-enumeration. `src/usb/tracker_discovery.*`.
- The Tracker's ALSA sequencer ports come from `/proc/asound/seq/clients`
  (same identity match; the READ-capable port is Tracker→ZERO-OS, the
  WRITE-capable port is ZERO-OS→Tracker) and are connected with
  `snd_seq_connect_from/to`.
- Both are configurable in `/etc/zero-os/zero-os.conf` (`tracker_pcm`,
  `tracker_midi`, `tracker_vid`/`tracker_pid`); `auto` (the default) means
  detect. A `--pcm` daemon flag overrides the PCM entirely.
- Discovery and reconnect run on the daemon's **control thread**. The audio
  thread never probes devices, allocates, logs or takes locks (AGENTS.md).

## Hot-plug and boot order

The Pi may boot before the Tracker, or the Tracker may be unplugged live.
"No Tracker" is a **recoverable device error**: the control thread retries
with exponential backoff (1 s doubling to a 30 s cap), counts and reports
attempts/failures in the journal, and never crashes or spins
(`src/usb/reconnect.h`). On disconnect the engine is reset (all voices
released — no stuck notes) before the next attempt.

## Setup

```bash
sudo scripts/set-profile.sh --apply standalone && sudo reboot
sudo scripts/install.sh            # if not installed yet
systemctl start zero-os.service
scripts/diagnose.sh                # profile, OTG role, USB devices, Tracker detection, undervoltage
```

## ⚠ Power warnings — HARDWARE-PENDING, not verified

Nothing below has been measured in this repo. Until the measurements exist,
treat all of it as **unverified**:

- **Pi Zero VBUS on the data (OTG) port and its current capability** — not
  verified. The original Pi Zero's micro-USB data port is wired to the 5 V
  rail through a polyfuse on most revisions, but the deliverable current is
  not established here.
- **Whether the Tracker accepts power through its USB device port, and the
  Tracker's current draw** — not verified anywhere in this repo.
- **Never connect the Tracker's own PSU and the Pi's PSU at the same time**
  until backfeed behaviour is verified on real hardware. Two supplies on one
  USB power rail can fight each other; do it only after measuring.

Measurement procedure (run on the real hardware, record in
`docs/DEVELOPMENT_STATUS.md`):

1. Inline USB power meter between the Pi's OTG port and the Tracker: record
   the Tracker's inrush and steady-state current draw in AUDIO mode.
2. `vcgencmd get_throttled` before, during and after Tracker power-up —
   bit 0 (under-voltage) and bit 16 (currently throttled) must stay clear.
3. `dmesg | grep -i 'under-voltage\|Undervoltage'` — any line is a failure.
4. Compare the meter's 5 V reading against the Pi's 5 V rail under load.

## Physical test checklist (real hardware — all pending)

1. **Cable**: micro-USB OTG cable into the Pi's **DATA** port (the middle
   micro-USB), **not** the PWR IN port. Power the Pi from its PWR IN port.
2. **Power-up order**: power the Pi first, let it boot
   (`systemctl status zero-os.service` — the daemon logs Tracker retries),
   then connect the Tracker. (Booting with the Tracker already attached must
   also work — test both.)
3. **Enumeration**: `lsusb` shows the Tracker (UAC2 + MIDI composite);
   `aplay -l` lists the Tracker's card (e.g. `card 1: TRACK3R ...`);
   `aconnect -l` lists its sequencer ports.
4. **Daemon log** (`journalctl -u zero-os.service`): `Tracker PCM detected:
   hw:TRACK3R,0`, `MIDI: Tracker 24:0 -> ZERO-OS`, `ALSA MIDI + audio running`.
5. **Sound path**: on the Tracker, AUDIO mode, USB RETURN enabled and routed
   in the mixer. Send a Note On from a Tracker track → ZERO-OS engine sounds
   → the sound returns into the Tracker mixer through USB RETURN (check at
   the Tracker's headphone/line out).
6. **Hot-plug**: unplug the Tracker live → daemon logs a device error, counts
   it, retries with backoff, no crash, no stuck notes; replug → sound resumes.
7. **Power measurements**: the four measurements from the section above.
8. **Profile round-trip**: `sudo scripts/set-profile.sh --apply audioface`,
   reboot, verify the gadget still enumerates on the Audioface; switch back.

## Automatic (no-manual-switch) mode — NOT implemented, hardware-pending

Phase 2 asked whether dwc2 role switching by the OTG ID pin works without a
reboot on the Pi Zero. Evidence available in this session: this repo ships no
`config.txt` overlays (`config/` holds only `zero-os.conf`); the dev host is
x86_64 and has no `/sys/class/usb_role` or dwc2 (`zero-usb-diag` reports
`otg_role unknown`, `dwc2_dr_mode unknown`). The runtime knobs that would be
needed — `dtoverlay=dwc2,dr_mode=otg`, the ID pin, a writable
`/sys/class/usb_role/usb0/role`, plus a safe teardown/rebind of the ConfigFS
gadget — **cannot be shown to work from the available config, and no Pi Zero
was available to test**. Per the honesty rules this is therefore **not
implemented**: the explicit profile with reboot (above) is the only supported
mode, and `profile=auto` is rejected by the config parser. To make automatic
mode feasible, verify on the Pi Zero: boot with `dr_mode=otg`, check
`/sys/class/usb_role/usb0/role` follows the ID pin, write `host`/`peripheral`
to it at runtime and confirm the gadget rebinds without reboot; only then
would a role watcher be added.
