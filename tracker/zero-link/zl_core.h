// SPDX-License-Identifier: MIT
//
// ZERO LINK core: the TRACK3R LINK wire protocol (v2), the project-blob format and the
// capture / restore / ping state machine, with NO dependency on the TRACK3R-OS SDK.
//
// This header is freestanding on purpose (no libc, no heap, no writable globals, no
// constructors: the .tmod packer refuses all of them) so the very same code is
//   * compiled into zero-link.tmod for the Tracker (Cortex-M4), and
//   * compiled on the host by tests/test_zero_link_core.cpp, where it is driven against
//     the ZERO-OS LinkDecoder / LinkEndpoint / LinkSession (the real peer).
//
// Wire format, kept in step with src/link/track3r_link.h of ZERO-OS:
//   F0 7D 'Z' 'L' <type> <seq> <payload...> F7      every byte after F0 is < 0x80
//   seq: bit 6 = last fragment, bits 0..5 = fragment index
// Constraints reported by the Tracker side (TRACK3R-OS ABI 1.14 / 1.15):
//   * SysEx frames of 255+ bytes are silently lost on USB-in: frames stay <= 199 bytes.
//   * midi_send takes whole messages only, <= 256 B per OS frame, 4096 B per second.
//   * the project blob is at most 4096 bytes and opaque to the OS.
#pragma once

#include <stdint.h>

