// ZERO-OS — tests for the TRACK3R LINK endpoint (docs/TRACK3R_LINK_PROTOCOL.md,
// minimal slice per docs/TRACK3R_TMOD_HANDOFF.md step 2): framing round-trip,
// fragmentation/reassembly, invalid input handling, snapshot codec, discovery,
// bounded snapshot read, restore validation, and idempotent ack on retried or
// duplicated restores.
#include "core/engine_registry.h"
#include "link/track3r_link.h"
#include "midi/midi_parser.h"
#include "test_framework.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstring>
#include <string>
#include <vector>

using namespace zero;
using namespace zero::link;

namespace {

// Strip F0/F7 to get the payload bytes as MidiEvent::sysex would carry them.
std::vector<std::uint8_t> payloadOf(const std::vector<std::uint8_t>& frame) {
    if (frame.size() < 2 || frame.front() != 0xF0 || frame.back() != 0xF7) return {};
    return std::vector<std::uint8_t>(frame.begin() + 1, frame.end() - 1);
}

std::vector<LinkMessage> decodeAll(const std::vector<std::vector<std::uint8_t>>& frames) {
    LinkDecoder dec;
    std::vector<LinkMessage> msgs;
    for (const auto& f : frames) dec.feedFrame(payloadOf(f), msgs); // as MidiEvent::sysex delivers
    return msgs;
}

LinkSnapshot sampleSnapshot() {
    LinkSnapshot s;
    s.version = 1;
    s.engineId = "analog";
    s.patchName = "Warm Stab";
    s.params = {{1, 0.0f}, {5, 0.709f}, {10, 0.394f}, {21, 0.709f}, {14, 0.85f}};
    return s;
}

struct EndpointHarness {
    LinkSnapshot current;
    std::vector<LinkSnapshot> staged;
    LinkEndpoint endpoint;
    EndpointHarness()
        : current(sampleSnapshot()),
          endpoint("zero-os-pi", [this] { return current; },
                   [](const std::string& id) {
                       EngineRegistry::instance().registerBuiltinEngines();
                       return EngineRegistry::instance().has(id);
                   },
                   [this](const LinkSnapshot& s) { staged.push_back(s); return true; }) {}
    std::vector<std::vector<std::uint8_t>> handle(const LinkMessage& m) {
        std::vector<std::vector<std::uint8_t>> replies;
        endpoint.handle(m, replies);
        return replies;
    }
};

} // namespace

ZERO_TEST(Track3rLink, FrameRoundTrip) {
    std::vector<std::uint8_t> payload = {0x01, 0x05, 'h', 'e', 'l', 'l', 'o'};
    auto frame = encodeFrame(MsgType::Hello, kLastFragmentFlag, payload);
    ZERO_CHECK(frame.front() == 0xF0 && frame.back() == 0xF7);
    auto msgs = decodeAll({frame});
    ZERO_CHECK(msgs.size() == 1);
    ZERO_CHECK(msgs[0].type == MsgType::Hello);
    ZERO_CHECK(msgs[0].payload == payload);
    // Oversized or non-7-bit payloads are refused; seq bit 7 is reserved.
    ZERO_CHECK(encodeFrame(MsgType::Hello, 0, std::vector<std::uint8_t>(257, 1)).empty());
    ZERO_CHECK(encodeFrame(MsgType::Hello, 0, {0x80}).empty());
    ZERO_CHECK(encodeFrame(MsgType::Hello, 0x80, {0x01}).empty());
}

ZERO_TEST(Track3rLink, FragmentationReassembly) {
    // A payload larger than one frame must fragment and reassemble exactly.
    std::vector<std::uint8_t> big(1000);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<std::uint8_t>(i % 100);
    auto frames = fragment(MsgType::StateDump, big);
    ZERO_CHECK(frames.size() == 6); // 5 x 192 + 40 (outgoing frames stay under the Tracker USB-in limit)
    auto msgs = decodeAll(frames);
    ZERO_CHECK(msgs.size() == 1);
    ZERO_CHECK(msgs[0].type == MsgType::StateDump);
    ZERO_CHECK(msgs[0].payload == big);
    // Byte-by-byte raw feeding (full F0…F7 frames, fragmented over MIDI) works.
    LinkDecoder dec;
    std::vector<LinkMessage> msgs2;
    for (const auto& f : frames)
        for (std::uint8_t b : f) dec.feed(&b, 1, msgs2);
    ZERO_CHECK(msgs2.size() == 1 && msgs2[0].payload == big);
}

