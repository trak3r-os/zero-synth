# TRACK3R-OS integration — verified capabilities

Source inspected: `trak3r-os/track3r-os` (dev checkout, v1.4.1 era, commit `1fedd479`).

> **Update 2026-12-08.** TRACK3R-OS branch `feat/OS-APPMIDI-C1` (tag `v1.4.2-b1`, commit
> `0f2b722e`, unmerged when checked) adds app MIDI out / SysEx in (module ABI 1.14) and a per-module
> project blob (ABI 1.15). That is the Tracker-side capability the ZERO LINK app needs; details and
> caveats in [TRACK3R_TMOD_HANDOFF.md](TRACK3R_TMOD_HANDOFF.md). The rest of this page describes the
> `1fedd479` source.
Every claim below is backed by a file in that repository; nothing is assumed
from documentation alone.

## 1. USB roles

- **The Polyend Tracker (MK66FX1M0) is a USB *device only*.** No USB host
  mode exists in `platform/` or `hal/` (grep for host-mode drivers returns
  nothing). The USB0 peripheral is driven as a device (`usb/src/`,
  `docs/specs/OS-006-usb.md`).
- Therefore **Perfil A (Pi as USB Host, Tracker as device) is the only
  physically possible USB direction** between the two devices. The Pi Zero's
  OTG port must be in host mode; the Tracker plugs in as a UAC2 + MIDI device.
- Two device modes exist in TRACK3R-OS (`usb/src/descriptors.cpp`):
  - **STANDARD**: USB MIDI 1.0 + CDC `diag` console.
  - **AUDIO**: UAC2 + USB MIDI + CDC.

## 2. USB descriptors and endpoints (verified in `usb/src/descriptors.cpp`)

- **MIDI**: one bulk OUT endpoint (host→device, feeds embedded MIDI IN jack
  1) and one bulk IN endpoint (device→host, jack 3), plus the external DIN
  jacks (jack 2 IN, jack 4 OUT). Class: MIDI Devices 1.0.
- **UAC2 audio** (`usb/src/uac2.cpp`, `usb/src/iso_audio.cpp`):
  - **IN stream (device→host)**: isochronous IN endpoint, a *raw stem tap* of
    the mixer — this is the Tracker's audio going out over USB.
  - **OUT stream (host→device)**: isochronous OUT endpoint, an *engine source
    with its own level in the mixer* (`usb_return` config flag) — this is the
    return path where ZERO-OS audio would enter the Tracker mixer.
  - **Sample rate: 44,100 Hz only** (single discrete clock rate, Q10.14
    feedback at Full Speed; 44/45 frames per packet packetiser).
  - **Full Speed only** (USB 1.1 12 Mbit/s); wMaxPacketSize sized
    channels × 2 B × 45.
  - No Feature Unit by design (mute/volume stalled at class-request level).
- **CDC**: `diag` console for diagnostics/firmware transfer (MSC-like
  `fw` command), not audio.

## 3. Audio flow directions (real)

```
Tracker engines ──► mixer ──► [stem tap] ──► UAC2 IN ──► Pi Zero (ZERO-OS input, future)
Pi Zero (ZERO-OS synth) ──► UAC2 OUT ──► Tracker "return" engine source ──► mixer ──► SGTL5000 / UAC2 IN
```

**Bidirectional USB Audio already exists in TRACK3R-OS** (IN tap + OUT
return). What is missing for ZERO-OS is only on the Pi side: a UAC2 *host*
endpoint (the Pi Zero OTG in host mode must run a UAC2 host driver — Linux
`snd-usb-audio` covers this once the Tracker enumerates) and routing in
ZERO-OS.

## 4. MIDI (verified in `midi/`)

- Parser model: `midi/include/o3os/midi/message.h` — full channel voice +
  system common + SysEx byte model.
- MIDI Learn exists (`midi/include/o3os/midi/cc_in.h`,
  `model/include/o3os/model/params.h`).
- Clock: `midi/include/o3os/midi/clock_dll.h` (clock DLL for MIDI Clock).
- USB MIDI binding: `midi/include/o3os/midi/usb_bind.h`, `usb_out.h`.
- The Tracker sends notes/CC/pitch bend/clock/program change over USB MIDI
  to a host; it also has DIN MIDI IN/OUT.

