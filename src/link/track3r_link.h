// ZERO-OS — TRACK3R LINK protocol endpoint (minimal slice, see
// docs/TRACK3R_LINK_PROTOCOL.md). SysEx framing F0 0x7D 'Z' 'L' <type> <seq>
// <payload…> F7. Wire format v2: every byte between F0 and F7 is 7-bit
// (MIDI SysEx data bytes carry no high bit), so the seq byte packs the
// fragment index in bits 0–5 and the last-fragment marker in bit 6; bit 7
// is always 0 and any frame carrying it is invalid. Implements discovery
// (HELLO), bounded snapshot read and restore (STATE_DUMP, fragmented),
// explicit ACK and ERROR. Parsing/serialization never touches the audio
// thread; the host applies staged restores at render boundaries and
// acknowledges after the swap.
#pragma once

#include "core/engine.h"
#include "core/engine_registry.h"
#include "core/parameter.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace zero::link {

constexpr std::uint8_t kManufacturerId = 0x7D; // non-commercial/experimental
constexpr std::uint8_t kProtocolVersion = 2;   // wire format v2 (7-bit-safe seq)
constexpr std::size_t kMaxPayloadBytes = 256;  // largest 7-bit payload a decoder accepts per frame
// Largest payload this side EMITS per frame. TRACK3R-OS drops SysEx frames of
// 255+ bytes silently on USB-in (reported by the Tracker-side session), so
// every outgoing frame stays well under 250 bytes on the wire (192 + 7).
constexpr std::size_t kTxPayloadBytes = 192;
constexpr std::size_t kMaxReassemblyBytes = 4096; // bounded fragmented-transfer buffer
// seq byte layout (all 7-bit): bit 6 = last-fragment flag, bits 0–5 = fragment
// index (0..63). Bit 7 is reserved and must be 0 on the wire.
constexpr std::uint8_t kLastFragmentFlag = 0x40;
constexpr std::uint8_t kFragmentIndexMask = 0x3F;
constexpr std::uint8_t kMaxFragments = kFragmentIndexMask + 1; // 64 frames max

enum class MsgType : std::uint8_t {
    Hello = 0x01,
    StateDump = 0x0A,
    Ack = 0x0C,   // explicit acknowledgement (acked type echoed in payload)
    Error = 0x7F,
};

enum class ErrorCode : std::uint8_t {
    InvalidMessage = 0x01,
    VersionMismatch = 0x02,
    InvalidSnapshot = 0x03,
    UnknownEngine = 0x04,
    Busy = 0x05,
    Internal = 0x06,
};

struct LinkMessage {
    MsgType type = MsgType::Hello;
    std::uint8_t seq = 0;
    std::vector<std::uint8_t> payload; // 7-bit bytes (< 0x80)
};

// A versioned patch snapshot: stable engine id, patch name, and normalized
// parameter values keyed by stable parameter id (the ZERO-OS preset model).
struct LinkSnapshot {
    std::uint8_t version = 1;
    std::string engineId;
    std::string patchName;
    std::vector<std::pair<ParameterId, float>> params; // normalized 0..1
};

// --- framing codec ---------------------------------------------------------

// Full SysEx frame (F0 … F7) for a single message. Payload must be <= 256
// bytes and all < 0x80, and seq must be 7-bit (bit 7 clear); returns empty
// on violation.
std::vector<std::uint8_t> encodeFrame(MsgType type, std::uint8_t seq,
                                      const std::vector<std::uint8_t>& payload);

// Split a long payload into fragmented frames (seq = index | kLastFragmentFlag
// on the last one, index in bits 0–5). Single-frame payloads produce one frame
// with seq kLastFragmentFlag. Returns an empty vector when the payload exceeds
// kMaxFragments * kTxPayloadBytes.
std::vector<std::vector<std::uint8_t>> fragment(MsgType type,
                                                 const std::vector<std::uint8_t>& payload);

// --- snapshot codec (all bytes < 0x80) --------------------------------------
// Layout: u8 version | u8 engineLen + bytes | u8 nameLen + bytes | u8 count |
// per param: u16 id (3x7-bit LE) + u16 value 0..16384 (3x7-bit LE).
std::vector<std::uint8_t> encodeSnapshot(const LinkSnapshot& snap);
bool decodeSnapshot(const std::vector<std::uint8_t>& bytes, LinkSnapshot& out, ErrorCode& err);

