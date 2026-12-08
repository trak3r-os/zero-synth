# ZERO LINK live synth editor for TRACK3R-OS

Extend the `zero-link.tmod` described in the song handoff. One app should
discover the engines running on the original Raspberry Pi Zero, browse
their presets, and edit the active patch while the Tracker plays. Add a
new engine on ZERO-OS and the same module binary should discover it and
build its controls from its parameter descriptors.

[Song Capture and Restore handoff](TRACK3R_TMOD_HANDOFF.md)

## What the musician does

1. Open **ZERO LINK**. The app connects and shows the engine and patch
   currently sounding. Browsing the engine and preset lists leaves the
   patch sounding until the musician confirms a selection.
2. Select an engine or factory or user preset. Once ZERO-OS confirms the
   change, the app shows the new patch and fetches its controls.
3. Scroll through the parameters and turn the Tracker encoder to edit.
   Show real units such as Hz or ms, integer steps, named choices and
   on/off states from the Pi's descriptors. Show an edit as pending until
   ZERO-OS reports the applied value.
4. Reflect changes made with the Pi's own panel or mapped MIDI CCs.
   After an unplug, timeout or reboot, show connection status, disable
   writes and fetch current state on reconnect. Discard unsent edits
   from the previous connection.
5. To save a sound with the song, choose **Capture** and save the project.
   **Restore** applies the stored snapshot and refreshes the editor. Live
   edits alone leave the song's saved snapshot untouched.

## Current starting point

- ZERO-OS already has duplex ALSA MIDI and a minimal LINK endpoint for
  `HELLO`, snapshot read/restore, `ACK` and `ERROR`. The catalog,
  selective reads and live writes described below are still pending.
  The earlier song handoff predates the daemon endpoint.
  [Protocol](TRACK3R_LINK_PROTOCOL.md),
  [LINK implementation](../src/link/track3r_link.cpp),
  [daemon](../src/app/daemon_main.cpp).