## 5. Compatibility with ZERO-OS

| Feature | Status | Evidence |
|---|---|---|
| Tracker as USB MIDI device to Pi host | Works (STANDARD/AUDIO modes) | `usb/src/descriptors.cpp` |
| Tracker audio out (UAC2 IN) to Pi | Implemented (stem tap) | `usb/src/uac2.cpp` comments |
| Pi audio into Tracker mixer (UAC2 OUT return) | Implemented (return engine source) | `usb/src/descriptors.cpp` `usb_return` |
| Sample rate | **44,100 Hz only** | `usb/src/uac2.cpp` clock GET RANGE |
| USB host mode on Tracker | **Not present** | no host driver in `platform/`/`hal/` |
| SysEx between devices | Possible via USB MIDI bulk | parser supports SysEx |

## 6. Pending work / needed changes

- **ZERO-OS side**: implement UAC2 host capture/playback at **44.1 kHz** (not
  48 kHz when talking to the Tracker), USB MIDI host via ALSA sequencer,
  TRACK3R LINK SysEx protocol (see `docs/TRACK3R_LINK_PROTOCOL.md`).
- **TRACK3R-OS side (proposal, not applied)**: nothing strictly required for
  MVP. Optional improvements: expose per-engine return level over SysEx,
  add a second clock rate (48 kHz), document the return stem in the mixer UI.
- **Physical limits**: Full Speed USB (12 Mbit/s) caps simultaneous streams;
  UAC2 stereo 44.1 kHz 16-bit ≈ 1.4 Mbit/s per direction — the return path is
  affordable alongside MIDI, but multichannel stems + return together can
  saturate Full Speed. Measure on hardware.

## 7. Hardware limitations of the pair

- Pi Zero: ARMv6, 1 core, 512 MB — USB host mode shares the single OTG
  controller; no simultaneous gadget mode on the same port.
- Tracker: 44.1 kHz fixed UAC2 clock; MK66 CPU budget is tight, so heavy
  SysEx traffic should be throttled (TRACK3R LINK fragments messages).

## 8. Live LINK on the Pi Zero

The daemon answers TRACK3R LINK SysEx on its ALSA sequencer client `zero-os` (port `ZERO-OS MIDI`):
HELLO, snapshot read (empty StateDump) and restore (StateDump with a snapshot). Wire format and limits:
[TRACK3R_LINK_PROTOCOL.md](TRACK3R_LINK_PROTOCOL.md). The Tracker side is [tracker/zero-link/](../tracker/zero-link/README.md).

How it behaves, and why it is safe on the audio thread:

- A restore is validated and, if it names another engine, the replacement is created and initialised on the
  control thread. The audio thread only takes the finished object at a block boundary and hands it back; it
  never allocates or frees. The ACK is sent after the swap. The old engine is deleted only after the panel
  thread has moved to the new one.
- A snapshot read is answered from parameter values the audio thread copies at a block boundary; a patch with
  more than 127 parameters is refused with an Error frame, never truncated. The patch name is always `(live)`.
- Frames the daemon emits are at most 199 bytes (the Tracker drops 255+ byte SysEx on USB-in).
- A repeated identical restore is only ACKed (not applied again) within 4 s of its application; later it is
  applied again.
- The daemon applies any valid restore it receives. If nothing reads the Tracker's USB MIDI port, the Tracker
  holds the app's frames and delivers them when a reader opens the port, so an old RESTORE can arrive late.

Checking the Pi side without a Tracker: `zero-link-probe` (installed in `/opt/zero-os/bin` on the bench Pi,
built with the other tools when ALSA is available) runs the same protocol core that is compiled into the
`.tmod` against the running daemon:

```sh
zero-link-probe ping                                   # peer id and protocol version
zero-link-probe capture stash cc:21:100 wait:300 capture unstash restore wait:300 capture
#   capture A, change macro 1, capture B, bring A back, restore it, capture again: the last CRC equals A's
zero-link-probe capture stash craft:analog restore wait:200 capture unstash restore wait:200 capture
#   swap to another engine through a restore and back
```

It is not a Tracker: USB-MIDI transport, the Tracker's SysEx limits and the OS's io table are not exercised.
What was run, where, and what is still unproven: [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md).
