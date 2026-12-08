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

#include <atomic>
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
    // The staged restore could not be applied: forget it so a retry is staged
    // again instead of being refused as Busy or ACKed as already applied.
    void abortRestore();

    // A retried restore is ACKed without applying it again only for this long
    // after it was applied (the Tracker app retries a lost ACK after 3 s).
    // Later, the same patch sent again is a new request: the player may have
    // moved a knob since, and must get the patch back.
    static constexpr std::uint64_t kRetryWindowMs = 4000;
    // Test hook: replaces the monotonic millisecond clock.
    void setClock(std::function<std::uint64_t()> clock) { clock_ = std::move(clock); }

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
    std::uint64_t lastRestoreAppliedAtMs_ = 0;
    std::function<std::uint64_t()> clock_;
    std::uint64_t nowMs() const;
};

// Host-side session: ties the endpoint to the engine registry. Three threads
// touch it, and every cross-thread handoff is an atomic pointer or counter:
//
//   control (MIDI poll) thread — handleSysEx(), pollReplies(), collectApplied()
//   audio thread (render boundary) — applyStaged(), serviceSnapshot()
//
// The audio thread never allocates, locks or deletes: a restore is prepared
// (engine created, initialized, parameters applied) on the control thread and
// published as one heap object; the audio thread takes it, applies it and
// hands the same object back. A snapshot read is a request counter the audio
// thread answers by copying parameter values into a preallocated slot; the
// control thread builds and fragments the reply from the slot. The session
// never reads the live engine from the control thread.
class LinkSession {
public:
    // Largest parameter count a snapshot carries (the wire format's count is
    // one 7-bit byte).
    static constexpr std::size_t kSnapshotMaxParams = 127;

    LinkSession(EngineRegistry& registry, std::string deviceId, double sampleRate = 44100.0,
                unsigned int maxBlockSize = 256);
    ~LinkSession();
    LinkSession(const LinkSession&) = delete;
    LinkSession& operator=(const LinkSession&) = delete;

    // Control side, before the audio thread starts: the engine that is live.
    void setCurrentEngine(const std::string& engineId) { currentEngineId_ = engineId; }

    // Control side: one received SysEx payload (as in MidiEvent::sysex). A
    // snapshot read is only requested here; its reply comes from pollReplies().
    void handleSysEx(const std::vector<std::uint8_t>& payload,
                     std::vector<std::vector<std::uint8_t>>& outReplies);

    // Control side, every loop iteration: replies that were waiting for the
    // audio thread (a finished snapshot read).
    void pollReplies(std::vector<std::vector<std::uint8_t>>& outReplies);

    // Audio side, every block boundary: answers a pending snapshot request
    // (copies into a preallocated slot; no allocation).
    void serviceSnapshot(const SynthEngine& current);

    // Audio side, every block boundary: applies a staged restore. When the
    // snapshot targets another engine, `swapTo` is set to the prepared engine
    // (still owned by the session): the caller must start using it before the
    // next process() call and never touch `current` again. Otherwise the
    // parameters are applied to `current`. Returns true when a restore was
    // applied. Never allocates or frees.
    bool applyStaged(SynthEngine& current, SynthEngine*& swapTo);

    // Control side, every loop iteration: collects what the audio thread
    // applied. If an engine was swapped in, its ownership moves to `newLive`
    // (the caller now owns the live engine and must retire the old one only
    // after nothing reads it). The deferred ACK is appended to `outReplies`.
    // Returns true when a restore was collected.
    bool collectApplied(std::unique_ptr<SynthEngine>& newLive,
                        std::vector<std::vector<std::uint8_t>>& outReplies);

    LinkEndpoint& endpoint() { return endpoint_; }

    // Counters (control side reads; relaxed).
    std::uint32_t snapshotsTruncated() const { return snapshotsTruncated_.load(std::memory_order_relaxed); }

private:
    struct Staged {
        LinkSnapshot snapshot;
        std::unique_ptr<SynthEngine> engine; // prepared replacement, if the engine differs
        bool failed = false;                 // set by the audio thread when it could not apply
    };
    struct SnapshotSlot {
        char engineId[64];
        std::uint32_t count = 0;
        bool truncated = false;
        ParameterId ids[kSnapshotMaxParams];
        float values[kSnapshotMaxParams];
    };

    EngineRegistry& registry_;
    double sampleRate_;
    unsigned int maxBlockSize_;
    LinkDecoder decoder_;
    LinkEndpoint endpoint_;
    std::string currentEngineId_; // control thread only: the id of the live engine
    std::atomic<Staged*> staged_{nullptr};  // control -> audio
    std::atomic<Staged*> applied_{nullptr}; // audio -> control
    // snapshot read handshake
    SnapshotSlot slot_;
    std::atomic<std::uint32_t> snapRequested_{0};
    std::atomic<std::uint32_t> snapServed_{0};
    std::uint32_t snapWaitingFor_ = 0; // control thread: request id being waited on, 0 = none
    std::atomic<std::uint32_t> snapshotsTruncated_{0};
};

} // namespace zero::link
