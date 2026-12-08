# ZERO-OS Song Link for TRACK3R-OS

Build the Tracker-facing app in `~/Code/zero-synth` and package it as
`zero-link.tmod` for `/modules/apps/zero-link.tmod` on the Tracker's SD
card. Use the published [TRACK3R-OS Module SDK](../../track3r-os/module/sdk/README.md)
and its Cortex-M4F toolchain for the app. ZERO-OS itself still runs on the
original ARMv6 Raspberry Pi Zero. The Pi 5 Audioface hosts both USB devices.

## What the musician does

1. Open a song on the Tracker. Launch **ZERO LINK** from the apps list.
2. Select **Capture** to read the currently sounding ZERO-OS engine and
   patch. Show the engine, patch name and a clear completion status. Save
   the song with the Tracker's normal project save.
3. Reopen that song later, launch **ZERO LINK** and select **Restore**.
   The Tracker sends the stored configuration and shows success when
   ZERO-OS acknowledges that it applied the patch. This first version
   restores on request. Automatic restore on project load would need a
   separate Tracker-owned hook because an app runs only while its page
   is open.

Store a versioned snapshot with the song. Include the stable engine ID,
patch name and normalized values keyed by stable parameter ID, including
performance macros that affect that patch. Reuse the ZERO-OS preset model
and engine-ID validation. Keep GPIO bindings, ALSA device names and
Audioface routing in device settings. Begin with one active ZERO-OS patch
per Tracker song. A copied song should restore the same patch on another
compatible ZERO-OS unit even if it lacks the original factory or user
preset.

## What the current SDK provides