// --- decoder with fragmentation reassembly ----------------------------------
// The MIDI parser delivers one complete SysEx per MidiEvent::sysex (without
// F0/F7): feed each event's payload to feedFrame(). Complete logical messages
// (after reassembly of fragmented transfers) are appended to `out`. A raw
// byte-stream feed() with F0/F7 framing is also provided for tests.
class LinkDecoder {
public:
    // One call per received SysEx payload (starts at the manufacturer id).
    void feedFrame(const std::uint8_t* data, std::size_t n, std::vector<LinkMessage>& out);
    void feedFrame(const std::vector<std::uint8_t>& payload, std::vector<LinkMessage>& out) {
        feedFrame(payload.data(), payload.size(), out);
    }
    // Raw byte stream including F0 … F7 framing.
    void feed(const std::uint8_t* data, std::size_t n, std::vector<LinkMessage>& out);
    void feed(const std::vector<std::uint8_t>& bytes, std::vector<LinkMessage>& out) {
        feed(bytes.data(), bytes.size(), out);
    }
    void reset();

private:
    std::vector<std::uint8_t> reassembly_; // accumulated fragmented payload
    std::uint8_t reassemblyType_ = 0;
    std::uint8_t expectedFragment_ = 0; // next expected fragment index, for order validation
    // raw-stream state
    std::vector<std::uint8_t> msg_;
    bool inMessage_ = false;
};

// --- endpoint ----------------------------------------------------------------
// Host-agnostic handler. `snapshotProvider` reads the current engine (called
// on the control side), `engineExists` validates snapshot engine ids, and
// `stageRestore` validates + stages a snapshot for application at the next
// render boundary (called on the control side, never the audio thread).
// Replies are complete SysEx frames appended to `outReplies`.
class LinkEndpoint {
public:
    using SnapshotProvider = std::function<LinkSnapshot()>;
    using EngineExists = std::function<bool(const std::string&)>;
    // Returns false if the snapshot is invalid or a restore is already
    // pending; on success the host must apply it at a render boundary and
    // then call markRestoreApplied().
    using RestoreStager = std::function<bool(const LinkSnapshot&)>;

    LinkEndpoint(std::string deviceId, SnapshotProvider snapshotProvider,
                 EngineExists engineExists, RestoreStager stageRestore);

    // Handle one logical (reassembled) message; appends reply frames.
    // A valid restore is staged but NOT acked here: the host applies it at a
    // render boundary, calls markRestoreApplied(), then acknowledge() to send
    // the ACK after the swap. A retried identical restore (pending or already
    // applied) is ACKed immediately without staging again.
    void handle(const LinkMessage& msg, std::vector<std::vector<std::uint8_t>>& outReplies);

    // Called by the host after the staged restore was applied at a render
    // boundary; lets a retried identical restore be ACKed without re-applying.
    void markRestoreApplied();
    // Emits the deferred ACK for a restore that was applied. Returns false if
    // there is nothing to acknowledge.
    bool acknowledge(std::vector<std::vector<std::uint8_t>>& outReplies);
    bool restorePending() const { return restorePending_; }

    static std::vector<std::uint8_t> ackFrame(MsgType acked);
    static std::vector<std::uint8_t> errorFrame(ErrorCode code, const std::string& message);

private:
    std::string deviceId_;
    SnapshotProvider snapshotProvider_;
    EngineExists engineExists_;
    RestoreStager stageRestore_;
    bool restorePending_ = false;
    std::uint64_t lastRestoreHash_ = 0;
    bool lastRestoreApplied_ = false;
};

// Host-side session: ties the endpoint to the engine registry and owns the
// staged restore. Control side: handleSysEx(). Audio side (render boundary):
// applyStaged() swaps in a prepared engine or applies parameters to the live
// one; the host then calls markRestoreApplied()/acknowledge().
class LinkSession {
public:
    LinkSession(EngineRegistry& registry, std::string deviceId, double sampleRate = 44100.0,
                unsigned int maxBlockSize = 256);

    // Control side: one received SysEx payload (as in MidiEvent::sysex).
    void handleSysEx(const std::vector<std::uint8_t>& payload, const SynthEngine* current,
                     std::vector<std::vector<std::uint8_t>>& outReplies);

    // Render boundary: applies a staged restore. If the snapshot targets a
    // different engine, a fully prepared replacement is moved into
    // `outNewEngine` (caller swaps and retires the old engine off the audio
    // thread); otherwise the parameters are applied to `current` directly.
    // Returns true when a restore was applied.
    bool applyStaged(SynthEngine& current, std::unique_ptr<SynthEngine>& outNewEngine);

    LinkEndpoint& endpoint() { return endpoint_; }

private:
    EngineRegistry& registry_;
    double sampleRate_;
    unsigned int maxBlockSize_;
    LinkDecoder decoder_;
    LinkEndpoint endpoint_;
    LinkSnapshot staged_;
    std::unique_ptr<SynthEngine> stagedEngine_; // prepared off the audio thread
    bool hasStaged_ = false;
    std::string currentEngineId_;
};

} // namespace zero::link
