// zero-link-probe — drives a running ZERO-OS daemon over ALSA sequencer SysEx with the SAME
// protocol core that is compiled into the Tracker's zero_link.tmod (tracker/zero-link/zl_core.h):
// ping, capture, restore, as the app would, with the project blob held in memory.
//
// It stands in for the Tracker when no Tracker is attached to the Pi, so it proves the Pi side
// of the wire with the real app logic. It is NOT the app and NOT a Tracker: USB-MIDI transport,
// the Tracker's SysEx limits and the OS's io table are not exercised.
//
//   zero-link-probe [--daemon NAME] step...
//   steps: ping | capture | restore | show | stash | unstash | cc:<controller>:<0..127> | craft:<engine-id> | wait:<ms>
//   (stash / unstash keep and bring back the blob, so a later capture does not lose the one to restore)
//
// Example (capture, change a macro, capture again, restore the first, capture a third time):
//   zero-link-probe capture cc:21:5 capture restore capture
#include "core/engine_registry.h"
#include "link/track3r_link.h"
#include "zl_core.h"

#include <alsa/asoundlib.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Probe {
    snd_seq_t* seq = nullptr;
    int port = -1;
    int destClient = -1, destPort = -1;
    std::vector<std::uint8_t> blob, stashed;
    std::unique_ptr<zl::Session> sess{new zl::Session()};
    zl::Env env{};
    std::uint32_t sentFrames = 0, maxFrame = 0;

    static std::int32_t send(void* c, const std::uint8_t* b, std::uint32_t n) {
        Probe* p = static_cast<Probe*>(c);
        snd_seq_event_t ev;
        snd_seq_ev_clear(&ev);
        snd_seq_ev_set_source(&ev, p->port);
        snd_seq_ev_set_dest(&ev, p->destClient, p->destPort);
        snd_seq_ev_set_direct(&ev);
        snd_seq_ev_set_sysex(&ev, n, const_cast<std::uint8_t*>(b));
        if (snd_seq_event_output_direct(p->seq, &ev) < 0) return zl::kSendRange;
        ++p->sentFrames;
        if (n > p->maxFrame) p->maxFrame = n;
        return zl::kSendOk;
    }
    static std::uint32_t blobRead(void* c, std::uint8_t* out, std::uint32_t cap) {
        Probe* p = static_cast<Probe*>(c);
        std::uint32_t n = static_cast<std::uint32_t>(p->blob.size() < cap ? p->blob.size() : cap);
        std::memcpy(out, p->blob.data(), n);
        return n;
    }
    static std::int32_t blobWrite(void* c, const std::uint8_t* b, std::uint32_t n) {
        static_cast<Probe*>(c)->blob.assign(b, b + n);
        return 0;
    }

    bool open(const std::string& name) {
        if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0) return false;
        snd_seq_set_client_name(seq, "zero-link-probe");
        port = snd_seq_create_simple_port(seq, "probe", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_READ | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                         SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
        if (port < 0) return false;
        snd_seq_client_info_t* ci;
        snd_seq_client_info_alloca(&ci);
        snd_seq_client_info_set_client(ci, -1);
        while (snd_seq_query_next_client(seq, ci) >= 0) {
            if (name == snd_seq_client_info_get_name(ci)) {
                destClient = snd_seq_client_info_get_client(ci);
                destPort = 0;
                break;
            }
        }
        if (destClient < 0) {
            std::fprintf(stderr, "ALSA sequencer client '%s' not found (is zero-os running?)\n", name.c_str());
            return false;
        }
        if (snd_seq_connect_to(seq, port, destClient, destPort) < 0 || snd_seq_connect_from(seq, port, destClient, destPort) < 0) {
            std::fprintf(stderr, "could not subscribe to %d:%d\n", destClient, destPort);
            return false;
        }
        env.ctx = this;
        env.send = &Probe::send;
        env.blob_read = &Probe::blobRead;
        env.blob_write = &Probe::blobWrite;
        zl::sess_enter(sess.get(), &env);
        return true;
    }

    // Reads waiting SysEx events and feeds them to the session as one chunk each (payload only).
    void pollIn() {
        snd_seq_event_t* ev = nullptr;
        while (snd_seq_event_input(seq, &ev) >= 0 && ev) {
            if (ev->type == SND_SEQ_EVENT_SYSEX && ev->data.ext.len >= 2) {
                const std::uint8_t* d = static_cast<const std::uint8_t*>(ev->data.ext.ptr);
                std::uint32_t n = ev->data.ext.len;
                if (d[0] == 0xF0 && d[n - 1] == 0xF7)
                    zl::sess_chunk(sess.get(), &env, d + 1, n - 2, zl::kSysexStart | zl::kSysexEnd);
            }
        }
    }

    static std::uint32_t nowMs() {
        return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    bool run(zl::Op op, const char* label) {
        zl::sess_start(sess.get(), &env, op, nowMs());
        while (sess->op != zl::kOpNone) {
            pollIn();
            zl::sess_tick(sess.get(), &env, nowMs());
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
        }
        const bool ok = sess->result == zl::kResOk;
        std::printf("%-8s %s (result %d, attempts %u)\n", label, ok ? "OK" : "FAILED", sess->result, sess->attempts);
        return ok;
    }

    void show() {
        zl::sess_refresh_blob(sess.get(), &env);
        if (sess->blob != zl::kBlobOk) { std::printf("blob: none or unreadable (%d)\n", sess->blob); return; }
        const std::uint8_t* snap = blob.data() + zl::kBlobHeader;
        std::printf("blob: engine=%s patch=\"%s\" params=%u snapshot=%u bytes crc32=%08x\n", sess->stored.engine, sess->stored.patch,
                    sess->stored.params, sess->stored_bytes, zl::crc32(snap, sess->stored_bytes));
    }

    void cc(int controller, int value) {
        snd_seq_event_t ev;
        snd_seq_ev_clear(&ev);
        snd_seq_ev_set_source(&ev, port);
        snd_seq_ev_set_dest(&ev, destClient, destPort);
        snd_seq_ev_set_direct(&ev);
        snd_seq_ev_set_controller(&ev, 0, controller, value);
        snd_seq_event_output_direct(seq, &ev);
        std::printf("cc       %d = %d sent\n", controller, value);
    }

    // A restore of a freshly created engine with its default parameters, as if it had been captured.
    bool craft(const std::string& id) {
        using namespace zero;
        EngineRegistry::instance().registerBuiltinEngines();
        auto e = EngineRegistry::instance().create(id);
        if (!e || !e->initialize(44100.0, 256)) { std::printf("craft    unknown engine '%s'\n", id.c_str()); return false; }
        link::LinkSnapshot s;
        s.engineId = id;
        s.patchName = "probe";
        for (const auto& d : e->parameterDescriptors()) s.params.emplace_back(d.id, e->getParameter(d.id));
        auto snap = link::encodeSnapshot(s);
        std::vector<std::uint8_t> b(zl::kBlobMax);
        const std::uint32_t n = zl::blob_pack(b.data(), static_cast<std::uint32_t>(b.size()), snap.data(), static_cast<std::uint32_t>(snap.size()));
        if (n == 0) return false;
        b.resize(n);
        blob = b;
        std::printf("craft    blob for engine %s (%zu params)\n", id.c_str(), s.params.size());
        return true;
    }
};

} // namespace

