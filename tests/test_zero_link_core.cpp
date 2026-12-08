// ZERO-OS — host interoperability tests for tracker/zero-link/zl_core.h, the freestanding
// protocol core of the TRACK3R `zero-link.tmod` app. The very same header is compiled into the
// .tmod; here it is driven against the real ZERO-OS peer (LinkDecoder + LinkEndpoint) with a
// fake Tracker io table (midi_send with BUSY/LIMIT/loss, sysex_read chunking, blob store).
//
// This proves the wire contract and the state machine on the host. It does NOT prove anything
// about a physical Tracker: see docs/TRACK3R_TMOD_HANDOFF.md.
#include "core/engine_registry.h"
#include "link/track3r_link.h"
#include "test_framework.h"
#include "zl_core.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <string>
#include <vector>

using namespace zero::link;

static_assert(zl::kTxPayload == kTxPayloadBytes, "the app and ZERO-OS must agree on the frame size");
static_assert(zl::kProtocolVersion == kProtocolVersion, "protocol version drifted");
static_assert(zl::kManufacturer == kManufacturerId, "manufacturer id drifted");
static_assert(zl::kLastFlag == kLastFragmentFlag && zl::kIndexMask == kFragmentIndexMask, "seq layout drifted");
static_assert(zl::kHello == static_cast<std::uint8_t>(MsgType::Hello) && zl::kStateDump == static_cast<std::uint8_t>(MsgType::StateDump) &&
                  zl::kAck == static_cast<std::uint8_t>(MsgType::Ack) && zl::kError == static_cast<std::uint8_t>(MsgType::Error),
              "message types drifted");

namespace {

using Bytes = std::vector<std::uint8_t>;

LinkSnapshot sample(int params = 12, const std::string& patch = "Warm Stab") {
    LinkSnapshot s;
    s.version = 1;
    s.engineId = "analog";
    s.patchName = patch;
    for (int i = 1; i <= params; ++i) s.params.emplace_back(static_cast<zero::ParameterId>(i), (i % 17) / 16.0f);
    return s;
}

// The fake Tracker + the real ZERO-OS endpoint on the other end of the cable.
struct Rig {
    // Tracker side
    Bytes blob;                       // the project blob (empty = none)
    int blobWriteResult = 0;          // O3M_BLOB_*
    std::vector<Bytes> sentFrames;    // every frame midi_send accepted
    int busyEvery = 0;                // every Nth midi_send call answers BUSY
    int limitAlways = 0;              // answer LIMIT forever
    int rangeAlways = 0;
    int dropOutgoing = 0;             // frames accepted by midi_send but lost on the wire (first N)
    int dropReplies = 0;              // ZERO-OS replies lost on the way back (first N frames)
    int sendCalls = 0;
    // ZERO-OS side
    LinkSnapshot current = sample();
    std::vector<LinkSnapshot> staged;
    LinkDecoder dec;
    LinkEndpoint endpoint;
    std::deque<Bytes> toTracker;      // reply frames waiting to be read through sysex_read
    // glue
    zl::Env env;
    zl::Session sess;
    std::uint32_t now = 1000;

    Rig()
        : endpoint("zero-os-pi", [this] { return current; },
                   [](const std::string& id) {
                       zero::EngineRegistry::instance().registerBuiltinEngines();
                       return zero::EngineRegistry::instance().has(id);
                   },
                   [this](const LinkSnapshot& s) { staged.push_back(s); return true; }) {
        env.ctx = this;
        env.send = [](void* c, const std::uint8_t* b, std::uint32_t n) { return static_cast<Rig*>(c)->midiSend(b, n); };
        env.blob_read = [](void* c, std::uint8_t* out, std::uint32_t cap) {
            Rig* r = static_cast<Rig*>(c);
            const std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(r->blob.size(), cap));
            std::copy(r->blob.begin(), r->blob.begin() + n, out);
            return n;
        };
        env.blob_write = [](void* c, const std::uint8_t* b, std::uint32_t n) {
            Rig* r = static_cast<Rig*>(c);
            if (r->blobWriteResult != 0) return r->blobWriteResult;
            if (n == 0 || n > zl::kBlobMax) return 1;
            r->blob.assign(b, b + n);
            return 0;
        };
        zl::sess_enter(&sess, &env);
    }

