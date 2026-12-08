// ZERO-OS — host test of the REAL tracker/zero-link/zero_link.cpp (the .tmod's source), built natively
// against the TRACK3R-OS SDK header and driven through its ABI entry points (o3m_entry: init, ui.enter,
// ui.input, ui.view_draw, ui.keys) with a fake host: draw recorder, io table (midi_send, sysex_read,
// blob_read/blob_write, now_ms) and the real ZERO-OS LinkEndpoint on the far side of the "cable".
//
// Built only when -DZERO_O3M_SDK_DIR=<TRACK3R-OS checkout> is given (see tracker/zero-link/README.md).
// Host-simulated: it says nothing about a physical Tracker.
#include "core/engine_registry.h"
#include "link/track3r_link.h"
#include "test_framework.h"

#include <o3module.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

extern "C" const o3m_module o3m_entry;

namespace {

using namespace zero::link;
using Bytes = std::vector<std::uint8_t>;

struct Fake;
Fake* g;  // the entry points are plain function pointers: one fake at a time

struct Fake {
    std::vector<std::string> texts;           // what the last view_draw painted
    Bytes blob;
    std::vector<std::uint32_t> ports;         // port of every midi_send
    std::vector<Bytes> sent;
    std::deque<Bytes> inbound;                // frames waiting for sysex_read (payload only)
    std::uint32_t clock = 5000;
    LinkSnapshot current;
    std::vector<LinkSnapshot> staged;
    LinkDecoder dec;
    LinkEndpoint endpoint;
    bool grantMidi = true, grantBlob = true;
    o3m_draw_api draw{};
    o3m_io_api io{};
    o3m_host host{};
    alignas(16) std::uint8_t state[65536]{};
    float noParams[1]{};

    Fake()
        : endpoint("zero-os-pi", [this] { return current; },
                   [](const std::string& id) {
                       zero::EngineRegistry::instance().registerBuiltinEngines();
                       return zero::EngineRegistry::instance().has(id);
                   },
                   [this](const LinkSnapshot& s) { staged.push_back(s); return true; }) {
        g = this;
        current.engineId = "analog";
        current.patchName = "Warm Stab";
        for (int i = 1; i <= 30; ++i) current.params.emplace_back(static_cast<zero::ParameterId>(i), (i % 9) / 8.0f);
        draw.version = O3M_DRAW_API_VERSION;
        draw.size = sizeof draw;
        draw.rect = [](o3m_canvas*, int32_t, int32_t, int32_t, int32_t, uint32_t) {};
        draw.text = [](o3m_canvas*, int32_t, int32_t, const char* s, uint32_t, uint32_t) { g->texts.emplace_back(s); };
        draw.text_width = [](const o3m_canvas*, const char* s, uint32_t) { return static_cast<int32_t>(std::strlen(s) * 8); };
        io.size = sizeof io;
        io.now_ms = [] { return g->clock; };
        io.midi_send = [](uint32_t port, const uint8_t* b, uint32_t n) -> int32_t {
            if (n == 0 || n > O3M_MIDI_SEND_MAX || b[0] != 0xF0 || b[n - 1] != 0xF7 || n >= 250) return O3M_MIDI_RANGE;
            g->ports.push_back(port);
            Bytes f(b, b + n);
            g->sent.push_back(f);
            std::vector<LinkMessage> msgs;
            g->dec.feedFrame(Bytes(f.begin() + 1, f.end() - 1), msgs);
            for (const auto& m : msgs) {
                std::vector<Bytes> replies;
                g->endpoint.handle(m, replies);
                for (auto& r : replies) g->inbound.emplace_back(r.begin() + 1, r.end() - 1);
            }
            return O3M_MIDI_OK;
        };
        io.sysex_read = [](o3m_sysex_chunk* out, uint32_t max) -> uint32_t {
            uint32_t n = 0;
            while (n < max && !g->inbound.empty()) {
                const Bytes& f = g->inbound.front();
                out[n].flags = O3M_SYSEX_START | O3M_SYSEX_END;
                out[n].bytes = static_cast<uint32_t>(f.size());
                std::copy(f.begin(), f.end(), out[n].data);
                g->inbound.pop_front();
                ++n;
            }
            return n;
        };
        io.sysex_lost = [](uint32_t* a, uint32_t* b, uint32_t* c) { if (a) *a = 0; if (b) *b = 0; if (c) *c = 0; };
        io.blob_read = [](uint8_t* out, uint32_t cap) -> uint32_t {
            const uint32_t n = static_cast<uint32_t>(std::min<std::size_t>(g->blob.size(), cap));
            std::copy(g->blob.begin(), g->blob.begin() + n, out);
            return n;
        };
        io.blob_write = [](const uint8_t* b, uint32_t n) -> int32_t {
            if (b == nullptr || n == 0 || n > O3M_BLOB_MAX) return O3M_BLOB_RANGE;
            g->blob.assign(b, b + n);
            return O3M_BLOB_OK;
        };
        host.abi_major = O3M_ABI_MAJOR;
        host.abi_minor = O3M_ABI_MINOR;
        host.size = sizeof host;
        host.draw = &draw;
        host.io = &io;
    }

