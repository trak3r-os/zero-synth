// ZERO-OS — engine switch requested from outside the audio thread (the local
// panel's ENGINE screen). Same handoff as a TRACK3R LINK restore:
//
//   requester (panel thread)      — request()
//   control (MIDI poll) thread    — prepare(), collect()
//   audio thread (block boundary) — take()
//
// The control thread creates and initializes the requested engine and stages
// it; the audio thread switches to it at the next block boundary and hands it
// back; the control thread takes ownership and retires the old engine once
// nothing reads it any more. The audio thread never allocates, locks or frees.
#pragma once

#include "core/engine.h"
#include "core/engine_registry.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace zero {

class EngineSwitcher {
public:
    explicit EngineSwitcher(EngineRegistry& registry) : registry_(registry) {}
    ~EngineSwitcher();
    EngineSwitcher(const EngineSwitcher&) = delete;
    EngineSwitcher& operator=(const EngineSwitcher&) = delete;

    // Any thread except the audio thread. The latest request wins; one that
    // was not prepared yet is replaced.
    void request(const std::string& engineId);

    // Control thread: rate and period the next prepared engine is initialized
    // with (the session's negotiated values).
    void setFormat(double sampleRate, unsigned int maxBlockSize) {
        sampleRate_ = sampleRate;
        maxBlockSize_ = maxBlockSize;
    }

    enum class Prepared : std::uint8_t { Nothing, Staged, Failed };
    // Control thread: if a request waits, create and initialize the engine and
    // stage it for the audio thread. A staged engine the audio thread has not
    // taken yet is replaced and freed here (the audio thread never saw it).
    // On Failed, `failedId` (if given) names the engine that could not be made.
    Prepared prepare(std::string* failedId = nullptr);

    // Audio thread, at a block boundary: the staged engine, or nullptr. The
    // caller renders it from now on and never touches the previous engine
    // again. Returns nullptr while the previous switch is not collected, so
    // the control thread always knows which engine is live. Never allocates,
    // locks or frees.
    SynthEngine* take();

    // Control thread: ownership of the engine the audio thread switched to,
    // or nullptr. The caller then owns the live engine.
    std::unique_ptr<SynthEngine> collect();

    // True while a switch was taken by the audio thread and not collected.
    bool uncollected() const { return applied_.load(std::memory_order_acquire) != nullptr; }
    std::uint32_t failures() const { return failures_; } // control thread

private:
    EngineRegistry& registry_;
    double sampleRate_ = 44100.0;
    unsigned int maxBlockSize_ = 256;
    std::mutex requestMutex_; // requester <-> control thread only, never the audio thread
    std::string requestedId_;
    bool requested_ = false;
    std::atomic<SynthEngine*> staged_{nullptr};  // control -> audio
    std::atomic<SynthEngine*> applied_{nullptr}; // audio -> control
    std::uint32_t failures_ = 0;
};

} // namespace zero