    std::int32_t midiSend(const std::uint8_t* b, std::uint32_t n) {
        ++sendCalls;
        if (rangeAlways) return zl::kSendRange;
        if (limitAlways) return zl::kSendLimit;
        if (busyEvery > 0 && sendCalls % busyEvery == 0) return zl::kSendBusy;
        Bytes f(b, b + n);
        sentFrames.push_back(f);
        if (dropOutgoing > 0) { --dropOutgoing; return zl::kSendOk; }
        // the wire: ZERO-OS decodes it as MidiEvent::sysex would deliver it (without F0/F7)
        std::vector<LinkMessage> msgs;
        dec.feedFrame(Bytes(f.begin() + 1, f.end() - 1), msgs);
        for (const auto& m : msgs) {
            std::vector<Bytes> replies;
            endpoint.handle(m, replies);
            for (auto& r : replies) {
                if (dropReplies > 0) { --dropReplies; continue; }
                toTracker.push_back(std::move(r));
            }
        }
        return zl::kSendOk;
    }

    // io.sysex_read: deliver waiting frames as <=256 byte chunks with START / CONT / END.
    void deliver(std::size_t maxChunk = 256) {
        while (!toTracker.empty()) {
            Bytes f = std::move(toTracker.front());
            toTracker.pop_front();
            Bytes pl(f.begin() + 1, f.end() - 1);
            for (std::size_t off = 0; off < pl.size() || (off == 0 && pl.empty()); off += maxChunk) {
                const std::size_t n = std::min(maxChunk, pl.size() - off);
                std::uint32_t flags = (off == 0 ? zl::kSysexStart : zl::kSysexCont);
                if (off + n >= pl.size()) flags = (flags & ~zl::kSysexCont) | zl::kSysexEnd;
                zl::sess_chunk(&sess, &env, pl.data() + off, static_cast<std::uint32_t>(n), flags);
                if (pl.empty()) break;
            }
        }
    }

    // Runs view_draw()-like ticks at ~30 Hz until the operation ends (or the budget is spent).
    void run(int maxTicks = 600) {
        for (int i = 0; i < maxTicks && sess.op != zl::kOpNone; ++i) {
            deliver();
            zl::sess_tick(&sess, &env, now);
            now += 33;
        }
    }
    void start(zl::Op op) { zl::sess_start(&sess, &env, op, now); }
};

} // namespace

ZERO_TEST(ZeroLinkCore, FramesMatchZeroOsEncoder) {
    const Bytes payload = {1, 2, 3, 0x7F, 0x40};
    Bytes mine(zl::kFrameMax);
    const std::uint32_t n = zl::encode_frame(mine.data(), zl::kStateDump, zl::kLastFlag, payload.data(), 5);
    mine.resize(n);
    ZERO_CHECK(mine == encodeFrame(MsgType::StateDump, kLastFragmentFlag, payload));
    // refuses a high bit and an oversized payload exactly like ZERO-OS
    const Bytes bad = {0x80};
    ZERO_CHECK(zl::encode_frame(mine.data(), zl::kHello, 0, bad.data(), 1) == 0);
    Bytes big(zl::kTxPayload + 1, 1);
    Bytes out(512);
    ZERO_CHECK(zl::encode_frame(out.data(), zl::kHello, 0, big.data(), static_cast<std::uint32_t>(big.size())) == 0);
}

