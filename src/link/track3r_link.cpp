#include "link/track3r_link.h"

#include <cstring>

namespace zero::link {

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
    if (payload.size() > kMaxFragments * kMaxPayloadBytes) return {};
    std::vector<std::vector<std::uint8_t>> frames;
    std::size_t off = 0;
    std::uint8_t seq = 0;
    do {
        std::size_t take = std::min(kMaxPayloadBytes, payload.size() - off);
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

void LinkEndpoint::markRestoreApplied() {
    if (restorePending_) {
        restorePending_ = false;
        lastRestoreApplied_ = true;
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
        if (h == lastRestoreHash_ && (restorePending_ || lastRestoreApplied_)) {
            // Retry of the same restore (pending or already applied): ACK
            // immediately, never stage/apply it twice.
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
                    // Control side, off the audio thread: stage the snapshot.
                    // If it targets a different engine, prepare the replacement
                    // now (create + initialize + apply); the audio thread only
                    // swaps pointers at the render boundary. Returning false
                    // leaves the current patch intact.
                    staged_ = snap;
                    stagedEngine_.reset();
                    if (snap.engineId != currentEngineId_) {
                        auto e = registry_.create(snap.engineId);
                        if (!e || !e->initialize(sampleRate_, maxBlockSize_)) return false;
                        for (const auto& kv : snap.params) e->setParameter(kv.first, kv.second);
                        stagedEngine_ = std::move(e);
                    }
                    hasStaged_ = true;
                    return true;
                }) {}

void LinkSession::handleSysEx(const std::vector<std::uint8_t>& payload, const SynthEngine* current,
                              std::vector<std::vector<std::uint8_t>>& outReplies) {
    if (current) currentEngineId_ = current->info().id;
    std::vector<LinkMessage> msgs;
    decoder_.feedFrame(payload, msgs);
    for (const auto& m : msgs) {
        if (m.type == MsgType::StateDump && m.payload.empty() && current) {
            // bounded snapshot read of the current engine + patch
            LinkSnapshot snap;
            snap.version = 1;
            snap.engineId = current->info().id;
            snap.patchName = "(live)";
            for (const auto& d : current->parameterDescriptors())
                snap.params.emplace_back(d.id, current->getParameter(d.id));
            auto frames = fragment(MsgType::StateDump, encodeSnapshot(snap));
            for (auto& f : frames) outReplies.push_back(std::move(f));
            continue;
        }
        endpoint_.handle(m, outReplies);
    }
}

bool LinkSession::applyStaged(SynthEngine& current, std::unique_ptr<SynthEngine>& outNewEngine) {
    if (!hasStaged_) return false;
    hasStaged_ = false;
    if (stagedEngine_) {
        outNewEngine = std::move(stagedEngine_); // caller swaps + retires old off-thread
    } else if (staged_.engineId == current.info().id) {
        for (const auto& kv : staged_.params) current.setParameter(kv.first, kv.second);
    } else {
        return false; // mismatched engine and no prepared replacement: leave patch intact
    }
    staged_ = LinkSnapshot{};
    return true;
}

} // namespace zero::link