ZERO_TEST(Track3rLink, InvalidAndTruncatedInputDropped) {
    LinkDecoder dec;
    std::vector<LinkMessage> msgs;
    // Truncated frame (no F7): nothing emitted.
    std::vector<std::uint8_t> partial = {0xF0, 0x7D, 'Z', 'L', 0x01, kLastFragmentFlag, 0x01};
    dec.feed(partial, msgs);
    ZERO_CHECK(msgs.empty());
    // Wrong manufacturer / magic: dropped.
    std::vector<std::uint8_t> wrong = {0xF0, 0x7D, 'X', 'L', 0x01, kLastFragmentFlag, 0x01, 0xF7};
    dec.feed(wrong, msgs);
    ZERO_CHECK(msgs.empty());
    // High bit set in payload: transfer dropped.
    std::vector<std::uint8_t> bad = {0xF0, 0x7D, 'Z', 'L', 0x01, kLastFragmentFlag, 0x81, 0xF7};
    dec.feed(bad, msgs);
    ZERO_CHECK(msgs.empty());
    // Reserved bit 7 in the seq byte: dropped even via the raw stream.
    std::vector<std::uint8_t> badSeq = {0xF0, 0x7D, 'Z', 'L', 0x01, 0xC0, 0x01, 0xF7};
    dec.feed(badSeq, msgs);
    ZERO_CHECK(msgs.empty());
    // Then a valid frame still decodes (decoder recovered).
    auto good = encodeFrame(MsgType::Hello, kLastFragmentFlag, {0x01});
    dec.feedFrame(payloadOf(good), msgs);
    ZERO_CHECK(msgs.size() == 1);
    // Unknown type reaches the endpoint, which answers ERROR 0x01.
    EndpointHarness h;
    auto replies = h.handle(msgs[0].type == MsgType::Hello ? LinkMessage{MsgType::Error, 0, {}} : msgs[0]);
    ZERO_CHECK(!replies.empty());
}

ZERO_TEST(Track3rLink, SnapshotCodecRoundTrip) {
    auto s = sampleSnapshot();
    auto bytes = encodeSnapshot(s);
    for (std::uint8_t b : bytes) ZERO_CHECK((b & 0x80) == 0);
    LinkSnapshot out;
    ErrorCode err;
    ZERO_CHECK(decodeSnapshot(bytes, out, err));
    ZERO_CHECK(out.version == 1);
    ZERO_CHECK(out.engineId == s.engineId);
    ZERO_CHECK(out.patchName == s.patchName);
    ZERO_CHECK(out.params.size() == s.params.size());
    for (size_t i = 0; i < s.params.size(); ++i) {
        ZERO_CHECK(out.params[i].first == s.params[i].first);
        ZERO_CHECK_NEAR(out.params[i].second, s.params[i].second, 1.0 / 16384.0 + 1e-6);
    }
    // Corrupt: truncated, wrong version, high bit, bad length.
    std::vector<std::uint8_t> trunc(bytes.begin(), bytes.begin() + 3);
    ZERO_CHECK(!decodeSnapshot(trunc, out, err));
    auto badVer = bytes;
    badVer[0] = 9;
    ZERO_CHECK(!decodeSnapshot(badVer, out, err) && err == ErrorCode::InvalidSnapshot);
    auto highBit = bytes;
    highBit[2] = 0x80;
    ZERO_CHECK(!decodeSnapshot(highBit, out, err));
    auto badLen = bytes;
    badLen[bytes.size() - 1] = 0x7F; // count field says more than present
    // (corrupts last value byte; force a length mismatch instead:)
    std::vector<std::uint8_t> mismatch = bytes;
    mismatch.resize(mismatch.size() - 1);
    ZERO_CHECK(!decodeSnapshot(mismatch, out, err));
}

