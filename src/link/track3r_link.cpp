#include "link/track3r_link.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace zero::link {

namespace {
// Writes a snapshot into an engine. Parameters the snapshot does not carry
// (saved by an older version) go to their defaults. No allocation: the same
// function runs on the control and on the audio thread.
void applySnapshotParams(const LinkSnapshot& snap, SynthEngine& engine) {
    for (const ParameterDescriptor& d : engine.parameterDescriptors()) {
        bool present = false;
        for (const auto& kv : snap.params)
            if (kv.first == d.id) { present = true; break; }
        if (!present) engine.setParameter(d.id, mapRealToNormalized(d, d.defaultValue));
    }
    for (const auto& kv : snap.params) engine.setParameter(kv.first, kv.second);
}
} // namespace

namespace {

// FNV-1a over the payload, for idempotent-restore detection.
std::uint64_t hashPayload(const std::vector<std::uint8_t>& p) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::uint8_t b : p) {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

void packU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0x7F));
    out.push_back(static_cast<std::uint8_t>((v >> 7) & 0x7F));
    out.push_back(static_cast<std::uint8_t>((v >> 14) & 0x7F));
}

bool unpackU16(const std::uint8_t* p, std::uint16_t& v) {
    if (p[0] & 0x80 || p[1] & 0x80 || p[2] & 0x80) return false;
    v = static_cast<std::uint16_t>(p[0] | (p[1] << 7) | (p[2] << 14));
    return true;
}

void pushString(std::vector<std::uint8_t>& out, const std::string& s) {
    out.push_back(static_cast<std::uint8_t>(s.size() > 127 ? 127 : s.size()));
    for (char c : s.substr(0, 127))
        out.push_back(static_cast<std::uint8_t>(c) & 0x7F);
}

} // namespace

// --- framing codec -----------------------------------------------------------

std::vector<std::uint8_t> encodeFrame(MsgType type, std::uint8_t seq,
                                      const std::vector<std::uint8_t>& payload) {
    if (payload.size() > kMaxPayloadBytes) return {};
    if (seq & 0x80) return {}; // seq must be a 7-bit byte on the wire
    for (std::uint8_t b : payload)
        if (b & 0x80) return {};
    std::vector<std::uint8_t> f;
    f.reserve(payload.size() + 7);
    f.push_back(0xF0);
    f.push_back(kManufacturerId);
    f.push_back(static_cast<std::uint8_t>('Z'));
    f.push_back(static_cast<std::uint8_t>('L'));
    f.push_back(static_cast<std::uint8_t>(type));
    f.push_back(seq);
    f.insert(f.end(), payload.begin(), payload.end());
    f.push_back(0xF7);
    return f;
}

std::vector<std::vector<std::uint8_t>> fragment(MsgType type,
                                                 const std::vector<std::uint8_t>& payload) {
    // The last frame always carries kLastFragmentFlag — including a
    // single-frame message (seq = kLastFragmentFlag) — so the decoder can
    // tell complete messages apart from the first fragment of a multi-frame
    // transfer. The fragment index lives in bits 0–5, so a transfer is
    // capped at kMaxFragments frames.
    if (payload.size() > kMaxFragments * kTxPayloadBytes) return {};
    std::vector<std::vector<std::uint8_t>> frames;
    std::size_t off = 0;
    std::uint8_t seq = 0;
    do {
        std::size_t take = std::min(kTxPayloadBytes, payload.size() - off);
        bool last = (off + take == payload.size());
        std::vector<std::uint8_t> chunk(payload.begin() + off, payload.begin() + off + take);
        frames.push_back(encodeFrame(type, static_cast<std::uint8_t>(seq | (last ? kLastFragmentFlag : 0)), chunk));
        off += take;
        ++seq;
    } while (off < payload.size());
    return frames;
}

// --- snapshot codec ----------------------------------------------------------

std::vector<std::uint8_t> encodeSnapshot(const LinkSnapshot& snap) {
    std::vector<std::uint8_t> b;
    b.push_back(snap.version);
    pushString(b, snap.engineId);
    pushString(b, snap.patchName);
    b.push_back(static_cast<std::uint8_t>(snap.params.size() > 127 ? 127 : snap.params.size()));
    for (const auto& kv : snap.params) {
        packU16(b, static_cast<std::uint16_t>(kv.first & 0xFFFF));
        float v = kv.second < 0.0f ? 0.0f : (kv.second > 1.0f ? 1.0f : kv.second);
        packU16(b, static_cast<std::uint16_t>(v * 16384.0f + 0.5f));
    }
    return b;
}