ZERO_TEST(ZeroLinkCore, ZeroOsRepliesDecodeInTheApp) {
    // Every frame ZERO-OS can emit for a worst-case snapshot is reassembled by the app's Rx.
    LinkSnapshot s = sample(127, std::string(127, 'p'));
    s.engineId = std::string(60, 'e');
    const Bytes snap = encodeSnapshot(s);
    ZERO_CHECK(snap.size() <= zl::kMsgMax);
    auto frames = fragment(MsgType::StateDump, snap);
    ZERO_CHECK(frames.size() > 1);
    for (const auto& f : frames) ZERO_CHECK(f.size() < 250 && f.size() <= zl::kFrameMax);
    zl::Rx* rx = new zl::Rx();
    zl::rx_reset(rx);
    int done = 0;
    for (const auto& f : frames) {
        Bytes pl(f.begin() + 1, f.end() - 1);
        if (zl::rx_chunk(rx, pl.data(), static_cast<std::uint32_t>(pl.size()), zl::kSysexStart | zl::kSysexEnd)) ++done;
    }
    ZERO_CHECK(done == 1);
    ZERO_CHECK(rx->mtype == zl::kStateDump);
    ZERO_CHECK(Bytes(rx->msg, rx->msg + rx->mlen) == snap);
    delete rx;
}

ZERO_TEST(ZeroLinkCore, PingFindsThePeer) {
    auto rig = std::make_unique<Rig>();
    rig->start(zl::kOpPing);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    ZERO_CHECK(rig->sess.peer_known && rig->sess.peer_version == 2);
    ZERO_CHECK(std::string(rig->sess.peer_id) == "zero-os-pi");
}

ZERO_TEST(ZeroLinkCore, CaptureStoresTheSnapshotInTheBlob) {
    auto rig = std::make_unique<Rig>();
    rig->current = sample(40, "A patch with a rather long name to force fragments");
    rig->start(zl::kOpCapture);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    ZERO_CHECK(!rig->blob.empty() && rig->blob.size() <= zl::kBlobMax);
    ZERO_CHECK(rig->sess.blob == zl::kBlobOk);
    ZERO_CHECK(std::string(rig->sess.stored.engine) == "analog");
    ZERO_CHECK(rig->sess.stored.params == 40);
    ZERO_CHECK(rig->sess.stored.patch[0] == 'A');
    // the blob carries the snapshot byte for byte
    zl::Summary sum;
    std::uint32_t off = 0, len = 0;
    ZERO_CHECK(zl::blob_unpack(rig->blob.data(), static_cast<std::uint32_t>(rig->blob.size()), &off, &len, &sum) == zl::kBlobOk);
    ZERO_CHECK(Bytes(rig->blob.begin() + off, rig->blob.begin() + off + len) == encodeSnapshot(rig->current));
    // the request the app sent is the empty StateDump ZERO-OS treats as a bounded read
    ZERO_CHECK(rig->sentFrames.size() == 1);
    ZERO_CHECK(rig->sentFrames[0] == encodeFrame(MsgType::StateDump, kLastFragmentFlag, {}));
}

ZERO_TEST(ZeroLinkCore, ChunkBoundariesDoNotMatter) {
    // sysex_read may split a frame anywhere (<=256 B chunks); tiny chunks must give the same result.
    auto rig = std::make_unique<Rig>();
    rig->current = sample(40);
    rig->start(zl::kOpCapture);
    for (int i = 0; i < 300 && rig->sess.op != zl::kOpNone; ++i) {
        rig->deliver(7);
        zl::sess_tick(&rig->sess, &rig->env, rig->now);
        rig->now += 33;
    }
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    ZERO_CHECK(rig->sess.stored.params == 40);
}