- ABI 1.10 and later grant `set_own_param()` for declared app rows. The
  Tracker stores up to 32 numeric rows per app in the song's `APPM` chunk
  and hands them back before `enter()` on the next launch. These rows
  are suitable for app preferences. The SDK has no opaque project-state
  entry for the full versioned patch.
  [SDK header](../../track3r-os/module/sdk/o3module.h),
  [project format](../../track3r-os/docs/formats/o3-project.md#the-project-level-state-os-004d-midi-usbs-mixr-perf-appm).
- The TRACK3R-OS release source at `1fedd479` (v1.4.1, branches `dev` and
  `main`) declares module ABI 1.13: no app MIDI send and no SysEx receive.
- **Update 2026-12-08.** Branch `feat/OS-APPMIDI-C1` (tag `v1.4.2-b1`, commit
  `0f2b722e`, not merged into `dev`/`main` when checked) implements the
  Tracker-side capability this handoff asks for: **ABI 1.14**
  (`O3M_CAP_MIDI_OUT`: `io.midi_send` with per-call 512 B / per-frame 256 B /
  4,096 B per second limits, whole-message validation, sequencer traffic
  first; `io.sysex_read` / `io.sysex_lost`, 4 KiB capture in chunks of at
  most 256 B) and **ABI 1.15** (`O3M_CAP_PROJECT_BLOB`: `io.blob_read` /
  `io.blob_write`, 12 blobs of 4,096 B per song in the new `MBLB` chunk, kept
  when the module is missing). Its commit message reports the TRACK3R-OS host
  tests passing and says the hardware checks (USB loopback on the unit, note
  timing under an app flood) are still owed. I read the commits and their
  spec (`docs/specs/OS-APPMIDI-C1.md` in that repository); I did not build or
  run that firmware.
  [Spec](../../track3r-os/docs/specs/OS-APPMIDI-C1.md),
  [header](../../track3r-os/module/sdk/o3module.h).
- ZERO-OS has a bounded MIDI parser and a sequencer input. The daemon
  does not implement the [TRACK3R LINK protocol](TRACK3R_LINK_PROTOCOL.md),
  send replies or replace the active patch in response to a snapshot.
  [MIDI backend](../src/midi/alsa_midi_backend.cpp),
  [daemon](../src/app/daemon_main.cpp).

- **Limits reported by the Tracker-side session (2026-12-08, pinned worktree
  `feat/OS-APPMIDI-C1` at `c9c80b11`; the branch is unmerged and may move):**
  SysEx frames of 255+ bytes arriving over USB are silently lost, so ZERO-OS
  now emits LINK frames of at most 192 payload bytes (`kTxPayloadBytes`);
  `midi_send` returning OK means queued, not delivered, so the app retries
  once after 3 s and ZERO-OS ignores a repeated restore; the blob is at most
  4096 bytes with the app's own version byte inside. I took these from that
  session and the SDK header; I did not measure them.

## Implement in this order

1. **Tracker host capability — now available in TRACK3R-OS `v1.4.2-b1`
   (ABI 1.14 + 1.15, see the update above).** What this step asked for:
   implement the needed slice
   of OS-APPMIDI in TRACK3R-OS and expose it with the next available ABI
   minor. Give the app bounded send and SysEx receive through the OS's
   MIDI path. Keep application traffic below sequencer traffic. Validate
   capability grants, lengths, ports, rates and partial transfers in host
   tests. Add a bounded, versioned project blob API scoped to the module
   stem, with read/write semantics independent of whether the module is
   installed when a project is reopened. Preserve the existing `APPM`
   rows and old projects. Use the Tracker's normal project save and dirty
   state rather than a separate SD write path.
2. **Implement the minimal endpoint in ZERO-OS.** Use the specified
   TRACK3R LINK SysEx framing for discovery, bounded snapshot read,
   snapshot restore and explicit acknowledgement or error. Define the
   version and payload ceiling from both endpoints' actual limits. Validate
   the whole snapshot before staging a new engine. Apply it at a render
   boundary and acknowledge after the swap. Prepare and retire engines
   off the audio thread. A missing engine, malformed transfer, timeout
   or disconnect leaves the current patch intact. Test duplicate and
   interrupted requests and retry without applying the same restore twice.
3. **Build the app in this repo.** *(Done 2026-12-08 as far as a host can: see
   [tracker/zero-link/README.md](../tracker/zero-link/README.md). The app name
   is `zero_link.tmod`, because the SDK id charset has no `-`. Not run on a
   Tracker.)* Keep the app source and manifest under
   `tracker/zero-link/`. Use the Tracker SDK's generator and packer to
   build and verify a Cortex-M4F `zero-link.tmod`. Use a small host fixture
   for the screen, Capture, Restore and reopen behavior. Keep the name
   `zero-link` stable because the project binds app data to its file stem.
   A production build uses the ABI that exposes both capabilities and
   displays a clear version requirement on earlier Tracker builds.
4. **Verify the two USB routes through Audioface.** Add Tracker → ZERO-OS
   and ZERO-OS → Tracker MIDI subscriptions for this request/reply link.
   Keep the existing ZERO-OS stereo capture → Tracker USB Return audio
   route. Replies are addressed TRACK3R LINK messages. Avoid MIDI Thru
   echoing the app's own traffic. Test Capture, project save, power cycle
   and Restore with two songs using different engines. Include testing
   an old song, a missing app, a disconnected Pi Zero, and a copied song
   on a compatible Pi Zero with an empty user preset library.

Deliver the verified module file for manual SD install, the compatible
Tracker ABI/build requirement and the matching ZERO-OS endpoint. Record
the host and hardware results separately in
[`DEVELOPMENT_STATUS.md`](DEVELOPMENT_STATUS.md).

## Smaller recall option using the current Tracker firmware

TRACK3R-OS already saves a MIDI instrument's **PROGRAM** in the project
and sends its Program Change before the first note after a project load.
If immediate recall matters more than storing the full patch with the
song, add an opt-in Program Change bank to ZERO-OS. Map a program to a
persisted ZERO-OS snapshot and save that program number in the song's
MIDI instrument. This provides recall from the current Tracker OS once
the ZERO-OS endpoint exists. The patch library then lives on the Pi Zero
and must accompany a copied song. [Tracker MIDI instrument field](../../track3r-os/model/include/o3os/model/instrument.h).
