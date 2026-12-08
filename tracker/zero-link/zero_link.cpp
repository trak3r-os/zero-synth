// SPDX-License-Identifier: MIT
//
// ZERO LINK (TRACK3R-OS app, capabilities midi_out + project_blob).
//
// F1 CAPTURE  asks ZERO-OS for the patch it is sounding and keeps it in the song (project blob).
// F2 RESTORE  sends the stored patch back to ZERO-OS; the answer is its ACK (applied at a render boundary).
// F3 PING     HELLO / HELLO: shows the peer's device id and protocol version.
// F4 PORT     USB -> DIN -> BOTH. USB is the Pi Zero plugged into the Tracker as a USB device peer.
// F5 ABORT    gives up the operation in flight.
//
// All protocol and state-machine logic lives in zl_core.h (freestanding, host-tested against the
// ZERO-OS LinkDecoder / LinkEndpoint). This file is only the glue to the SDK: draw, keys, io table.
#include <o3module.h>

#include "zero_link_gen.h"

#include "zl_core.h"

// The core mirrors a few SDK constants so it can be built and tested without the SDK; pin them.
static_assert(zl::kSysexStart == O3M_SYSEX_START && zl::kSysexCont == O3M_SYSEX_CONT && zl::kSysexEnd == O3M_SYSEX_END &&
                  zl::kSysexOverflow == O3M_SYSEX_OVERFLOW,
              "SysEx chunk flags drifted from the SDK");
static_assert(zl::kSendOk == O3M_MIDI_OK && zl::kSendBusy == O3M_MIDI_BUSY && zl::kSendRange == O3M_MIDI_RANGE &&
                  zl::kSendLimit == O3M_MIDI_LIMIT,
              "midi_send codes drifted from the SDK");
static_assert(zl::kBlobMax == O3M_BLOB_MAX, "blob size drifted from the SDK");
static_assert(zl::kFrameMax <= 250 && zl::kFrameMax <= O3M_MIDI_SEND_MAX, "a frame must stay under the Tracker's USB-in SysEx limit");