    void applyGrants() {
        if (!grantMidi) { io.midi_send = nullptr; io.sysex_read = nullptr; io.sysex_lost = nullptr; }
        if (!grantBlob) { io.blob_read = nullptr; io.blob_write = nullptr; }
    }
    int init() { applyGrants(); return o3m_entry.init(state, &host); }
    void enter() { o3m_entry.ui->enter(state); }
    void press(std::uint32_t id) {
        o3m_ui_event down{O3M_EV_BUTTON, id, 1, 0}, up{O3M_EV_BUTTON, id, 0, 0};
        o3m_entry.ui->input(state, &down);
        o3m_entry.ui->input(state, &up);
    }
    void frame() {
        texts.clear();
        o3m_canvas c{};
        c.struct_size = sizeof c;
        c.width = 490;
        c.height = 384;
        c.params = noParams;
        c.draw = &draw;
        o3m_entry.ui->view_draw(state, 0, &c);
        clock += 33;
    }
    void frames(int n) { for (int i = 0; i < n; ++i) frame(); }
    bool shows(const std::string& needle) const {
        for (const auto& t : texts) if (t.find(needle) != std::string::npos) return true;
        return false;
    }
};

} // namespace

ZERO_TEST(ZeroLinkApp, DescriptorMatchesTheManifest) {
    ZERO_CHECK(o3m_entry.kind == O3M_KIND_APP);
    ZERO_CHECK(o3m_entry.abi_minor >= 15);
    ZERO_CHECK(o3m_entry.param_count == 0 && o3m_entry.view_count == 1 && o3m_entry.ui != nullptr);
    ZERO_CHECK(std::string(o3m_entry.name) == "ZERO LINK");
    ZERO_CHECK(o3m_entry.state_bytes <= 65536);
}