bool decodeSnapshot(const std::vector<std::uint8_t>& b, LinkSnapshot& out, ErrorCode& err) {
    auto bad = [&](ErrorCode c) { err = c; return false; };
    if (b.size() < 4) return bad(ErrorCode::InvalidSnapshot);
    for (std::uint8_t x : b)
        if (x & 0x80) return bad(ErrorCode::InvalidSnapshot);
    std::size_t i = 0;
    out.version = b[i++];
    if (out.version != 1) return bad(ErrorCode::InvalidSnapshot);
    auto readString = [&](std::string& s) -> bool {
        if (i >= b.size()) return false;
        std::uint8_t len = b[i++];
        if (i + len > b.size()) return false;
        s.assign(reinterpret_cast<const char*>(b.data() + i), len);
        i += len;
        return true;
    };
    if (!readString(out.engineId)) return bad(ErrorCode::InvalidSnapshot);
    if (!readString(out.patchName)) return bad(ErrorCode::InvalidSnapshot);
    if (out.engineId.empty()) return bad(ErrorCode::InvalidSnapshot);
    if (i >= b.size()) return bad(ErrorCode::InvalidSnapshot);
    std::uint8_t count = b[i++];
    if (b.size() - i != static_cast<std::size_t>(count) * 6) return bad(ErrorCode::InvalidSnapshot);
    out.params.clear();
    for (std::uint8_t k = 0; k < count; ++k) {
        std::uint16_t id, val;
        if (!unpackU16(b.data() + i, id)) return bad(ErrorCode::InvalidSnapshot);
        if (!unpackU16(b.data() + i + 3, val)) return bad(ErrorCode::InvalidSnapshot);
        i += 6;
        out.params.emplace_back(static_cast<ParameterId>(id), val / 16384.0f);
    }
    return true;
}

// --- decoder -----------------------------------------------------------------

void LinkDecoder::reset() {
    msg_.clear();
    reassembly_.clear();
    reassemblyType_ = 0;
    expectedFragment_ = 0;
    inMessage_ = false;
}

void LinkDecoder::feedFrame(const std::uint8_t* data, std::size_t n, std::vector<LinkMessage>& out) {
    // One complete SysEx payload (no F0/F7): header + seq + 7-bit payload.
    // Wire v2: every byte here is 7-bit, including seq (bit 6 = last-fragment
    // flag, bits 0–5 = fragment index, bit 7 always 0).
    if (n < 5 || n - 5 > kMaxPayloadBytes) return; // too short / oversized frame
    if (data[0] != kManufacturerId || data[1] != 'Z' || data[2] != 'L') return; // not ours
    if (data[3] & 0x80) return; // type must be 7-bit
    std::uint8_t seq = data[4];
    if (seq & 0x80) { reassembly_.clear(); expectedFragment_ = 0; return; } // reserved bit set: drop transfer
    for (std::size_t i = 5; i < n; ++i)
        if (data[i] & 0x80) { reassembly_.clear(); expectedFragment_ = 0; return; } // invalid 7-bit payload: drop transfer
    MsgType type = static_cast<MsgType>(data[3]);
    const std::uint8_t index = static_cast<std::uint8_t>(seq & kFragmentIndexMask);
    const bool last = (seq & kLastFragmentFlag) != 0;
    std::vector<std::uint8_t> payload(data + 5, data + n);
    if (last && index == 0) {
        // single-frame message; also restarts any stale interrupted transfer
        reassembly_.clear();
        expectedFragment_ = 0;
        out.push_back(LinkMessage{type, 0, std::move(payload)});
        return;
    }
    if (reassembly_.empty()) {
        // first fragment of a multi-frame transfer must have index 0
        if (!last && index != 0) return;
        if (last) return; // final fragment with index != 0 but nothing pending
        reassemblyType_ = data[3];
        expectedFragment_ = 1;
    } else if (index != expectedFragment_) {
        // out-of-order or repeated fragment: drop the whole transfer
        reassembly_.clear();
        expectedFragment_ = 0;
        return;
    }
    if (reassembly_.size() + payload.size() > kMaxReassemblyBytes) {
        reassembly_.clear();
        expectedFragment_ = 0;
        return; // oversized transfer: drop
    }
    reassembly_.insert(reassembly_.end(), payload.begin(), payload.end());
    if (last) {
        out.push_back(LinkMessage{static_cast<MsgType>(reassemblyType_), index, std::move(reassembly_)});
        reassembly_.clear();
        expectedFragment_ = 0;
    } else {
        expectedFragment_ = static_cast<std::uint8_t>(index + 1);
    }
}