namespace {

struct State {
  const o3m_io_api* io;
  uint32_t port;       // O3M_MIDI_PORT_*
  uint32_t ticks;      // view_draw() count, the clock when io.now_ms is missing
  zl::Env env;
  zl::Session sess;
};
static_assert(sizeof(State) <= ZERO_LINK_STATE_BYTES, "module.json: state_bytes is too small for State");

// ---- io glue (the core only sees these three functions) --------------------------------------

int32_t env_send(void* ctx, const uint8_t* bytes, uint32_t n) {
  State* s = static_cast<State*>(ctx);
  return s->io->midi_send(s->port, bytes, n);
}
uint32_t env_blob_read(void* ctx, uint8_t* out, uint32_t cap) { return static_cast<State*>(ctx)->io->blob_read(out, cap); }
int32_t env_blob_write(void* ctx, const uint8_t* buf, uint32_t n) { return static_cast<State*>(ctx)->io->blob_write(buf, n); }

uint32_t clock_ms(const State* s) {
  return s->io != nullptr && s->io->now_ms != nullptr ? s->io->now_ms() : s->ticks * 33u;
}

// ---- module entry points ---------------------------------------------------------------------

int init(void* raw, const o3m_host* host) {
  State* s = static_cast<State*>(raw);
  s->io = O3M_HOST_HAS(host, io) ? host->io : nullptr;
  s->port = O3M_MIDI_PORT_USB;
  s->env.ctx = s;
  // io members are NULL when the OS did not grant their capability: enter() maps that to a null Env function.
  return host->draw != nullptr && s->io != nullptr ? 0 : 1;
}

void enter(void* raw) {
  State* s = static_cast<State*>(raw);
  s->env.send = s->io->midi_send != nullptr ? env_send : nullptr;
  s->env.blob_read = s->io->blob_read != nullptr ? env_blob_read : nullptr;
  s->env.blob_write = s->io->blob_write != nullptr ? env_blob_write : nullptr;
  zl::sess_enter(&s->sess, &s->env);
}

void input(void* raw, const o3m_ui_event* ev) {
  State* s = static_cast<State*>(raw);
  if (ev->kind != O3M_EV_BUTTON || ev->value == 0) return;
  const uint32_t now = clock_ms(s);
  switch (ev->id) {
    case O3M_BTN_F1: zl::sess_start(&s->sess, &s->env, zl::kOpCapture, now); break;
    case O3M_BTN_F2: zl::sess_start(&s->sess, &s->env, zl::kOpRestore, now); break;
    case O3M_BTN_F3: zl::sess_start(&s->sess, &s->env, zl::kOpPing, now); break;
    case O3M_BTN_F4:
      if (s->sess.op == zl::kOpNone) s->port = s->port == O3M_MIDI_PORT_USB ? O3M_MIDI_PORT_DIN : (s->port == O3M_MIDI_PORT_DIN ? O3M_MIDI_PORT_BOTH : O3M_MIDI_PORT_USB);
      break;
    case O3M_BTN_F5: zl::sess_abort(&s->sess); break;
    default: break;
  }
}

void leave(void*) {}
void shutdown(void*) {}

// ---- text helpers (no libc) --------------------------------------------------------------------

struct Line {
  char t[64];
  uint32_t n;
};
void put(Line& l, const char* s) {
  while (*s != 0 && l.n < 63) l.t[l.n++] = *s++;
  l.t[l.n] = 0;
}
void putn(Line& l, uint32_t v) {
  char tmp[11];
  uint32_t k = 0;
  do {
    tmp[k++] = static_cast<char>('0' + v % 10);
    v /= 10;
  } while (v != 0 && k < 10);
  while (k != 0 && l.n < 63) l.t[l.n++] = tmp[--k];
  l.t[l.n] = 0;
}

const char* port_name(uint32_t p) { return p == O3M_MIDI_PORT_USB ? "USB" : (p == O3M_MIDI_PORT_DIN ? "DIN" : "BOTH"); }

const char* op_name(zl::Op op) {
  return op == zl::kOpCapture ? "CAPTURING" : (op == zl::kOpRestore ? "RESTORING" : (op == zl::kOpPing ? "PINGING" : "IDLE"));
}

const char* error_name(uint8_t c) {
  switch (c) {
    case 1: return "INVALID MESSAGE";
    case 2: return "VERSION MISMATCH";
    case 3: return "INVALID SNAPSHOT";
    case 4: return "UNKNOWN ENGINE";
    case 5: return "BUSY";
    case 6: return "INTERNAL";
    default: return "UNKNOWN ERROR";
  }
}

const char* result_text(const zl::Session& z, Line& scratch) {
  switch (z.result) {
    case zl::kResNone: return "";
    case zl::kResOk:
      return z.completed == 0 ? "" : "DONE";
    case zl::kResTimeout: return "NO ANSWER (CHECK CABLE AND PORT)";
    case zl::kResDeviceError:
      scratch.n = 0;
      put(scratch, "ZERO-OS SAYS: ");
      put(scratch, error_name(z.error_code));
      return scratch.t;
    case zl::kResBadReply: return "UNEXPECTED ANSWER";
    case zl::kResNoBlob: return "NOTHING CAPTURED YET";
    case zl::kResBlobBad: return "STORED DATA IS NOT READABLE";
    case zl::kResBlobWrite: return "THE SONG REFUSED THE DATA";
    case zl::kResSendFailed: return "MIDI OUT REFUSED THE FRAMES";
    case zl::kResNoIo: return "MIDI OR SONG ACCESS NOT GRANTED";
  }
  return "";
}

// ---- view ---------------------------------------------------------------------------------------

void view_draw(void* raw, uint32_t, o3m_canvas* c) {
  State* s = static_cast<State*>(raw);
  ++s->ticks;
  const uint32_t now = clock_ms(s);
  zl::Session& z = s->sess;

  // Drain what ZERO-OS sent (up to 16 chunks a call), then pace our own frames.
  if (s->io->sysex_read != nullptr) {
    o3m_sysex_chunk ch[4];
    for (uint32_t round = 0; round < 4; ++round) {
      const uint32_t n = s->io->sysex_read(ch, 4);
      for (uint32_t i = 0; i < n; ++i) zl::sess_chunk(&z, &s->env, ch[i].data, ch[i].bytes, ch[i].flags);
      if (n < 4) break;
    }
  }
  zl::sess_tick(&z, &s->env, now);

  const o3m_draw_api* api = c->draw;
  api->rect(c, 0, 0, c->width, c->height, O3M_COLOR_PANE);
  api->text(c, 12, 8, "ZERO LINK", O3M_FACE_DISPLAY, O3M_COLOR_TEXT);
  Line l;

  l.n = 0; l.t[0] = 0;
  put(l, "PORT ");
  put(l, port_name(s->port));
  put(l, z.peer_known ? "   PEER " : "   PEER ?");
  if (z.peer_known) put(l, z.peer_id);
  api->text(c, 12, 44, l.t, O3M_FACE_DATA, O3M_COLOR_TEXT_DIM);

  api->rect(c, 12, 74, c->width - 24, 1, O3M_COLOR_EMPTY);

  api->text(c, 12, 86, "IN THE SONG", O3M_FACE_LABEL, O3M_COLOR_TEXT_DIM);
  if (z.blob == zl::kBlobOk) {
    api->text(c, 12, 108, z.stored.engine, O3M_FACE_DISPLAY, O3M_COLOR_ACCENT);
    api->text(c, 12, 140, z.stored.patch[0] != 0 ? z.stored.patch : "(UNNAMED)", O3M_FACE_DATA, O3M_COLOR_TEXT);
    l.n = 0; l.t[0] = 0;
    putn(l, z.stored.params);
    put(l, " PARAMETERS, ");
    putn(l, z.stored_bytes);
    put(l, " BYTES");
    api->text(c, 12, 164, l.t, O3M_FACE_DATA, O3M_COLOR_TEXT_DIM);
  } else if (z.blob == zl::kBlobEmpty) {
    api->text(c, 12, 108, "NOTHING YET", O3M_FACE_DISPLAY, O3M_COLOR_TEXT_DIM);
    api->text(c, 12, 140, "F1 CAPTURES THE PATCH ZERO-OS PLAYS", O3M_FACE_DATA, O3M_COLOR_TEXT_DIM);
  } else {
    api->text(c, 12, 108, z.blob == zl::kBlobCorrupt ? "DAMAGED DATA" : "NOT A ZERO LINK BLOB", O3M_FACE_DISPLAY, O3M_COLOR_ACCENT);
    api->text(c, 12, 140, "F1 REPLACES IT WITH A NEW CAPTURE", O3M_FACE_DATA, O3M_COLOR_TEXT_DIM);
  }

  api->rect(c, 12, 196, c->width - 24, 1, O3M_COLOR_EMPTY);

  Line sc;
  sc.n = 0; sc.t[0] = 0;
  if (z.op != zl::kOpNone) {
    l.n = 0; l.t[0] = 0;
    put(l, op_name(z.op));
    put(l, z.phase == zl::kSending ? " ... SENDING" : " ... WAITING");
    if (z.attempts > 1) put(l, " (RETRY)");
    api->text(c, 12, 208, l.t, O3M_FACE_DISPLAY, O3M_COLOR_ACCENT);
  } else {
    const char* r = result_text(z, sc);
    if (r[0] != 0) {
      const bool ok = z.result == zl::kResOk;
      api->text(c, 12, 208, r, O3M_FACE_DISPLAY, ok ? O3M_COLOR_PLAY : O3M_COLOR_ACCENT);
    } else {
      api->text(c, 12, 208, "READY", O3M_FACE_DISPLAY, O3M_COLOR_TEXT_DIM);
    }
  }

  l.n = 0; l.t[0] = 0;
  put(l, "DONE ");
  putn(l, z.completed);
  put(l, "   DROPPED FRAMES ");
  putn(l, z.rx.drops);
  api->text(c, 12, c->height - 24, l.t, O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
}

const o3m_keys kKeysUsb = {{"CAPTURE", "RESTORE", "PING", "PORT:USB", "ABORT", "", "", ""}, {"CAPTURE", "RESTORE", "PING", "PORT:USB", "ABORT", "", "", ""}};
const o3m_keys kKeysDin = {{"CAPTURE", "RESTORE", "PING", "PORT:DIN", "ABORT", "", "", ""}, {"CAPTURE", "RESTORE", "PING", "PORT:DIN", "ABORT", "", "", ""}};
const o3m_keys kKeysBoth = {{"CAPTURE", "RESTORE", "PING", "PORT:ALL", "ABORT", "", "", ""}, {"CAPTURE", "RESTORE", "PING", "PORT:ALL", "ABORT", "", "", ""}};

const o3m_keys* ui_keys(void* raw) {
  const State* s = static_cast<const State*>(raw);
  return s->port == O3M_MIDI_PORT_DIN ? &kKeysDin : (s->port == O3M_MIDI_PORT_BOTH ? &kKeysBoth : &kKeysUsb);
}

void set_param(void*, uint32_t, float) {}

const o3m_ui kUi = {O3M_UI_SIZE(ZERO_LINK_ABI_MINOR), enter, input, view_draw, leave, ui_keys};

}  // namespace

extern "C" O3M_EXPORT const o3m_module o3m_entry __attribute__((section(".o3m_entry"))) = {
    ZERO_LINK_ENTRY_HEAD, sizeof(State), ZERO_LINK_ENTRY_PARAMS, init, nullptr, set_param, nullptr, nullptr, shutdown, ZERO_LINK_ENTRY_VIEWS(&kUi),
};