ZERO_TEST(ZeroLinkApp, CaptureThenRestoreThroughTheRealEntryPoints) {
    auto f = std::make_unique<Fake>();
    ZERO_CHECK(f->init() == 0);
    f->enter();
    f->frame();
    ZERO_CHECK(f->shows("NOTHING YET"));
    ZERO_CHECK(f->shows("READY"));

    f->press(O3M_BTN_F1);               // CAPTURE
    f->frames(1);
    ZERO_CHECK(f->shows("CAPTURING"));
    f->frames(10);
    ZERO_CHECK(f->shows("DONE"));
    ZERO_CHECK(f->shows("analog") && f->shows("Warm Stab") && f->shows("30 PARAMETERS"));
    ZERO_CHECK(!f->blob.empty());
    ZERO_CHECK(f->ports.size() == 1 && f->ports[0] == O3M_MIDI_PORT_USB);

    f->current.patchName = "Other";     // the synth moved on
    f->press(O3M_BTN_F2);               // RESTORE
    f->frames(10);
    ZERO_CHECK(f->shows("RESTORING"));  // waiting for the apply-ACK
    ZERO_CHECK(f->staged.size() == 1 && f->staged[0].patchName == "Warm Stab" && f->staged[0].params.size() == 30);
    f->endpoint.markRestoreApplied();
    std::vector<Bytes> acks;
    ZERO_CHECK(f->endpoint.acknowledge(acks));
    for (auto& a : acks) f->inbound.emplace_back(a.begin() + 1, a.end() - 1);
    f->frames(3);
    ZERO_CHECK(f->shows("DONE") && !f->shows("RESTORING"));
    for (const auto& s : f->sent) ZERO_CHECK(s.size() < 250);
}

ZERO_TEST(ZeroLinkApp, BlobSurvivesAReopenAndPortKeyWorks) {
    auto f = std::make_unique<Fake>();
    ZERO_CHECK(f->init() == 0);
    f->enter();
    f->press(O3M_BTN_F1);
    f->frames(10);
    ZERO_CHECK(!f->blob.empty());
    // the page closes and reopens (a saved/reloaded song): the stored patch is shown again
    f->enter();
    f->frame();
    ZERO_CHECK(f->shows("analog") && f->shows("Warm Stab"));
    // F4 cycles USB -> DIN -> BOTH and the key row says so
    const o3m_keys* k = o3m_entry.ui->keys(f->state);
    ZERO_CHECK(std::string(k->f[3]) == "PORT:USB" && std::string(k->f[0]) == "CAPTURE");
    f->press(O3M_BTN_F4);
    ZERO_CHECK(std::string(o3m_entry.ui->keys(f->state)->f[3]) == "PORT:DIN");
    f->press(O3M_BTN_F4);
    ZERO_CHECK(std::string(o3m_entry.ui->keys(f->state)->f[3]) == "PORT:ALL");
    f->ports.clear();
    f->press(O3M_BTN_F3);               // PING on BOTH
    f->frames(10);
    ZERO_CHECK(f->ports.size() == 1 && f->ports[0] == O3M_MIDI_PORT_BOTH);
    ZERO_CHECK(f->shows("zero-os-pi"));
}

ZERO_TEST(ZeroLinkApp, NoPeerMeansTimeoutNotAHang) {
    auto f = std::make_unique<Fake>();
    ZERO_CHECK(f->init() == 0);
    f->enter();
    f->io.midi_send = [](uint32_t, const uint8_t*, uint32_t) -> int32_t { return O3M_MIDI_OK; };  // accepted, never answered
    f->press(O3M_BTN_F3);
    f->frames(80);
    ZERO_CHECK(f->shows("WAITING"));
    f->frames(150);
    ZERO_CHECK(f->shows("NO ANSWER"));
    f->press(O3M_BTN_F3);               // and it can be tried again
    f->frames(1);
    ZERO_CHECK(f->shows("PINGING"));
    f->press(O3M_BTN_F5);               // ABORT
    f->frames(1);
    ZERO_CHECK(f->shows("READY"));
}

ZERO_TEST(ZeroLinkApp, CapabilityNotGrantedIsReportedNotCrashed) {
    auto f = std::make_unique<Fake>();
    f->grantMidi = false;
    ZERO_CHECK(f->init() == 0);
    f->enter();
    f->press(O3M_BTN_F1);
    f->frames(2);
    ZERO_CHECK(f->shows("NOT GRANTED"));
    auto h = std::make_unique<Fake>();
    h->grantBlob = false;
    ZERO_CHECK(h->init() == 0);
    h->enter();
    h->press(O3M_BTN_F1);
    h->frames(2);
    ZERO_CHECK(h->shows("NOT GRANTED"));
}