namespace zl {

// ---- constants ------------------------------------------------------------------------

constexpr uint8_t kManufacturer = 0x7D;
constexpr uint8_t kProtocolVersion = 2;
constexpr uint32_t kTxPayload = 192;               // == zero::link::kTxPayloadBytes
constexpr uint32_t kFrameMax = kTxPayload + 7;     // F0 7D Z L type seq ... F7
constexpr uint32_t kRxFrameMax = 256 + 8;          // a decoder-sized frame (without F0/F7)
constexpr uint32_t kMsgMax = 1024;                 // largest reassembled message we handle
constexpr uint8_t kLastFlag = 0x40;
constexpr uint8_t kIndexMask = 0x3F;

constexpr uint32_t kBlobHeader = 12;
constexpr uint32_t kBlobMax = 4096;                // O3M_BLOB_MAX
static_assert(kBlobHeader + kMsgMax <= kBlobMax, "a snapshot always fits one project blob");

constexpr uint32_t kSysexStart = 1, kSysexCont = 2, kSysexEnd = 4, kSysexOverflow = 8;  // O3M_SYSEX_*
constexpr int32_t kSendOk = 0, kSendBusy = 1, kSendRange = 2, kSendLimit = 3;           // O3M_MIDI_*

constexpr uint32_t kReplyTimeoutMs = 3000;
constexpr uint32_t kSendGiveUpMs = 4000;
constexpr uint8_t kMaxAttempts = 2;                // the first try plus one automatic retry

enum Type : uint8_t { kHello = 0x01, kStateDump = 0x0A, kAck = 0x0C, kError = 0x7F };

// ---- tiny freestanding helpers --------------------------------------------------------

inline void copy(uint8_t* dst, const uint8_t* src, uint32_t n) {
  for (uint32_t i = 0; i < n; ++i) dst[i] = src[i];
}

inline uint32_t crc32(const uint8_t* p, uint32_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < n; ++i) {
    c ^= p[i];
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

// ---- framing --------------------------------------------------------------------------

// Builds one SysEx frame F0 .. F7 into `out` (capacity >= n + 7). Returns its size, or 0 when
// the payload is too long or holds a byte >= 0x80 (nothing is written then).
inline uint32_t encode_frame(uint8_t* out, uint8_t type, uint8_t seq, const uint8_t* payload, uint32_t n) {
  if (n > kTxPayload || (seq & 0x80u) != 0 || (type & 0x80u) != 0) return 0;
  for (uint32_t i = 0; i < n; ++i)
    if ((payload[i] & 0x80u) != 0) return 0;
  out[0] = 0xF0;
  out[1] = kManufacturer;
  out[2] = 'Z';
  out[3] = 'L';
  out[4] = type;
  out[5] = seq;
  copy(out + 6, payload, n);
  out[6 + n] = 0xF7;
  return n + 7;
}

// ---- receive: sysex_read chunks -> frames -> messages ---------------------------------

struct Rx {
  uint8_t frame[kRxFrameMax];  // the SysEx payload (F0 / F7 are not delivered) being gathered
  uint32_t flen;
  bool inframe;
  bool bad;                    // the frame being gathered is unusable
  uint8_t msg[kMsgMax];        // reassembly buffer; valid after rx_chunk() returned true
  uint32_t mlen;
  uint8_t mtype;
  uint8_t next;                // the fragment index a transfer in progress wants next
  bool pending;                // a multi-frame transfer is in progress
  uint32_t drops;              // frames / transfers discarded as malformed, out of order or oversized
};

inline void rx_reset(Rx* r) {
  r->flen = 0;
  r->inframe = false;
  r->bad = false;
  r->mlen = 0;
  r->next = 0;
  r->pending = false;
}

// Forgets a transfer in progress without counting it (a new whole message supersedes it).
inline void rx_abandon(Rx* r) {
  r->pending = false;
  r->mlen = 0;
  r->next = 0;
}

// Counts exactly one dropped frame / transfer and forgets any transfer in progress.
inline void rx_discard(Rx* r) {
  ++r->drops;
  rx_abandon(r);
}

// One complete frame (header + seq + payload, no F0 / F7). True when it completed a message
// (type in r->mtype, bytes in r->msg[0..r->mlen)).
inline bool rx_frame(Rx* r) {
  const uint8_t* f = r->frame;
  const uint32_t n = r->flen;
  if (n < 5 || f[0] != kManufacturer || f[1] != 'Z' || f[2] != 'L') return false;  // not ours: ignored, not an error
  for (uint32_t i = 3; i < n; ++i)
    if ((f[i] & 0x80u) != 0) {
      rx_discard(r);
      return false;
    }
  const uint8_t type = f[3];
  const uint8_t seq = f[4];
  const uint8_t index = seq & kIndexMask;
  const bool last = (seq & kLastFlag) != 0;
  const uint32_t plen = n - 5;
  if (last && index == 0) {  // a whole message in one frame; any stale transfer is abandoned
    rx_abandon(r);
    if (plen > kMsgMax) {
      rx_discard(r);
      return false;
    }
    copy(r->msg, f + 5, plen);
    r->mlen = plen;
    r->mtype = type;
    return true;
  }
  if (!r->pending) {
    if (index != 0 || last) return false;  // a middle or final fragment with nothing pending
    r->pending = true;
    r->mtype = type;
    r->mlen = 0;
    r->next = 1;
  } else if (index != r->next || type != r->mtype) {
    rx_discard(r);  // out of order, repeated or mixed: the whole transfer is dropped
    return false;
  }
  if (r->mlen + plen > kMsgMax) {
    rx_discard(r);
    return false;
  }
  copy(r->msg + r->mlen, f + 5, plen);
  r->mlen += plen;
  if (last) {
    r->pending = false;
    r->next = 0;
    return true;
  }
  r->next = static_cast<uint8_t>(index + 1);
  return false;
}

// Feeds one io.sysex_read chunk. Returns true when a whole LINK message is now in r->msg.
inline bool rx_chunk(Rx* r, const uint8_t* data, uint32_t n, uint32_t flags) {
  if ((flags & kSysexStart) != 0) {
    r->flen = 0;
    r->inframe = true;
    r->bad = false;
  }
  if (!r->inframe) return false;  // a continuation of something we never saw begin
  if (r->flen + n > kRxFrameMax) {
    r->bad = true;
  } else if (!r->bad) {
    copy(r->frame + r->flen, data, n);
    r->flen += n;
  }
  if ((flags & kSysexOverflow) != 0) r->bad = true;
  if ((flags & kSysexEnd) == 0) return false;
  r->inframe = false;
  if (r->bad) {
    // An oversized or overflowed frame may still have been ours: its header tells.
    if (r->flen >= 4 && r->frame[0] == kManufacturer && r->frame[1] == 'Z' && r->frame[2] == 'L') {
      rx_discard(r);
    }
    return false;
  }
  return rx_frame(r);
}

// ---- transmit: one message -> paced frames --------------------------------------------

typedef int32_t (*SendFn)(void* ctx, const uint8_t* bytes, uint32_t n);

struct Tx {
  uint8_t msg[kMsgMax];
  uint32_t len;
  uint32_t off;        // bytes of msg already taken by the OS
  uint8_t type;
  uint8_t index;
  bool active;
  uint8_t frame[kFrameMax];
  uint32_t flen;       // a frame built and refused (BUSY / LIMIT), to be offered again unchanged
};

enum PumpResult : uint8_t { kPumpIdle, kPumpSent, kPumpWait, kPumpFailed };

inline bool tx_start(Tx* t, uint8_t type, const uint8_t* payload, uint32_t n) {
  if (n > kMsgMax) return false;
  copy(t->msg, payload, n);
  t->len = n;
  t->off = 0;
  t->type = type;
  t->index = 0;
  t->flen = 0;
  t->active = true;
  return true;
}

// Rewinds a message that was fully sent, to send it again (the automatic retry).
inline void tx_rewind(Tx* t) {
  t->off = 0;
  t->index = 0;
  t->flen = 0;
  t->active = true;
}

// Offers at most one frame to the OS. The Tracker takes 256 B per OS frame, so a caller that
// pumps once per view_draw() never trips the cap; BUSY / LIMIT just mean "again next time".
inline PumpResult tx_pump(Tx* t, SendFn send, void* ctx) {
  if (!t->active) return kPumpIdle;
  if (t->flen == 0) {
    uint32_t take = t->len - t->off;
    if (take > kTxPayload) take = kTxPayload;
    const bool last = (t->off + take == t->len);
    if (t->index >= kIndexMask + 1u) return kPumpFailed;
    t->flen = encode_frame(t->frame, t->type, static_cast<uint8_t>(t->index | (last ? kLastFlag : 0)), t->msg + t->off, take);
    if (t->flen == 0) return kPumpFailed;
  }
  const int32_t rc = send(ctx, t->frame, t->flen);
  if (rc == kSendBusy || rc == kSendLimit) return kPumpWait;
  if (rc != kSendOk) return kPumpFailed;
  const uint32_t payload = t->flen - 7;
  t->off += payload;
  ++t->index;
  t->flen = 0;
  if (t->off >= t->len) t->active = false;  // an empty message is one frame: off == len == 0 after it
  return kPumpSent;
}

// ---- snapshot (ZERO-OS patch) and project blob ----------------------------------------

struct Summary {
  char engine[28];
  char patch[28];
  uint32_t params;
};

inline void summary_clear(Summary* s) {
  s->engine[0] = 0;
  s->patch[0] = 0;
  s->params = 0;
}

inline bool read_text(const uint8_t* b, uint32_t n, uint32_t* i, char* out, uint32_t cap) {
  if (*i >= n) return false;
  const uint32_t len = b[(*i)++];
  if (*i + len > n) return false;
  uint32_t k = 0;
  for (uint32_t j = 0; j < len; ++j) {
    const uint8_t c = b[*i + j];
    if (k + 1 < cap) out[k++] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?';
  }
  out[k] = 0;
  *i += len;
  return true;
}

// Validates a ZERO-OS snapshot as a StateDump payload (version 1: engine id, patch name, count,
// then count x (u16 id, u16 value) as 7-bit triplets) and fills the summary. The snapshot is
// opaque to this app beyond this check: it is stored and replayed byte for byte.
inline bool snap_parse(const uint8_t* b, uint32_t n, Summary* out) {
  if (n < 4) return false;
  for (uint32_t i = 0; i < n; ++i)
    if ((b[i] & 0x80u) != 0) return false;
  if (b[0] != 1) return false;
  uint32_t i = 1;
  summary_clear(out);
  if (!read_text(b, n, &i, out->engine, sizeof out->engine)) return false;
  if (!read_text(b, n, &i, out->patch, sizeof out->patch)) return false;
  if (out->engine[0] == 0 || i >= n) return false;
  const uint32_t count = b[i++];
  if (n - i != count * 6u) return false;
  out->params = count;
  return true;
}

// Blob: 'Z' 'L' 'B' <version=1> <u16 snapshot length LE> <u16 0> <u32 CRC-32 of the snapshot LE>
// followed by the snapshot bytes exactly as they travel in a StateDump.
inline uint32_t blob_pack(uint8_t* out, uint32_t cap, const uint8_t* snap, uint32_t n) {
  if (n == 0 || n > kMsgMax || cap < kBlobHeader + n) return 0;
  const uint32_t crc = crc32(snap, n);
  out[0] = 'Z';
  out[1] = 'L';
  out[2] = 'B';
  out[3] = 1;
  out[4] = static_cast<uint8_t>(n & 0xFF);
  out[5] = static_cast<uint8_t>(n >> 8);
  out[6] = 0;
  out[7] = 0;
  for (int k = 0; k < 4; ++k) out[8 + k] = static_cast<uint8_t>(crc >> (8 * k));
  copy(out + kBlobHeader, snap, n);
  return kBlobHeader + n;
}

enum BlobStatus : uint8_t { kBlobOk, kBlobEmpty, kBlobUnknown, kBlobCorrupt };

inline BlobStatus blob_unpack(const uint8_t* b, uint32_t n, uint32_t* snap_off, uint32_t* snap_len, Summary* sum) {
  if (n == 0) return kBlobEmpty;
  if (n < kBlobHeader || b[0] != 'Z' || b[1] != 'L' || b[2] != 'B' || b[3] != 1) return kBlobUnknown;
  const uint32_t len = static_cast<uint32_t>(b[4]) | (static_cast<uint32_t>(b[5]) << 8);
  if (len == 0 || len > kMsgMax || kBlobHeader + len != n) return kBlobCorrupt;
  uint32_t crc = 0;
  for (int k = 0; k < 4; ++k) crc |= static_cast<uint32_t>(b[8 + k]) << (8 * k);
  if (crc32(b + kBlobHeader, len) != crc) return kBlobCorrupt;
  if (!snap_parse(b + kBlobHeader, len, sum)) return kBlobCorrupt;
  *snap_off = kBlobHeader;
  *snap_len = len;
  return kBlobOk;
}

// ---- session: ping / capture / restore ------------------------------------------------

enum Op : uint8_t { kOpNone, kOpPing, kOpCapture, kOpRestore };
enum Phase : uint8_t { kIdle, kSending, kWaiting };
enum Result : uint8_t {
  kResNone,
  kResOk,
  kResTimeout,       // nothing answered, twice
  kResDeviceError,   // ZERO-OS answered with an Error frame (code in Session::error_code)
  kResBadReply,      // an answer that does not parse
  kResNoBlob,        // restore with nothing captured yet
  kResBlobBad,       // the stored blob is not ours or fails its CRC
  kResBlobWrite,     // the project refused the blob
  kResSendFailed,    // the OS refused the frames (RANGE) or kept them BUSY too long
  kResNoIo,          // this OS lends no midi_send / blob table (capability not granted)
};

// What the app gives the core. Every function may be null if the OS did not lend it.
struct Env {
  void* ctx;
  int32_t (*send)(void* ctx, const uint8_t* bytes, uint32_t n);            // io.midi_send on the chosen port
  uint32_t (*blob_read)(void* ctx, uint8_t* out, uint32_t cap);            // io.blob_read
  int32_t (*blob_write)(void* ctx, const uint8_t* buf, uint32_t n);        // io.blob_write, 0 = O3M_BLOB_OK
};

struct Session {
  Rx rx;
  Tx tx;
  uint8_t scratch[kBlobMax];   // blob staging (read for restore, built for capture)
  Op op;
  Phase phase;
  Result result;
  uint8_t attempts;
  uint8_t error_code;          // the device's ErrorCode when result == kResDeviceError
  uint32_t deadline;           // reply deadline (phase kWaiting) or send give-up (kSending), in ms
  uint32_t completed;          // operations that finished kResOk since enter
  // what the project blob holds
  BlobStatus blob;
  Summary stored;
  uint32_t stored_bytes;
  // what the last Hello told
  bool peer_known;
  uint8_t peer_version;
  char peer_id[24];
};

inline void sess_reset_runtime(Session* s) {
  rx_reset(&s->rx);
  s->tx.active = false;
  s->tx.flen = 0;
  s->op = kOpNone;
  s->phase = kIdle;
}

inline void sess_refresh_blob(Session* s, Env* env) {
  summary_clear(&s->stored);
  s->stored_bytes = 0;
  s->blob = kBlobEmpty;
  if (env->blob_read == nullptr) return;
  const uint32_t n = env->blob_read(env->ctx, s->scratch, kBlobMax);
  uint32_t off = 0, len = 0;
  s->blob = blob_unpack(s->scratch, n, &off, &len, &s->stored);
  if (s->blob == kBlobOk) s->stored_bytes = len;
  else summary_clear(&s->stored);
}

inline void sess_enter(Session* s, Env* env) {
  sess_reset_runtime(s);
  s->result = kResNone;
  s->error_code = 0;
  s->deadline = 0;
  s->attempts = 0;
  s->completed = 0;
  s->peer_known = false;
  s->peer_version = 0;
  s->peer_id[0] = 0;
  s->rx.drops = 0;
  sess_refresh_blob(s, env);
}

inline void sess_finish(Session* s, Result r) {
  s->result = r;
  s->phase = kIdle;
  s->tx.active = false;
  s->tx.flen = 0;
  if (r == kResOk) ++s->completed;
  s->op = kOpNone;
}

inline bool time_reached(uint32_t now, uint32_t deadline) { return static_cast<int32_t>(now - deadline) >= 0; }

inline void sess_begin_send(Session* s, uint32_t now) {
  s->phase = kSending;
  s->deadline = now + kSendGiveUpMs;
}

inline void sess_start(Session* s, Env* env, Op op, uint32_t now) {
  if (s->op != kOpNone) return;  // one operation at a time
  if (env->send == nullptr) {
    s->result = kResNoIo;
    return;
  }
  rx_reset(&s->rx);  // never mistake a late answer to the previous operation for this one
  s->error_code = 0;
  s->attempts = 1;
  if (op == kOpPing) {
    const uint8_t hello[7] = {kProtocolVersion, 5, 'T', 'R', 'K', '3', 'R'};
    tx_start(&s->tx, kHello, hello, sizeof hello);
  } else if (op == kOpCapture) {
    if (env->blob_write == nullptr) {
      s->result = kResNoIo;
      return;
    }
    tx_start(&s->tx, kStateDump, nullptr, 0);  // an empty StateDump is a read request
  } else if (op == kOpRestore) {
    sess_refresh_blob(s, env);
    if (s->blob == kBlobEmpty) {
      s->result = kResNoBlob;
      return;
    }
    if (s->blob != kBlobOk) {
      s->result = kResBlobBad;
      return;
    }
    Summary tmp;
    uint32_t off = 0, len = 0;
    blob_unpack(s->scratch, kBlobHeader + s->stored_bytes, &off, &len, &tmp);
    tx_start(&s->tx, kStateDump, s->scratch + off, len);
  } else {
    return;
  }
  s->op = op;
  s->result = kResNone;
  sess_begin_send(s, now);
}

inline void sess_abort(Session* s) {
  if (s->op != kOpNone) sess_finish(s, kResNone);
}

// A whole message arrived from the peer.
inline void sess_message(Session* s, Env* env) {
  const uint8_t type = s->rx.mtype;
  const uint8_t* p = s->rx.msg;
  const uint32_t n = s->rx.mlen;
  if (s->op == kOpNone || s->phase != kWaiting) return;  // unsolicited or too early: ignored
  if (type == kError) {
    s->error_code = n > 0 ? p[0] : 0;
    sess_finish(s, kResDeviceError);
    return;
  }
  if (s->op == kOpPing && type == kHello) {
    if (n < 2 || p[1] + 2u > n) return sess_finish(s, kResBadReply);
    s->peer_version = p[0];
    uint32_t i = 1;
    read_text(p, n, &i, s->peer_id, sizeof s->peer_id);
    s->peer_known = true;
    return sess_finish(s, p[0] == kProtocolVersion ? kResOk : kResBadReply);
  }
  if (s->op == kOpCapture && type == kStateDump) {
    Summary sum;
    if (n == 0 || !snap_parse(p, n, &sum)) return sess_finish(s, kResBadReply);
    const uint32_t total = blob_pack(s->scratch, kBlobMax, p, n);
    if (total == 0) return sess_finish(s, kResBadReply);
    if (env->blob_write(env->ctx, s->scratch, total) != 0) return sess_finish(s, kResBlobWrite);
    s->stored = sum;
    s->stored_bytes = n;
    s->blob = kBlobOk;
    return sess_finish(s, kResOk);
  }
  if (s->op == kOpRestore && type == kAck) {
    if (n >= 1 && p[0] == kStateDump) return sess_finish(s, kResOk);
    return;  // an Ack for something else: keep waiting
  }
  // Anything else while waiting is ignored: the deadline decides.
}

inline void sess_chunk(Session* s, Env* env, const uint8_t* data, uint32_t n, uint32_t flags) {
  if (rx_chunk(&s->rx, data, n, flags)) sess_message(s, env);
}

// Once per view_draw(): paces the outgoing frames and watches the deadlines.
inline void sess_tick(Session* s, Env* env, uint32_t now) {
  if (s->op == kOpNone) return;
  if (s->phase == kSending) {
    const PumpResult r = tx_pump(&s->tx, env->send, env->ctx);
    if (r == kPumpFailed) return sess_finish(s, kResSendFailed);
    if (!s->tx.active) {
      s->phase = kWaiting;
      s->deadline = now + kReplyTimeoutMs;
    } else if (r == kPumpSent) {
      s->deadline = now + kSendGiveUpMs;  // progress: the give-up clock restarts
    } else if (time_reached(now, s->deadline)) {
      return sess_finish(s, kResSendFailed);
    }
    return;
  }
  if (s->phase == kWaiting && time_reached(now, s->deadline)) {
    if (s->attempts < kMaxAttempts) {
      ++s->attempts;
      tx_rewind(&s->tx);
      sess_begin_send(s, now);
    } else {
      sess_finish(s, kResTimeout);
    }
  }
}

}  // namespace zl