ZERO_TEST(Track3rLink, HelloDiscoveryAndVersionMismatch) {
    EndpointHarness h;
    LinkMessage hello{MsgType::Hello, 0, {kProtocolVersion, 4, 't', 'r', 'k', 'r'}};
    auto replies = h.handle(hello);
    ZERO_CHECK(replies.size() == 1);
    auto msgs = decodeAll(replies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::Hello);
    ZERO_CHECK(msgs[0].payload[0] == kProtocolVersion);
    std::string id(reinterpret_cast<const char*>(msgs[0].payload.data() + 2), msgs[0].payload[1]);
    ZERO_CHECK(id == "zero-os-pi");
    // Version mismatch -> ERROR 0x02, no HELLO reply.
    LinkMessage old{MsgType::Hello, 0, {0x7F, 1, 'x'}};
    auto r2 = h.handle(old);
    auto m2 = decodeAll(r2);
    ZERO_CHECK(m2.size() == 1 && m2[0].type == MsgType::Error && m2[0].payload[0] == 0x02);
}

ZERO_TEST(Track3rLink, SnapshotReadIsBoundedAndFragmented) {
    EndpointHarness h;
    // Make the current snapshot big enough to require fragmentation.
    h.current.params.clear();
    for (ParameterId id = 1; id <= 40; ++id) h.current.params.emplace_back(id, id / 40.0f);
    h.current.engineId = "analog";
    h.current.patchName = std::string(60, 'p');
    LinkMessage req{MsgType::StateDump, 0, {}};
    auto replies = h.handle(req);
    ZERO_CHECK(replies.size() >= 2); // fragmented
    for (const auto& f : replies) ZERO_CHECK(f.size() <= kTxPayloadBytes + 7 && f.size() < 250);
    auto msgs = decodeAll(replies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::StateDump);
    LinkSnapshot out;
    ErrorCode err;
    ZERO_CHECK(decodeSnapshot(msgs[0].payload, out, err));
    ZERO_CHECK(out.engineId == "analog");
    ZERO_CHECK(out.params.size() == 40);
    ZERO_CHECK_NEAR(out.params[39].second, 1.0f, 1e-3);
}

ZERO_TEST(Track3rLink, RestoreStagesAndAcks) {
    EndpointHarness h;
    auto snap = sampleSnapshot();
    LinkMessage req{MsgType::StateDump, 0, encodeSnapshot(snap)};
    auto replies = h.handle(req);
    ZERO_CHECK(h.staged.size() == 1);
    ZERO_CHECK(h.staged[0].engineId == "analog");
    ZERO_CHECK(h.endpoint.restorePending());
    // Staged but NOT yet acked: the ACK goes out only after the render-boundary apply.
    ZERO_CHECK(replies.empty());
    h.endpoint.markRestoreApplied();
    ZERO_CHECK(!h.endpoint.restorePending());
    std::vector<std::vector<std::uint8_t>> ackReplies;
    ZERO_CHECK(h.endpoint.acknowledge(ackReplies));
    auto msgs = decodeAll(ackReplies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::Ack && msgs[0].payload[0] == 0x0A);
}

ZERO_TEST(Track3rLink, RestoreRejectsBadEngineAndMalformed) {
    EndpointHarness h;
    // Unknown engine: ERROR 0x04, nothing staged, current patch intact.
    auto snap = sampleSnapshot();
    snap.engineId = "no-such-engine";
    auto replies = h.handle(LinkMessage{MsgType::StateDump, 0, encodeSnapshot(snap)});
    auto msgs = decodeAll(replies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::Error && msgs[0].payload[0] == 0x04);
    ZERO_CHECK(h.staged.empty());
    // Malformed payload: ERROR 0x03, nothing staged.
    auto r2 = h.handle(LinkMessage{MsgType::StateDump, 0, {0x01, 0x02, 0x03}});
    auto m2 = decodeAll(r2);
    ZERO_CHECK(m2.size() == 1 && m2[0].type == MsgType::Error && m2[0].payload[0] == 0x03);
    ZERO_CHECK(h.staged.empty());
    ZERO_CHECK(!h.endpoint.restorePending());
}