ZERO_TEST(ZeroLinkCore, RestoreRoundTripAcksAfterApply) {
    auto rig = std::make_unique<Rig>();
    rig->current = sample(40, "Original");
    rig->start(zl::kOpCapture);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    const LinkSnapshot original = rig->current;
    rig->current = sample(3, "Something else"); // the synth moved on
    rig->start(zl::kOpRestore);
    rig->run(60);                                // ZERO-OS stages but has not applied it yet: no ACK
    ZERO_CHECK(rig->sess.op == zl::kOpRestore && rig->sess.phase == zl::kWaiting);
    ZERO_CHECK(rig->staged.size() == 1);
    ZERO_CHECK(rig->staged[0].engineId == original.engineId && rig->staged[0].patchName == "Original");
    ZERO_CHECK(rig->staged[0].params.size() == 40);
    for (std::size_t i = 0; i < original.params.size(); ++i)
        ZERO_CHECK_NEAR(rig->staged[0].params[i].second, original.params[i].second, 1e-3);
    // the host applies it at a render boundary, then acknowledges
    rig->endpoint.markRestoreApplied();
    std::vector<Bytes> acks;
    ZERO_CHECK(rig->endpoint.acknowledge(acks));
    for (auto& a : acks) rig->toTracker.push_back(a);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    ZERO_CHECK(rig->sess.completed == 2);
}

ZERO_TEST(ZeroLinkCore, LostFrameIsRetriedOnceAndStagedOnce) {
    auto rig = std::make_unique<Rig>();
    rig->current = sample(40);
    rig->start(zl::kOpCapture);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    // Restore: the first frame is accepted by midi_send but lost on the wire (OK != delivered).
    rig->dropOutgoing = 1;
    rig->start(zl::kOpRestore);
    rig->run(130);
    ZERO_CHECK(rig->sess.attempts == 2); // the 3 s deadline passed and the whole message was resent
    ZERO_CHECK(rig->staged.size() == 1); // the retry staged it exactly once
    rig->endpoint.markRestoreApplied();
    std::vector<Bytes> acks;
    rig->endpoint.acknowledge(acks);
    for (auto& a : acks) rig->toTracker.push_back(a);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    ZERO_CHECK(rig->staged.size() == 1);
}

ZERO_TEST(ZeroLinkCore, SilenceEndsInTimeoutAfterTwoAttempts) {
    auto rig = std::make_unique<Rig>();
    rig->dropOutgoing = 1000;
    rig->start(zl::kOpPing);
    rig->run(600);
    ZERO_CHECK(rig->sess.result == zl::kResTimeout);
    ZERO_CHECK(rig->sess.attempts == 2);
    ZERO_CHECK(rig->sentFrames.size() == 2);
    ZERO_CHECK(rig->sess.op == zl::kOpNone && rig->sess.phase == zl::kIdle);
}

ZERO_TEST(ZeroLinkCore, BusyAndLimitArePaced) {
    auto rig = std::make_unique<Rig>();
    rig->current = sample(40);
    rig->busyEvery = 2; // every other offer is refused: the same frame is offered again
    rig->start(zl::kOpCapture);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    // restore is multi-frame: BUSY must neither drop nor duplicate frames
    rig->start(zl::kOpRestore);
    rig->run(60);
    ZERO_CHECK(rig->staged.size() == 1 && rig->staged[0].params.size() == 40);

    auto spent = std::make_unique<Rig>();
    spent->limitAlways = 1;
    spent->start(zl::kOpPing);
    spent->run(600);
    ZERO_CHECK(spent->sess.result == zl::kResSendFailed); // gave up after kSendGiveUpMs, no stuck app

    auto range = std::make_unique<Rig>();
    range->rangeAlways = 1;
    range->start(zl::kOpPing);
    range->run(10);
    ZERO_CHECK(range->sess.result == zl::kResSendFailed);
}

ZERO_TEST(ZeroLinkCore, DeviceErrorIsReported) {
    auto rig = std::make_unique<Rig>();
    rig->current = sample(5);
    rig->current.engineId = "no-such-engine";
    rig->start(zl::kOpCapture); // ZERO-OS happily dumps an engine id it does not know ...
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    rig->start(zl::kOpRestore); // ... and refuses to restore it
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResDeviceError);
    ZERO_CHECK(rig->sess.error_code == static_cast<std::uint8_t>(ErrorCode::UnknownEngine));
    ZERO_CHECK(rig->staged.empty());
}