int main(int argc, char** argv) {
    std::string daemon = "zero-os";
    std::vector<std::string> steps;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--daemon") && i + 1 < argc) daemon = argv[++i];
        else steps.push_back(argv[i]);
    }
    if (steps.empty()) {
        std::fprintf(stderr, "usage: zero-link-probe [--daemon NAME] ping|capture|restore|show|stash|unstash|cc:N:V|craft:ENGINE|wait:MS ...\n");
        return 2;
    }
    Probe p;
    if (!p.open(daemon)) return 1;
    bool allOk = true;
    for (const auto& st : steps) {
        if (st == "ping") allOk &= p.run(zl::kOpPing, "ping");
        else if (st == "capture") { allOk &= p.run(zl::kOpCapture, "capture"); p.show(); }
        else if (st == "restore") allOk &= p.run(zl::kOpRestore, "restore");
        else if (st == "show") p.show();
        else if (st == "stash") p.stashed = p.blob;
        else if (st == "unstash") { p.blob = p.stashed; p.show(); }
        else if (st.rfind("cc:", 0) == 0) {
            int c = 0, v = 0;
            if (std::sscanf(st.c_str() + 3, "%d:%d", &c, &v) == 2) p.cc(c, v); else allOk = false;
        } else if (st.rfind("craft:", 0) == 0) allOk &= p.craft(st.substr(6));
        else if (st.rfind("wait:", 0) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(st.c_str() + 5)));
        else { std::fprintf(stderr, "unknown step '%s'\n", st.c_str()); allOk = false; }
        if (st == "ping" && p.sess->peer_known)
            std::printf("         peer \"%s\" protocol %u\n", p.sess->peer_id, p.sess->peer_version);
    }
    std::printf("frames sent %u, largest %u bytes, dropped frames %u\n", p.sentFrames, p.maxFrame, p.sess->rx.drops);
    return allOk ? 0 : 1;
}