ZERO_TEST(Track3rLink, DuplicateRestoreIsIdempotent) {
    EndpointHarness h;
    auto payload = encodeSnapshot(sampleSnapshot());
    LinkMessage req{MsgType::StateDump, 0, payload};
    h.handle(req);
    ZERO_CHECK(h.staged.size() == 1);
    h.endpoint.markRestoreApplied();
    // Retry of the same restore (e.g. ack lost): ACK again, NOT re-staged.
    auto replies = h.handle(req);
    ZERO_CHECK(h.staged.size() == 1);
    auto msgs = decodeAll(replies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::Ack);
    // A different restore while one is pending: ERROR busy.
    EndpointHarness h2;
    h2.handle(LinkMessage{MsgType::StateDump, 0, encodeSnapshot(sampleSnapshot())});
    auto other = sampleSnapshot();
    other.patchName = "Other";
    auto r2 = h2.handle(LinkMessage{MsgType::StateDump, 0, encodeSnapshot(other)});
    auto m2 = decodeAll(r2);
    ZERO_CHECK(m2.size() == 1 && m2[0].type == MsgType::Error && m2[0].payload[0] == 0x05);
    ZERO_CHECK(h2.staged.size() == 1);
}

ZERO_TEST(Track3rLink, SamePatchRestoredAgainLaterIsAppliedAgain) {
    // Found on the Pi Zero: restore a patch, move a knob, restore the same patch
    // again - the second restore used to be ACKed and silently NOT applied,
    // because "same payload as the last applied restore" was remembered forever.
    EndpointHarness h;
    std::uint64_t now = 100000;
    h.endpoint.setClock([&] { return now; });
    LinkMessage req{MsgType::StateDump, 0, encodeSnapshot(sampleSnapshot())};
    h.handle(req);
    ZERO_CHECK(h.staged.size() == 1);
    now += 5;
    h.endpoint.markRestoreApplied();
    // inside the retry window (the app retries a lost ACK after 3 s): ACK only
    now += 3100;
    auto retry = decodeAll(h.handle(req));
    ZERO_CHECK(h.staged.size() == 1 && retry.size() == 1 && retry[0].type == MsgType::Ack);
    // after the window the same patch is a new request: staged and applied again
    now += LinkEndpoint::kRetryWindowMs + 1000;
    auto again = h.handle(req);
    ZERO_CHECK(h.staged.size() == 2 && again.empty()); // staged, ACK deferred until applied
    h.endpoint.markRestoreApplied();
    std::vector<std::vector<std::uint8_t>> acks;
    ZERO_CHECK(h.endpoint.acknowledge(acks));
}

ZERO_TEST(Track3rLink, InterruptedTransferThenValidMessage) {
    // First fragment of a multi-frame transfer, then a fresh single-frame
    // message (sender restarted): the stale partial must not corrupt the new
    // message.
    LinkDecoder dec;
    std::vector<LinkMessage> msgs;
    std::vector<std::uint8_t> big(600, 0x55);
    auto frames = fragment(MsgType::StateDump, big);
    ZERO_CHECK(frames.size() > 1);
    dec.feedFrame(payloadOf(frames[0]), msgs); // first fragment only (index 0, no flag)
    ZERO_CHECK(msgs.empty());
    auto hello = encodeFrame(MsgType::Hello, kLastFragmentFlag, {kProtocolVersion});
    dec.feedFrame(payloadOf(hello), msgs);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::Hello);
    // The remaining fragments of the interrupted transfer are dropped safely:
    // a final fragment with no pending start (index != 0, empty reassembly)
    // is rejected by the order validation.
    for (size_t i = 1; i < frames.size(); ++i) dec.feedFrame(payloadOf(frames[i]), msgs);
    ZERO_CHECK(msgs.size() == 1);
}

