// ZERO-OS — parameter edits and whole patches from the panel thread to the
// audio thread: full float resolution, any parameter id, one ordered stream.
//
//   producer (panel thread)            — setParameter(), loadPatch(), flush()
//   consumer (audio thread at a block
//   boundary, or the control thread
//   while no audio thread runs)        — apply()
//
// Bounded single-producer/single-consumer ring plus a small pool of patch
// buffers, all preallocated: neither side locks or allocates. One FIFO carries
// both kinds of command, so an edit made after a preset load can never be
// overwritten by it, nor an older edit land on top of the new preset.
//
// Nothing is lost when the consumer stalls (USB host not streaming): once the
// ring is full the producer keeps the LAST value of every parameter on its own
// side and flush() — called by the panel loop — sends it when there is room.
//
// Every command names the engine it was meant for. Engines reuse parameter ids
// for different things, so a command that arrives after the audio thread moved
// to another engine is dropped instead of applied.
#pragma once

#include "core/engine.h"
#include "core/patch_values.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace zero {

class EngineCommandQueue {
public:
    static constexpr unsigned kRing = 256;          // power of two
    static constexpr unsigned kPatchBuffers = 3;
    static constexpr unsigned kMaxPerCall = 64;     // commands applied per block

    EngineCommandQueue() {
        for (auto& b : busy_) b.store(false, std::memory_order_relaxed);
    }
    EngineCommandQueue(const EngineCommandQueue&) = delete;
    EngineCommandQueue& operator=(const EngineCommandQueue&) = delete;

    // --- producer ------------------------------------------------------------

    void setParameter(const SynthEngine* target, ParameterId id, float normalized) {
        retarget(target);
        // Once something is held back, later edits queue behind it to keep the order.
        if (holding() && !flush()) { hold(id, normalized); return; }
        if (!push(Command{target, id, normalized, -1})) hold(id, normalized);
    }

    void loadPatch(const SynthEngine* target, const PatchValues& patch) {
        retarget(target);
        heldCount_ = 0; // a patch sets every parameter: older waiting edits are void
        heldPatch_ = patch;
        heldPatchValid_ = true;
        flush();
    }

    // From now on edits are meant for `target`; what still waits for another
    // engine is dropped. Implied by the two calls above.
    void retarget(const SynthEngine* target) {
        if (target == heldTarget_) return;
        heldTarget_ = target;
        heldCount_ = 0;
        heldPatchValid_ = false;
    }

    // Sends what was held back while the ring was full. True when nothing waits.
    bool flush() {
        if (heldPatchValid_) {
            int slot = -1;
            for (unsigned i = 0; i < kPatchBuffers && slot < 0; ++i)
                if (!busy_[i].load(std::memory_order_acquire)) slot = static_cast<int>(i);
            if (slot < 0 || full()) return false;
            patches_[static_cast<unsigned>(slot)] = heldPatch_;
            busy_[static_cast<unsigned>(slot)].store(true, std::memory_order_relaxed); // published by push()
            push(Command{heldTarget_, 0, 0.0f, slot});
            heldPatchValid_ = false;
        }
        unsigned sent = 0;
        while (sent < heldCount_ && push(Command{heldTarget_, held_[sent].id, held_[sent].value, -1})) ++sent;
        for (unsigned i = sent; i < heldCount_; ++i) held_[i - sent] = held_[i];
        heldCount_ -= sent;
        return heldCount_ == 0;
    }

    bool holding() const { return heldPatchValid_ || heldCount_ > 0; }

    // --- consumer ------------------------------------------------------------

    // Applies waiting commands meant for `active`, in order. Never allocates,
    // locks or blocks. At most one patch per call bounds the work in a block.
    unsigned apply(SynthEngine& active, unsigned maxCommands = kMaxPerCall) {
        unsigned done = 0;
        bool patched = false;
        unsigned tail = tail_.load(std::memory_order_relaxed);
        const unsigned head = head_.load(std::memory_order_acquire);
        while (tail != head && done < maxCommands) {
            const Command c = ring_[tail & (kRing - 1u)];
            const bool mine = c.target == &active;
            if (c.patch >= 0) {
                if (patched && mine) break; // the next block takes the next patch
                if (mine) { patches_[static_cast<unsigned>(c.patch)].applyTo(active); patched = true; }
                busy_[static_cast<unsigned>(c.patch)].store(false, std::memory_order_release);
            } else if (mine) {
                active.setParameter(c.id, c.value);
            }
            if (!mine) stale_.store(stale_.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
            tail_.store(++tail, std::memory_order_release);
            ++done;
        }
        return done;
    }

    // Commands dropped because their engine was no longer the live one.
    std::uint32_t staleCommands() const { return stale_.load(std::memory_order_relaxed); }

private:
    struct Command {
        const SynthEngine* target;
        ParameterId id;
        float value;
        int patch; // index into patches_, -1 = single parameter
    };
    struct Held { ParameterId id; float value; };

    bool full() const {
        return head_.load(std::memory_order_relaxed) - tail_.load(std::memory_order_acquire) >= kRing;
    }
    bool push(const Command& c) {
        if (full()) return false;
        const unsigned head = head_.load(std::memory_order_relaxed);
        ring_[head & (kRing - 1u)] = c;
        head_.store(head + 1u, std::memory_order_release);
        return true;
    }
    void hold(ParameterId id, float value) {
        for (unsigned i = 0; i < heldCount_; ++i)
            if (held_[i].id == id) { held_[i].value = value; return; }
        if (heldCount_ < held_.size()) held_[heldCount_++] = Held{id, value};
    }

    std::array<Command, kRing> ring_{};
    std::atomic<unsigned> head_{0}, tail_{0};
    std::array<PatchValues, kPatchBuffers> patches_{};
    std::array<std::atomic<bool>, kPatchBuffers> busy_;
    std::atomic<std::uint32_t> stale_{0}; // written by the consumer only

    // Producer side only. One entry per parameter id, so an engine can never overflow it.
    const SynthEngine* heldTarget_ = nullptr;
    PatchValues heldPatch_;
    bool heldPatchValid_ = false;
    std::array<Held, PatchValues::kMax> held_{};
    unsigned heldCount_ = 0;
};

} // namespace zero