- Fix the framing before extending the protocol. A local probe encoded a
  single-frame `HELLO` with seq `0x80`. It yielded one message in
  `LinkDecoder` directly and zero through the production `MidiParser`
  into that decoder. SysEx data bytes are seven bits. Move the final
  marker to bit 6 and reserve bits 0–5 for the fragment index, or define
  a separate seven-bit flags byte. Version the corrected wire format,
  validate every frame byte and document transport limits on both ends.
  [LINK header](../src/link/track3r_link.h),
  [MIDI parser](../src/midi/midi_parser.cpp),
  [MIDI Association message format](https://midi.org/summary-of-midi-1-0-messages).
- The inspected TRACK3R-OS SDK declares ABI 1.13. Its app MIDI input
  skips SysEx and the loader rejects the reserved `O3M_CAP_MIDI_OUT`.
  Implement the OS-APPMIDI slice for bounded SysEx receive and send on
  the selected USB MIDI port. Use the existing host MIDI scheduler,
  check capability grants and expose backpressure. Prove the editor in
  a host simulator while the Tracker ABI work proceeds. Project blob
  support can land independently with Capture and Restore.
  [SDK header](../../track3r-os/module/sdk/o3module.h),
  [loader](../../track3r-os/module/src/image.cpp),
  [app host API plan](../../track3r-os/docs/adr/0014-app-host-api-v2.md).
- The Pi 5 Audioface in `~/Code/rpi-audio` hosts both USB devices. Use
  its MIDI routes in both directions. Keep the 44.1 kHz stereo path
  from ZERO-OS to the Tracker USB Return active during testing. The
  app should consume only matching LINK traffic from the chosen port.
  Check for MIDI Thru loops when enabling the reply route.
  [Audioface MIDI routing](../../rpi-audio/docs/MIDI.md).

## Extend TRACK3R LINK

Use the command IDs already reserved in the protocol document. Define
request and response schemas, byte bounds and fixtures before shipping.

| Command | Editor use |
|---|---|
| `HELLO` / `CAPABILITIES` (`0x01` / `0x02`) | Negotiate version, device and session identity, supported operations and transfer limits. |
| `ENGINE_LIST` (`0x03`) | Return pages of engine IDs, names and versions available at the device's active sample rate. Include a catalog revision. |
| `ENGINE_SELECT` (`0x04`) | Select a stable engine ID and report the active engine and patch after application. Define selection to load engine defaults. |
| `PRESET_LIST` / `PRESET_SELECT` (`0x05` / `0x06`) | Page a selected engine's factory and user bank. Select by engine ID and opaque stable preset ID. Allow a preset choice to apply its engine and patch together. |
| `PARAM_DESCRIPTOR` (`0x07`) | Page a selected engine's parameter IDs, labels, types, real ranges and defaults, units and enum labels. Add optional metadata only when ZERO-OS can supply it. |
| `PARAM_SET` / `PARAM_GET` (`0x08` / `0x09`) | Set a parameter by ID and return the actual applied value. Read individual values or visible pages. Include current patch identity and state revision, including when a read returns `unchanged`. |
| `STATE_DUMP` / `ACK` / `ERROR` (`0x0A` / `0x0C` / `0x7F`) | Keep snapshot read/restore usable by Capture and Restore. Correlate success, busy and errors with the originating request. |

- Populate catalogs from the engine registry and preset store. Resolve a
  preset ID only within the requested engine's bank. Page ordering may
  change, so use IDs for selection and cursors scoped to a revision. Use
  bounded records with a documented string encoding and maximum length.
  Display unknown descriptor types as read-only rows and continue browsing.
  [Engine registry](../src/core/engine_registry.h),
  [parameter descriptors](../src/core/parameter.h).
- Use the full 32-bit `ParameterId` for live messages, encoded as five
  seven-bit bytes with unused high bits zero. Preserve snapshot v1
  decoding. The v1 field holds a 16-bit ID, so reject an unrepresentable
  v1 capture explicitly or write a versioned wider snapshot. Use the
  existing normalized value range of `0..16384` over the wire. Share the
  engine's parameter conversion and return canonical values after steps,
  enum selection, toggle quantization or linked parameter changes.
- Give each request an ID independent of the fragment index and echo it
  in responses. Bind it to the negotiated session and port. Include an
  active patch generation that changes on engine select, preset select
  and restore. Check the target engine and expected generation again at
  application time. A stale write should trigger a refresh. Track value
  revisions within the generation and ignore outdated replies. A
  retried write is applied once. If it is pending, report pending or
  wait, then return the same committed result on a later retry. The
  current restore path ACKs a duplicate while the first apply is
  pending, so fix that path with the same rule.
- Use a bounded receive state machine with timeouts and validate
  fragment order, lengths and page progress. Start with one in-flight
  request per app session. Coalesce encoder movement and use low-rate
  revision checks for changes from the panel or external MIDI, fetching
  only visible values when they change. Meter drops and give note and
  transport traffic priority. Add push updates only if measurements
  justify them.

## Implementation order

1. **Fix and test the wire.** Pass real encoded bytes through MIDI parsing
   and LINK reassembly in both directions. Cover single and fragmented
   transfers, interleaved clock, timeout and retries. Keep the saved
   snapshot schema version independent of the wire version.
2. **Ship a read-only browser.** The current daemon passes
   `engine.get()` to LINK on the polling side while swapping on the
   audio side. Replace that access with bounded, preallocated state
   publication from the audio owner to the control thread. Use the
   published values for LINK reads and apply the same ownership to the
   panel. Implement connection, capabilities, engine and preset pages,
   descriptors and current values in the daemon and a simulator-backed
   `tracker/zero-link/` app. Show errors, empty banks and offline state.
   Use the same app to discover a newly registered test engine.
3. **Enable writes and synchronization.** Route LINK and panel edits to
   the audio owner through preallocated bounded command slots. Publish
   committed values from both sources and from mapped MIDI CCs. Prepare
   engines and presets off-thread, swap at a render boundary and retire
   old engines off-thread. Keep allocation, system calls and MIDI replies
   off the audio thread. Handle full queues with explicit backpressure
   while preserving note processing.
4. **Package the app and join song recall.** Keep the `zero-link` stem
   and build a verified Cortex-M4F `zero-link.tmod` for manual copy to
   `/modules/apps/zero-link.tmod`. Record the minimum Tracker firmware
   ABI. Integrate Capture and Restore when the project storage API is
   available. After a successful restore, invalidate cached pages for
   the old patch, fetch current values and update the screen.

## Acceptance checks

- On the host, use one module binary to discover a later-added engine
  with more than 32 parameters, a parameter ID above `65535` and all
  four descriptor types. Check a multi-page bank, a missing or removed
  preset and a patch replaced while a value reply is in flight.
- Change a value on the Tracker and observe the applied result. Change
  it from the Pi panel or a mapped CC and observe it on the Tracker.
  Drop or delay a reply, retry a pending write and unplug during an edit.
  Verify that a stale request cannot edit the newly selected patch.
- On the real Tracker and original Pi Zero, run both MIDI directions via
  Audioface while a song plays and synth audio returns at 44.1 kHz.
  Browse and edit during playback and check missed notes, xruns, LINK
  drops and edit-to-confirmation latency. Where Capture and Restore are
  available, save two songs with different patches, reboot and restore
  each one. Record exact builds, commands and host versus hardware
  results. [Development status](DEVELOPMENT_STATUS.md).