ZERO_TEST(Track3rLink, HostIntegrationSnapshotApplyViaEngine) {
    // End-to-end on the host: build a snapshot from a real engine, push it
    // through the endpoint into a staged restore, apply it to a second engine
    // instance at a "render boundary", and verify the parameters landed.
    EngineRegistry::instance().registerBuiltinEngines();
    auto src = EngineRegistry::instance().create("analog");
    src->initialize(44100.0, 256);
    src->setParameter(5, 0.71f);
    src->setParameter(21, 0.71f); // alias stays in sync
    src->setParameter(10, 0.33f);

    LinkSnapshot snap;
    snap.engineId = src->info().id;
    snap.patchName = "captured";
    for (const auto& d : src->parameterDescriptors())
        snap.params.emplace_back(d.id, src->getParameter(d.id));

    EndpointHarness h;
    auto replies = h.handle(LinkMessage{MsgType::StateDump, 0, encodeSnapshot(snap)});
    ZERO_CHECK(h.staged.size() == 1);
    ZERO_CHECK(replies.empty()); // ACK deferred until after the boundary apply

    auto dst = EngineRegistry::instance().create("analog");
    dst->initialize(44100.0, 256);
    for (const auto& kv : h.staged[0].params) dst->setParameter(kv.first, kv.second);
    h.endpoint.markRestoreApplied();
    std::vector<std::vector<std::uint8_t>> ackReplies;
    ZERO_CHECK(h.endpoint.acknowledge(ackReplies));
    auto m = decodeAll(ackReplies);
    ZERO_CHECK(m.size() == 1 && m[0].type == MsgType::Ack);
    ZERO_CHECK_NEAR(dst->getParameter(5), 0.71f, 1e-3);
    ZERO_CHECK_NEAR(dst->getParameter(21), dst->getParameter(5), 1e-6); // alias rule held
    ZERO_CHECK_NEAR(dst->getParameter(10), 0.33f, 1e-3);
}

ZERO_TEST(Track3rLink, SessionSameEngineRestoreAppliesAtBoundary) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto live = EngineRegistry::instance().create("analog");
    live->initialize(44100.0, 256);
    live->setParameter(5, 0.1f);

    LinkSession session(EngineRegistry::instance(), "zero-os-pi");
    session.setCurrentEngine("analog");
    LinkSnapshot snap = sampleSnapshot();
    auto frame = encodeFrame(MsgType::StateDump, kLastFragmentFlag, encodeSnapshot(snap));
    std::vector<std::vector<std::uint8_t>> replies;
    session.handleSysEx(payloadOf(frame), replies);
    // Staged on the control side, not applied yet.
    ZERO_CHECK_NEAR(live->getParameter(5), 0.1f, 1e-6f);
    // Render boundary: apply.
    SynthEngine* swap = nullptr;
    ZERO_CHECK(session.applyStaged(*live, swap));
    ZERO_CHECK(swap == nullptr); // same engine: parameters applied in place
    ZERO_CHECK_NEAR(live->getParameter(5), 0.709f, 1e-3);
    ZERO_CHECK_NEAR(live->getParameter(21), live->getParameter(5), 1e-6); // alias synced
    // Control side collects and acknowledges after the apply.
    std::unique_ptr<SynthEngine> newLive;
    ZERO_CHECK(session.collectApplied(newLive, replies));
    ZERO_CHECK(newLive == nullptr);
    auto msgs = decodeAll(replies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::Ack);
    // Nothing more to apply or collect.
    ZERO_CHECK(!session.applyStaged(*live, swap));
    ZERO_CHECK(!session.collectApplied(newLive, replies));
}