void LinkDecoder::feed(const std::uint8_t* data, std::size_t n, std::vector<LinkMessage>& out) {
    for (std::size_t k = 0; k < n; ++k) {
        std::uint8_t byte = data[k];
        if (!inMessage_) {
            if (byte == 0xF0) {
                inMessage_ = true;
                msg_.clear();
            }
            continue;
        }
        if (byte == 0xF7) { // end of SysEx: hand the payload to feedFrame
            inMessage_ = false;
            feedFrame(msg_.data(), msg_.size(), out);
            msg_.clear();
            continue;
        }
        if (byte == 0xF0) { msg_.clear(); continue; } // restart
        if (byte & 0x80) {
            // Wire v2 keeps every SysEx data byte 7-bit; any status byte
            // inside a frame (including bit 7 in the seq position) aborts it.
            inMessage_ = false;
            msg_.clear();
            reassembly_.clear();
            expectedFragment_ = 0;
            continue;
        }
        msg_.push_back(byte);
        if (msg_.size() > kMaxPayloadBytes + 8) { // runaway frame: drop
            inMessage_ = false;
            msg_.clear();
            reassembly_.clear();
            expectedFragment_ = 0;
        }
    }
}

// --- endpoint ----------------------------------------------------------------

LinkEndpoint::LinkEndpoint(std::string deviceId, SnapshotProvider snapshotProvider,
                           EngineExists engineExists, RestoreStager stageRestore)
    : deviceId_(std::move(deviceId)), snapshotProvider_(std::move(snapshotProvider)),
      engineExists_(std::move(engineExists)), stageRestore_(std::move(stageRestore)) {}

std::vector<std::uint8_t> LinkEndpoint::ackFrame(MsgType acked) {
    return encodeFrame(MsgType::Ack, kLastFragmentFlag, {static_cast<std::uint8_t>(acked)});
}

std::vector<std::uint8_t> LinkEndpoint::errorFrame(ErrorCode code, const std::string& message) {
    std::vector<std::uint8_t> p;
    p.push_back(static_cast<std::uint8_t>(code));
    pushString(p, message);
    return encodeFrame(MsgType::Error, kLastFragmentFlag, p);
}

std::uint64_t LinkEndpoint::nowMs() const {
    if (clock_) return clock_();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch()).count());
}

void LinkEndpoint::abortRestore() {
    restorePending_ = false;
    lastRestoreApplied_ = false;
    lastRestoreHash_ = 0;
}

void LinkEndpoint::markRestoreApplied() {
    if (restorePending_) {
        restorePending_ = false;
        lastRestoreApplied_ = true;
        lastRestoreAppliedAtMs_ = nowMs();
    }
}

bool LinkEndpoint::acknowledge(std::vector<std::vector<std::uint8_t>>& outReplies) {
    if (!lastRestoreApplied_) return false;
    outReplies.push_back(ackFrame(MsgType::StateDump));
    return true;
}

