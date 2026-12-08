// ZERO-OS — bounded single-producer/single-consumer queue for MIDI events.
// The MIDI polling thread produces; the audio worker thread consumes and
// applies events to the live engine at block boundaries. Lock-free, no
// allocation after construction (real-time safe on the consumer side).
// On overflow the producer's events are dropped and `overflowed()` latches
// true; the consumer must then panic the engine (All Sound Off) so a dropped
// Note Off can never leave a sustained note playing.
#pragma once

#include "core/midi_event.h"

#include <atomic>
#include <cstddef>
#include <vector>

namespace zero {

class MidiEventQueue {
public:
    explicit MidiEventQueue(std::size_t capacityPow2 = 1024) {
        capacity_ = 1;
        while (capacity_ < capacityPow2) capacity_ *= 2;
        buffer_.assign(capacity_, MidiEvent{});
    }

    // Producer side (MIDI thread). Returns false if the queue is full; the
    // event is then dropped and the overflow flag is latched.
    bool push(const MidiEvent& ev) {
        std::size_t head = head_.load(std::memory_order_relaxed);
        std::size_t next = (head + 1) % capacity_;
        if (next == tail_.load(std::memory_order_acquire)) {
            overflow_.store(true, std::memory_order_release);
            return false;
        }
        buffer_[head] = ev;
        head_.store(next, std::memory_order_release);
        return true;
    }

    // Consumer side (audio thread). Returns false when the queue is empty.
    bool pop(MidiEvent& out) {
        std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) return false;
        out = buffer_[tail];
        tail_.store((tail + 1) % capacity_, std::memory_order_release);
        return true;
    }

    // Drain up to `max` events into `out` (consumer side).
    std::size_t drain(std::vector<MidiEvent>& out, std::size_t max) {
        std::size_t n = 0;
        MidiEvent ev;
        while (n < max && pop(ev)) {
            out.push_back(ev);
            ++n;
        }
        return n;
    }

    bool overflowed() const { return overflow_.load(std::memory_order_acquire); }
    void clearOverflow() { overflow_.store(false, std::memory_order_release); }
    std::size_t size() const {
        return (head_.load(std::memory_order_acquire) + capacity_ -
                tail_.load(std::memory_order_acquire)) % capacity_;
    }

private:
    std::vector<MidiEvent> buffer_;
    std::size_t capacity_ = 0;
    std::atomic<std::size_t> head_{0};
    std::atomic<std::size_t> tail_{0};
    std::atomic<bool> overflow_{false};
};

} // namespace zero