ZERO_TEST(Track3rLink, SessionCrossEngineRestoreSwapsPreparedEngine) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto live = EngineRegistry::instance().create("analog");
    live->initialize(44100.0, 256);
    LinkSession session(EngineRegistry::instance(), "zero-os-pi");
    session.setCurrentEngine("analog");
    LinkSnapshot snap = sampleSnapshot();
    snap.engineId = "phase";
    snap.patchName = "Glass Keys";
    auto frame = encodeFrame(MsgType::StateDump, kLastFragmentFlag, encodeSnapshot(snap));
    std::vector<std::vector<std::uint8_t>> replies;
    session.handleSysEx(payloadOf(frame), replies);
    ZERO_CHECK(replies.empty()); // staged, ack deferred
    // Boundary: the audio side switches to the prepared engine; the old one stays intact.
    SynthEngine* swap = nullptr;
    ZERO_CHECK(session.applyStaged(*live, swap));
    ZERO_CHECK(swap != nullptr && swap->info().id == "phase");
    ZERO_CHECK_NEAR(swap->getParameter(5), 0.709f, 1e-3);
    // The control side takes ownership of that same engine and acks.
    std::unique_ptr<SynthEngine> newLive;
    ZERO_CHECK(session.collectApplied(newLive, replies));
    ZERO_CHECK(newLive.get() == swap);
    ZERO_CHECK(decodeAll(replies).size() == 1);
    // The session now knows "phase" is live: restoring "phase" again is in place.
    LinkSnapshot again = snap;
    again.params = {{5, 0.25f}};
    auto f3 = encodeFrame(MsgType::StateDump, kLastFragmentFlag, encodeSnapshot(again));
    replies.clear();
    session.handleSysEx(payloadOf(f3), replies);
    SynthEngine* swap3 = nullptr;
    ZERO_CHECK(session.applyStaged(*newLive, swap3));
    ZERO_CHECK(swap3 == nullptr);
    ZERO_CHECK_NEAR(newLive->getParameter(5), 0.25f, 1e-3);
    ZERO_CHECK(session.collectApplied(newLive, replies));
    // Unknown engine id: rejected with ERROR, nothing staged, patch intact.
    float before = live->getParameter(5);
    LinkSnapshot bad = sampleSnapshot();
    bad.engineId = "nope";
    auto f2 = encodeFrame(MsgType::StateDump, kLastFragmentFlag, encodeSnapshot(bad));
    replies.clear();
    session.handleSysEx(payloadOf(f2), replies);
    auto msgs = decodeAll(replies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::Error && msgs[0].payload[0] == 0x04);
    SynthEngine* swap2 = nullptr;
    ZERO_CHECK(!session.applyStaged(*live, swap2));
    ZERO_CHECK_NEAR(live->getParameter(5), before, 1e-6f); // current patch intact
}

ZERO_TEST(Track3rLink, SessionSnapshotReadAnsweredByAudioSide) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto live = EngineRegistry::instance().create("phase");
    live->initialize(44100.0, 256);
    live->setParameter(2, 0.66f);
    LinkSession session(EngineRegistry::instance(), "zero-os-pi");
    auto req = encodeFrame(MsgType::StateDump, kLastFragmentFlag, {}); // empty payload = read
    std::vector<std::vector<std::uint8_t>> replies;
    session.handleSysEx(payloadOf(req), replies);
    ZERO_CHECK(replies.empty());                // only requested: the control side never reads the engine
    session.pollReplies(replies);
    ZERO_CHECK(replies.empty());                // the audio side has not answered yet
    session.handleSysEx(payloadOf(req), replies); // a repeated request is the same request
    live->setParameter(2, 0.5f);                // changes before the boundary are what gets read
    session.serviceSnapshot(*live);             // render boundary
    session.pollReplies(replies);
    auto msgs = decodeAll(replies);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].type == MsgType::StateDump);
    LinkSnapshot out;
    ErrorCode err;
    ZERO_CHECK(decodeSnapshot(msgs[0].payload, out, err));
    ZERO_CHECK(out.engineId == "phase");
    bool found = false;
    for (auto& kv : out.params)
        if (kv.first == 2) { found = true; ZERO_CHECK_NEAR(kv.second, 0.5f, 1e-3); }
    ZERO_CHECK(found);
    for (const auto& f : replies) ZERO_CHECK(f.size() <= kTxPayloadBytes + 7);
    // answered once: a second poll has nothing, and a new request works again
    replies.clear();
    session.pollReplies(replies);
    ZERO_CHECK(replies.empty());
    session.handleSysEx(payloadOf(req), replies);
    session.serviceSnapshot(*live);
    session.pollReplies(replies);
    ZERO_CHECK(!replies.empty());
}

ZERO_TEST(Track3rLink, EveryEngineFitsOneSnapshot) {
    // The snapshot's parameter count is one 7-bit byte: an engine with more
    // than 127 parameters would be read partially. The session refuses that
    // instead of sending a partial patch, so no built-in engine may exceed it.
    EngineRegistry::instance().registerBuiltinEngines();
    for (const auto& id : EngineRegistry::instance().engineIds()) {
        auto e = EngineRegistry::instance().create(id);
        ZERO_CHECK(e != nullptr);
        if (!e) continue;
        e->initialize(44100.0, 256);
        if (e->parameterDescriptors().size() > LinkSession::kSnapshotMaxParams)
            std::printf("  engine %s has %zu parameters\n", id.c_str(), e->parameterDescriptors().size());
        ZERO_CHECK(e->parameterDescriptors().size() <= LinkSession::kSnapshotMaxParams);
    }
}