void LinkEndpoint::handle(const LinkMessage& msg, std::vector<std::vector<std::uint8_t>>& outReplies) {
    switch (msg.type) {
    case MsgType::Hello: {
        // payload: u8 version | u8 idLen + id bytes
        if (msg.payload.size() < 2) {
            outReplies.push_back(errorFrame(ErrorCode::InvalidMessage, "bad HELLO"));
            return;
        }
        std::uint8_t theirVersion = msg.payload[0];
        if (theirVersion != kProtocolVersion) {
            outReplies.push_back(errorFrame(ErrorCode::VersionMismatch, "protocol version mismatch"));
            return;
        }
        std::vector<std::uint8_t> p;
        p.push_back(kProtocolVersion);
        pushString(p, deviceId_);
        outReplies.push_back(encodeFrame(MsgType::Hello, kLastFragmentFlag, p));
        return;
    }
    case MsgType::StateDump: {
        if (msg.payload.empty()) {
            // bounded snapshot read: current engine + patch
            if (!snapshotProvider_) {
                outReplies.push_back(errorFrame(ErrorCode::Internal, "no snapshot provider"));
                return;
            }
            LinkSnapshot snap = snapshotProvider_();
            auto frames = fragment(MsgType::StateDump, encodeSnapshot(snap));
            for (auto& f : frames) outReplies.push_back(std::move(f));
            return;
        }
        // restore request
        LinkSnapshot snap;
        ErrorCode err;
        if (!decodeSnapshot(msg.payload, snap, err)) {
            outReplies.push_back(errorFrame(err, "malformed snapshot"));
            return; // current patch untouched
        }
        if (engineExists_ && !engineExists_(snap.engineId)) {
            outReplies.push_back(errorFrame(ErrorCode::UnknownEngine, "unknown engine '" + snap.engineId + "'"));
            return;
        }
        std::uint64_t h = hashPayload(msg.payload);
        const bool recentlyApplied =
            lastRestoreApplied_ && nowMs() - lastRestoreAppliedAtMs_ <= kRetryWindowMs;
        if (h == lastRestoreHash_ && (restorePending_ || recentlyApplied)) {
            // Retry of the same restore (pending, or applied moments ago and its
            // ACK lost): ACK immediately, never stage/apply it twice. Outside
            // that window the same patch is a new request and is applied again.
            outReplies.push_back(ackFrame(MsgType::StateDump));
            return;
        }
        if (restorePending_) {
            outReplies.push_back(errorFrame(ErrorCode::Busy, "restore already pending"));
            return;
        }
        if (!stageRestore_ || !stageRestore_(snap)) {
            outReplies.push_back(errorFrame(ErrorCode::InvalidSnapshot, "snapshot rejected by host"));
            return; // current patch intact
        }
        restorePending_ = true;
        lastRestoreHash_ = h;
        lastRestoreApplied_ = false;
        // No ACK yet: the host applies the staged restore at a render boundary
        // and then calls markRestoreApplied() + acknowledge().
        return;
    }
    default:
        outReplies.push_back(errorFrame(ErrorCode::InvalidMessage, "unknown message type"));
        return;
    }
}

// --- host session --------------------------------------------------------------

LinkSession::LinkSession(EngineRegistry& registry, std::string deviceId, double sampleRate,
                         unsigned int maxBlockSize)
    : registry_(registry), sampleRate_(sampleRate), maxBlockSize_(maxBlockSize),
      endpoint_(std::move(deviceId),
                nullptr,
                [this](const std::string& id) { return registry_.has(id); },
                [this](const LinkSnapshot& snap) {
                    // Control side, off the audio thread: prepare and publish.
                    // If the snapshot targets a different engine, the
                    // replacement is created, initialized and given its
                    // parameters here; the audio thread only takes the
                    // finished object. Returning false leaves the current
                    // patch intact.
                    auto st = std::make_unique<Staged>();
                    st->snapshot = snap;
                    if (snap.engineId != currentEngineId_) {
                        auto e = registry_.create(snap.engineId);
                        if (!e || !e->initialize(sampleRate_, maxBlockSize_)) return false;
                        applySnapshotParams(snap, *e);
                        st->engine = std::move(e);
                    }
                    // The endpoint refuses a second restore while one is
                    // pending, so the slot is empty here; if it is not, keep
                    // the older one rather than free it under the audio thread.
                    Staged* expected = nullptr;
                    if (!staged_.compare_exchange_strong(expected, st.get(), std::memory_order_release,
                                                         std::memory_order_relaxed))
                        return false;
                    st.release();
                    return true;
                }) {
    slot_.engineId[0] = 0;
}

LinkSession::~LinkSession() {
    // Both threads are stopped by now (the daemon joins the audio thread first).
    delete staged_.exchange(nullptr);
    delete applied_.exchange(nullptr);
}

