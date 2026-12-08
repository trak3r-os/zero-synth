# ZERO LINK — the TRACK3R-OS app (`zero_link.tmod`)

An app for the Polyend Tracker running TRACK3R-OS. It stores the engine and patch that ZERO-OS is
sounding **in the song** and sends them back later, over the TRACK3R LINK SysEx protocol
([wire format](../../docs/TRACK3R_LINK_PROTOCOL.md)).

> **Status: built, host-tested, and run once on a Tracker unit against hand-sent replies.** It builds
> into a `.tmod` that passes the SDK's own `verify`; its real source runs on the host against the real
> ZERO-OS LINK endpoint; the Tracker-side session loaded it on a unit (image `v1.4.2-b1` `cff0316d`,
> ABI 1.15) and drove PING / CAPTURE / RESTORE with frames sent from a PC. It has **never talked to a
> real ZERO-OS endpoint on a Tracker** (see [What is still unproven](#what-is-still-unproven-end-to-end)).

## Using it

Copy `build/zero_link.tmod` to `/modules/apps/` on the Tracker's SD card, open **MODULES**, launch
**ZERO LINK**. The first launch asks for confirmation (the app sends MIDI/SysEx and saves data in
the song).

| Key | Action |
| --- | --- |
| F1 CAPTURE | Ask ZERO-OS for the sounding patch; keep it in the song (project blob). Save the song as usual. |
| F2 RESTORE | Send the stored patch to ZERO-OS; "DONE" appears when ZERO-OS acknowledges it applied the patch. |
| F3 PING | HELLO exchange: shows the peer's device id. |
| F4 PORT | USB → DIN → BOTH (USB is the default; the Pi Zero is a USB peer of the Tracker). |
| F5 ABORT | Give up the operation in flight. |

The page shows the stored engine, patch name and parameter count, the operation in progress and its
result. A lost request is retried once after 3 s; after the second silence it says `NO ANSWER`.
Restore only happens on request: an app runs only while its page is open, so there is no automatic
restore on song load.

The file is `zero_link.tmod` (not `zero-link`): the SDK module id allows `[a-z][a-z0-9_]*`, and the
song binds the saved blob to the file stem, so **do not rename the file** after capturing.

## Files

| File | Role |
| --- | --- |
| `zl_core.h` | Freestanding core: frame codec, sysex-chunk reassembly, paced transmit, snapshot check, blob format, capture/restore/ping state machine. No SDK, libc, heap or globals. |
| `zero_link.cpp` | Glue to the SDK: draw, key row, io table. `static_assert`s pin the SDK constants the core mirrors. |
| `module.json` | Manifest (kind app, capabilities `midi_out` + `project_blob`, 6.7 KB state, no parameters). |
| `build.sh` | `o3m_gen.py gen` → `o3m_pack.py build` → `o3m_gen.py verify` → `o3m_pack.py info`. |

## Contract and limits it is built around

From the Tracker side (TRACK3R-OS ABI 1.14 / 1.15, as reported by the Tracker-side session and read
in the SDK header; not measured here):

- `midi_send`: whole messages, ≤512 B per call, 256 B per OS frame, 4096 B per second. `OK` means
  *queued*, not delivered. The app offers one frame per `view_draw` and treats BUSY/LIMIT as "again
  next frame"; it gives up after 4 s.
- SysEx **into** the Tracker over USB: frames of 255+ bytes are silently lost. Everything this
  project emits stays ≤199 bytes per frame (payload ≤192): `zero::link::kTxPayloadBytes` in ZERO-OS,
  `zl::kTxPayload` here; a test pins both.
- `sysex_read` chunks (≤256 B, START/CONT/END/OVERFLOW) are reassembled into frames, and frames
  into messages (≤1024 B; a ZERO-OS snapshot is at most 1019 B).
- Project blob ≤4096 B, one per app file stem, opaque to the OS.

Blob layout (`zl_core.h`): `'Z' 'L' 'B' <version 1> <u16 length LE> <u16 0> <u32 CRC-32 LE>` then the
snapshot bytes exactly as they travel in a StateDump. A blob that is not ours, fails its CRC or
fails the snapshot check is never sent and is reported.

## Build

Needs a TRACK3R-OS checkout with the SDK, and its Cortex-M4F toolchain:

```sh
export ZL_SDK_TREE=/path/to/track3r-os      # module/sdk/o3module.h at ABI 1.15
export ZL_CXX=/path/to/arm-none-eabi-g++    # 15.3.rel1 was used
tracker/zero-link/build.sh                  # → tracker/zero-link/build/zero_link.tmod
```

Built against branch `feat/OS-APPMIDI-C1` at commit `c9c80b11`, **unmerged** when this was written;
the branch and its `v1.4.2-b1` tag may move, so pin the commit you build against. The build ran
here (5.3 KB file, ABI 1.15, capabilities `0xA0`, `verify` passed). An earlier Tracker firmware
(ABI < 1.15) cannot load it.

## Tests (host)

```sh
cmake -S . -B build -DZERO_O3M_SDK_DIR=$ZL_SDK_TREE && cmake --build build
ctest --test-dir build -R zero_link
```

- `ZeroLinkCore` (13 cases, no SDK needed): the core against the real `LinkDecoder` / `LinkEndpoint`
  with a fake `midi_send` / `sysex_read` / blob store: worst-case snapshot, tiny chunk boundaries,
  BUSY/LIMIT/RANGE, a lost frame, silence, device error, corrupted blob, noise from other SysEx.
- `ZeroLinkApp` (5 cases, needs the SDK header): the real `zero_link.cpp` driven through `o3m_entry`
  (init, enter, input, view_draw, keys) with a fake host: capture, restore, reopen, port cycling,
  timeout, ungranted capabilities.

These are simulations written by the same author as the app. They cannot show Tracker timing (the
SDK allows an app 4 ms per call; the CRC and copies here are small but **unmeasured on the unit**),
real SysEx delivery over USB, or the first-launch confirm.

## What is still unproven end to end

1. **Live LINK in the daemon is on** (the unit no longer passes `--no-link`) after the engine-swap and
   threading fixes in [DEVELOPMENT_STATUS](../../docs/DEVELOPMENT_STATUS.md). `zero-link-probe` drives
   the daemon with this app's own `zl_core.h` over ALSA sequencer SysEx; that is the Pi side of the
   wire, not a Tracker.
2. **Physical test, owed:** Tracker ↔ Pi Zero in the `standalone` profile (and Audioface), capture →
   save → power-cycle → restore with two songs on different engines, an old song, the app missing,
   the Pi unplugged. The Tracker-side session checked the app on a unit with a PC playing ZERO-OS
   (hand-sent frames): PING, CAPTURE (single and multi-frame replies, 127 parameters), RESTORE and the
   first-launch confirm; it found no problem and has no per-call `input()` timing.
3. **Stale frames.** If nothing reads the Tracker's USB MIDI port, the unit holds the app's frames and
   delivers them when a reader appears (19 old CAPTURE requests were seen). A stale RESTORE would be
   applied late: ZERO-OS applies any valid restore it receives.
4. **Parameter count ≤ 127.** The snapshot count is one 7-bit byte; ZERO-OS refuses to send a patch
   with more parameters (no built-in engine has).