ZERO_TEST(ZeroLinkCore, BlobGuards) {
    auto rig = std::make_unique<Rig>();
    rig->start(zl::kOpRestore);
    ZERO_CHECK(rig->sess.result == zl::kResNoBlob && rig->sess.op == zl::kOpNone);
    rig->blob = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    rig->start(zl::kOpRestore);
    ZERO_CHECK(rig->sess.result == zl::kResBlobBad);
    // a good blob with one flipped bit fails its CRC and is never sent
    rig->current = sample(8);
    rig->start(zl::kOpCapture);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
    rig->blob.back() ^= 0x01;
    rig->sentFrames.clear();
    rig->start(zl::kOpRestore);
    ZERO_CHECK(rig->sess.result == zl::kResBlobBad && rig->sentFrames.empty());
    // the project refusing the write is reported, and the old blob is untouched
    rig->blob.back() ^= 0x01;
    const Bytes keep = rig->blob;
    rig->blobWriteResult = 2;
    rig->start(zl::kOpCapture);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResBlobWrite && rig->blob == keep);
    // a capture of garbage is never stored
    rig->blobWriteResult = 0;
    rig->current = sample(8);
    std::vector<Bytes> none;
    ZERO_CHECK(zl::blob_pack(rig->sess.scratch, zl::kBlobMax, nullptr, 0) == 0);
}

ZERO_TEST(ZeroLinkCore, ReceiveSideIgnoresNoiseAndRecovers) {
    zl::Rx* rx = new zl::Rx();
    zl::rx_reset(rx);
    const Bytes other = {0x43, 0x10, 0x4C, 0x01, 0x02}; // someone else's SysEx
    ZERO_CHECK(!zl::rx_chunk(rx, other.data(), 5, zl::kSysexStart | zl::kSysexEnd));
    ZERO_CHECK(rx->drops == 0);
    // overflowed frame of ours is dropped and counted
    const Bytes ours = {0x7D, 'Z', 'L', 0x0A, 0x40, 1, 2, 3};
    ZERO_CHECK(!zl::rx_chunk(rx, ours.data(), 8, zl::kSysexStart | zl::kSysexEnd | zl::kSysexOverflow));
    ZERO_CHECK(rx->drops == 1);
    // out-of-order fragments drop the transfer; a following whole message still gets through
    const Bytes f0 = {0x7D, 'Z', 'L', 0x0A, 0x00, 9, 9};
    const Bytes f2 = {0x7D, 'Z', 'L', 0x0A, 0x42, 9, 9};
    zl::rx_chunk(rx, f0.data(), 7, zl::kSysexStart | zl::kSysexEnd);
    ZERO_CHECK(!zl::rx_chunk(rx, f2.data(), 7, zl::kSysexStart | zl::kSysexEnd));
    ZERO_CHECK(rx->drops == 2);
    const Bytes whole = {0x7D, 'Z', 'L', 0x01, 0x40, 2, 3};
    ZERO_CHECK(zl::rx_chunk(rx, whole.data(), 7, zl::kSysexStart | zl::kSysexEnd));
    ZERO_CHECK(rx->mtype == zl::kHello && rx->mlen == 2);
    // a continuation with no start is ignored
    ZERO_CHECK(!zl::rx_chunk(rx, whole.data(), 7, zl::kSysexEnd));
    delete rx;
}

ZERO_TEST(ZeroLinkCore, OneOperationAtATimeAndAbort) {
    auto rig = std::make_unique<Rig>();
    rig->start(zl::kOpPing);
    ZERO_CHECK(rig->sess.op == zl::kOpPing);
    rig->start(zl::kOpCapture);                // ignored while busy
    ZERO_CHECK(rig->sess.op == zl::kOpPing);
    zl::sess_abort(&rig->sess);
    ZERO_CHECK(rig->sess.op == zl::kOpNone && rig->sess.phase == zl::kIdle);
    // a late answer to the aborted op must not complete the next one
    rig->start(zl::kOpPing);
    rig->run();
    ZERO_CHECK(rig->sess.result == zl::kResOk);
}