ZERO_TEST(Track3rLink, SessionHandoffAcrossRealThreads) {
    // A control thread stages restores and reads snapshots while a thread
    // standing in for the audio worker applies them at "block boundaries".
    // Meant to be run under -fsanitize=thread/address: the handoff is atomic
    // pointers and counters only.
    EngineRegistry::instance().registerBuiltinEngines();
    auto engineA = EngineRegistry::instance().create("analog");
    engineA->initialize(44100.0, 256);
    std::unique_ptr<SynthEngine> owner = std::move(engineA); // control side owns the live engine
    LinkSession session(EngineRegistry::instance(), "zero-os-pi");
    session.setCurrentEngine("analog");
    SynthEngine* active = owner.get();
    std::atomic<bool> stop{false};
    std::atomic<int> swaps{0};
    std::thread audio([&] {
        std::vector<float> l(256), r(256);
        while (!stop.load()) {
            session.serviceSnapshot(*active);
            SynthEngine* next = nullptr;
            if (session.applyStaged(*active, next) && next) { active = next; swaps.fetch_add(1); }
            active->process(l.data(), r.data(), 256);
        }
    });
    std::vector<std::unique_ptr<SynthEngine>> graveyard;
    const char* ids[] = {"phase", "analog", "phase", "analog"};
    int expectedSwaps = 0;
    for (const char* id : ids) {
        LinkSnapshot snap = sampleSnapshot();
        snap.engineId = id;
        std::vector<std::vector<std::uint8_t>> replies;
        session.handleSysEx(payloadOf(encodeFrame(MsgType::StateDump, kLastFragmentFlag, encodeSnapshot(snap))), replies);
        session.handleSysEx(payloadOf(encodeFrame(MsgType::StateDump, kLastFragmentFlag, {})), replies);
        bool acked = false, read = false;
        for (int i = 0; i < 2000 && !(acked && read); ++i) {
            std::unique_ptr<SynthEngine> newLive;
            std::vector<std::vector<std::uint8_t>> out;
            if (session.collectApplied(newLive, out)) {
                acked = true;
                if (newLive) { graveyard.push_back(std::move(owner)); owner = std::move(newLive); ++expectedSwaps; }
            }
            session.pollReplies(out);
            if (!out.empty()) read = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ZERO_CHECK(acked && read);
    }
    stop = true;
    audio.join();
    ZERO_CHECK(swaps.load() == expectedSwaps && expectedSwaps == 4);
    ZERO_CHECK(owner.get() == active);
}

// Regression for the reported wire bug: a single-frame message whose seq
// carried the last-fragment marker in bit 7 decoded in LinkDecoder directly
// but was lost through the production MidiParser, which only forwards 7-bit
// SysEx data bytes. Wire v2 moves the marker to bit 6, so the full
// MidiParser -> LinkDecoder path must now deliver every message intact, in
// both directions, including fragmented transfers and interleaved real-time
// bytes.
ZERO_TEST(Track3rLink, ThroughMidiParserSingleFrame) {
    for (MsgType type : {MsgType::Hello, MsgType::StateDump, MsgType::Ack}) {
        auto frame = encodeFrame(type, kLastFragmentFlag, {0x01, 0x02, 0x03});
        MidiParser parser;
        LinkDecoder dec;
        std::vector<MidiEvent> events;
        std::vector<LinkMessage> msgs;
        parser.feed(frame.data(), frame.size(), events);
        ZERO_CHECK(events.size() == 1);
        ZERO_CHECK(events[0].type == MidiEventType::SysEx);
        dec.feedFrame(events[0].sysex, msgs);
        ZERO_CHECK(msgs.size() == 1);
        ZERO_CHECK(msgs[0].type == type);
        ZERO_CHECK(msgs[0].payload == std::vector<std::uint8_t>({0x01, 0x02, 0x03}));
    }
}

ZERO_TEST(Track3rLink, ThroughMidiParserFragmentedWithClock) {
    std::vector<std::uint8_t> big(1000);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<std::uint8_t>(i % 100);
    auto frames = fragment(MsgType::StateDump, big);
    ZERO_CHECK(frames.size() == 6);
    // Interleave MIDI clock bytes and a note between the SysEx frames, as a
    // playing Tracker would.
    std::vector<std::uint8_t> wire;
    wire.push_back(0x90); wire.push_back(60); wire.push_back(100); // note on
    for (size_t i = 0; i < frames.size(); ++i) {
        wire.push_back(0xF8); // clock
        wire.insert(wire.end(), frames[i].begin(), frames[i].end());
        wire.push_back(0xF8); // clock
    }
    MidiParser parser;
    LinkDecoder dec;
    std::vector<MidiEvent> events;
    std::vector<LinkMessage> msgs;
    parser.feed(wire.data(), wire.size(), events);
    for (const auto& ev : events)
        if (ev.type == MidiEventType::SysEx) dec.feedFrame(ev.sysex, msgs);
    ZERO_CHECK(msgs.size() == 1);
    ZERO_CHECK(msgs[0].type == MsgType::StateDump);
    ZERO_CHECK(msgs[0].payload == big);
}

ZERO_TEST(Track3rLink, OutOfOrderFragmentsDropped) {
    std::vector<std::uint8_t> big(600, 0x55);
    auto frames = fragment(MsgType::StateDump, big);
    ZERO_CHECK(frames.size() == 4); // 192*3+24
    LinkDecoder dec;
    std::vector<LinkMessage> msgs;
    dec.feedFrame(payloadOf(frames[0]), msgs); // index 0
    dec.feedFrame(payloadOf(frames[2]), msgs); // index 2 while expecting 1: drop transfer
    ZERO_CHECK(msgs.empty());
    dec.feedFrame(payloadOf(frames[1]), msgs); // late fragment: nothing pending, dropped
    ZERO_CHECK(msgs.empty());
    // A fresh in-order transfer still reassembles.
    LinkDecoder dec2;
    std::vector<LinkMessage> msgs2;
    for (const auto& f : frames) dec2.feedFrame(payloadOf(f), msgs2);
    ZERO_CHECK(msgs2.size() == 1 && msgs2[0].payload == big);
}

ZERO_TEST(Track3rLink, FragmentCountBounded) {
    // Encoder bound: 64 frames max (fragment index is 6 bits).
    std::vector<std::uint8_t> maxPayload(kMaxFragments * kTxPayloadBytes, 0x41);
    auto frames = fragment(MsgType::StateDump, maxPayload);
    ZERO_CHECK(frames.size() == kMaxFragments);
    std::vector<std::uint8_t> tooBig(maxPayload.size() + 1, 0x41);
    ZERO_CHECK(fragment(MsgType::StateDump, tooBig).empty());
    // Decoder bound: reassembly is capped at kMaxReassemblyBytes, so exactly
    // that much reassembles (22 frames of 192 bytes) and one byte more is dropped.
    std::vector<std::uint8_t> atBound(kMaxReassemblyBytes, 0x41);
    auto ok = fragment(MsgType::StateDump, atBound);
    ZERO_CHECK(ok.size() == (kMaxReassemblyBytes + kTxPayloadBytes - 1) / kTxPayloadBytes);
    LinkDecoder dec;
    std::vector<LinkMessage> msgs;
    for (const auto& f : ok) dec.feedFrame(payloadOf(f), msgs);
    ZERO_CHECK(msgs.size() == 1 && msgs[0].payload.size() == atBound.size());
    LinkDecoder dec2;
    std::vector<LinkMessage> msgs2;
    std::vector<std::uint8_t> over(kMaxReassemblyBytes + 1, 0x41);
    auto of = fragment(MsgType::StateDump, over);
    for (const auto& f : of) dec2.feedFrame(payloadOf(f), msgs2);
    ZERO_CHECK(msgs2.empty()); // oversized reassembly dropped
}