void LinkSession::handleSysEx(const std::vector<std::uint8_t>& payload,
                              std::vector<std::vector<std::uint8_t>>& outReplies) {
    std::vector<LinkMessage> msgs;
    decoder_.feedFrame(payload, msgs);
    for (const auto& m : msgs) {
        if (m.type == MsgType::StateDump && m.payload.empty()) {
            // Bounded snapshot read: ask the audio thread for the live values.
            // A repeated request while one is outstanding is the same request.
            if (snapWaitingFor_ == 0) {
                std::uint32_t id = snapRequested_.load(std::memory_order_relaxed) + 1;
                if (id == 0) id = 1;
                snapWaitingFor_ = id;
                snapRequested_.store(id, std::memory_order_release);
            }
            continue;
        }
        endpoint_.handle(m, outReplies);
    }
}

void LinkSession::serviceSnapshot(const SynthEngine& current) {
    const std::uint32_t req = snapRequested_.load(std::memory_order_acquire);
    if (req == snapServed_.load(std::memory_order_relaxed)) return;
    const std::string& id = current.info().id;
    std::size_t n = std::min(id.size(), sizeof(slot_.engineId) - 1);
    for (std::size_t i = 0; i < n; ++i) slot_.engineId[i] = id[i];
    slot_.engineId[n] = 0;
    slot_.count = 0;
    slot_.truncated = false;
    for (const auto& d : current.parameterDescriptors()) {
        if (slot_.count >= kSnapshotMaxParams) { slot_.truncated = true; break; }
        slot_.ids[slot_.count] = d.id;
        slot_.values[slot_.count] = current.getParameter(d.id);
        ++slot_.count;
    }
    snapServed_.store(req, std::memory_order_release);
}

void LinkSession::pollReplies(std::vector<std::vector<std::uint8_t>>& outReplies) {
    if (snapWaitingFor_ == 0) return;
    if (snapServed_.load(std::memory_order_acquire) != snapWaitingFor_) return;
    snapWaitingFor_ = 0;
    if (slot_.truncated) {
        // Never send a partial patch as if it were complete.
        snapshotsTruncated_.fetch_add(1, std::memory_order_relaxed);
        outReplies.push_back(LinkEndpoint::errorFrame(ErrorCode::Internal, "too many parameters"));
        return;
    }
    LinkSnapshot snap;
    snap.version = 1;
    snap.engineId = slot_.engineId;
    snap.patchName = "(live)";
    for (std::uint32_t i = 0; i < slot_.count; ++i) snap.params.emplace_back(slot_.ids[i], slot_.values[i]);
    for (auto& f : fragment(MsgType::StateDump, encodeSnapshot(snap))) outReplies.push_back(std::move(f));
}

bool LinkSession::applyStaged(SynthEngine& current, SynthEngine*& swapTo) {
    Staged* st = staged_.exchange(nullptr, std::memory_order_acquire);
    if (!st) return false;
    if (st->engine) {
        swapTo = st->engine.get();
    } else if (st->snapshot.engineId == current.info().id) {
        applySnapshotParams(st->snapshot, current);
    } else {
        st->failed = true; // mismatched engine and no prepared replacement: patch left intact
    }
    // Hand the object back; the control thread frees it. The slot is empty
    // unless the control thread has not collected the previous one, which the
    // endpoint's single pending restore rules out.
    const bool ok = !st->failed; // read before the handoff: the control thread may free `st` at once
    applied_.store(st, std::memory_order_release);
    return ok;
}

bool LinkSession::collectApplied(std::unique_ptr<SynthEngine>& newLive,
                                 std::vector<std::vector<std::uint8_t>>& outReplies) {
    std::unique_ptr<Staged> st(applied_.exchange(nullptr, std::memory_order_acquire));
    if (!st) return false;
    if (st->failed) {
        endpoint_.abortRestore();
        outReplies.push_back(LinkEndpoint::errorFrame(ErrorCode::Internal, "restore could not be applied"));
        return false;
    }
    if (st->engine) {
        currentEngineId_ = st->snapshot.engineId;
        newLive = std::move(st->engine);
    }
    endpoint_.markRestoreApplied();
    endpoint_.acknowledge(outReplies);
    return true;
}

} // namespace zero::link
