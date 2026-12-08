# TRACK3R LINK protocol

Bidirectional control protocol between ZERO-OS and TRACK3R-OS over MIDI
SysEx. **Wire format version 2.** Status: minimal slice implemented in
ZERO-OS (`src/link/track3r_link.*`, suite `Track3rLink`): HELLO discovery,
bounded STATE_DUMP snapshot read, STATE_DUMP restore with deferred ACK
after the render-boundary apply, ERROR. The Tracker-side app and the
OS-APPMIDI host capabilities are still pending (see
`docs/TRACK3R_TMOD_HANDOFF.md`).

## Framing (wire format v2)

- Standard MIDI 1.0 SysEx: `F0 <manufacturer-id> <payload…> F7`.
- Manufacturer ID: use the **non-commercial/experimental ID `0x7D`**
  (development use) — we do not appropriate any registered manufacturer ID.
- **Every byte between `F0` and `F7` is 7-bit (< 0x80)** — MIDI SysEx data
  bytes carry no high bit, and the MIDI parser drops any byte >= 0x80.
  Multi-byte values are split little-endian, 7 bits per byte (u16 = 3
  bytes).
- Frame payload layout: `0x7D 'Z' 'L' <msg-type:1> <seq:1> <payload…>`.
- The **seq byte packs the fragment state**: bit 6 (`0x40`) is the
  last-fragment flag, bits 0–5 are the fragment index (0..63), bit 7 is
  reserved and must be 0. The **last frame of every transfer — including a
  single-frame message — has bit 6 set**; a frame with index 0 and bit 6
  always means "complete single-frame message". Wire v1 used bit 7 as the
  flag, which the MIDI parser stripped; v1 frames are rejected (bit 7 set
  = invalid frame).
- Transport limits: a decoder accepts up to 256 payload bytes per frame, but
  **this side emits at most 192** (`kTxPayloadBytes`): TRACK3R-OS silently drops
  SysEx frames of 255+ bytes arriving on USB (reported by the Tracker-side
  session, not measured here), so every frame stays under 200 bytes on the
  wire. Max 64 frames per
  transfer (fragment index is 6 bits), max 4096 payload bytes per
  reassembled message. The decoder validates every frame byte, drops any
  frame with bit 7 set, and enforces fragment order (a continuation or
  final fragment whose index is not the expected next one aborts the whole
  transfer). The snapshot schema version (currently 1) is independent of
  the wire format version.

## Snapshot payload (STATE_DUMP, version 1)

```
u8 version (=1)
u8 engineIdLen, engineId bytes (ASCII, masked to 7 bits)
u8 nameLen, patch name bytes
u8 paramCount
per param: u16 parameter id (3x7-bit LE), u16 value 0..16384 = normalized 0..1 (3x7-bit LE)
```

## Message layout

```
0x7D 'Z' 'L' <msg-type:1> <seq:1> <payload…>   (all bytes 7-bit)
seq: bit6 = last-fragment flag, bits 0–5 = fragment index
```

## Message types

| Type | Name | Direction | Purpose |
|---|---|---|---|
| 0x01 | HELLO / discovery | both | protocol version, device id |
| 0x02 | CAPABILITIES | device→host | engine list, max voices, rates |
| 0x03 | ENGINE_LIST | device→host | id/name/version per engine |
| 0x04 | ENGINE_SELECT | both | set/get active engine |
| 0x05 | PRESET_LIST | device→host | preset names/ids |
| 0x06 | PRESET_SELECT | both | program change mapping |
| 0x07 | PARAM_DESCRIPTOR | device→host | id, name, min, max, unit, enum |
| 0x08 | PARAM_SET | both | engine, id, normalized value |
| 0x09 | PARAM_GET | host→device | request current value |
| 0x0A | STATE_DUMP / RESTORE | both | full snapshot (fragmented); empty payload = read current |
| 0x0B | STATS | device→host | CPU %, xruns, clipping |
| 0x0C | ACK | both | explicit acknowledgement; payload = acked msg type |
| 0x7F | ERROR | both | code + message |

Error codes: 0x01 invalid message, 0x02 version mismatch, 0x03 invalid
snapshot, 0x04 unknown engine, 0x05 busy (restore pending), 0x06 internal.

## Rules

- SysEx processing never blocks the audio thread: ZERO-OS handles it on the
  MIDI control thread; staged restores are applied at render boundaries and
  ACKed after the swap. Swapped-out engines are retired off the audio thread.
- All messages validated: length, type, range checks, 7-bit frame bytes and
  fragment order; invalid → ERROR 0x01 or the transfer is dropped at the
  framing layer.
- Version negotiation on HELLO (wire v2); mismatch → ERROR 0x02 and
  fallback to MIDI CC map only.
- A restore is validated whole before staging; a missing engine, malformed
  transfer or timeout leaves the current patch intact. A retried identical
  restore (same payload) is ACKed without applying twice **only for 4 s after
  it was applied** (the Tracker app retries a lost ACK after 3 s). The same
  patch sent later is a new request and is applied again: the player may have
  moved a knob in between.
- Tests: serialization round-trip, fragmentation/reassembly, truncated/
  invalid/oversized/unknown-type messages, out-of-order fragments,
  restore validation, duplicate and interrupted requests, and the full
  MidiParser → LinkDecoder byte path (single-frame and fragmented, with
  interleaved clock) in both directions (suite `Track3rLink`, 18 cases).
