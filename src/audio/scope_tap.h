// ZERO-OS — scope tap: the audio thread leaves a decimated copy of its output
// where the panel can draw it. Header-only, hardware independent.
//
//   writer — audio thread: push() once per block, on the samples it is about
//            to hand to the device
//   reader — panel thread: enable(), read(), takePeak()
//
// Cost for the audio thread: one relaxed load while no screen shows a scope;
// otherwise eight integer adds and one 32-bit store per kDecimation frames.
// No locks, no allocation, no floating point per sample.
//
// The ring keeps the last kSize samples. A reader that is overtaken gets false
// and simply draws its previous frame again.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace zero {

class ScopeTap {
public:
    static constexpr unsigned kDecimation = 4;  // 44.1 kHz -> 11 kHz, box-averaged, both channels
    static constexpr unsigned kSize = 1024;     // power of two, ~93 ms
    static constexpr unsigned kMaxRead = 640;

    // --- writer ----------------------------------------------------------------

    void configure(std::uint32_t sampleRate) { rate_.store(sampleRate / kDecimation, std::memory_order_relaxed); }

    // `pcm`: interleaved stereo, `frames` long. `blockPeak`: linear peak of the
    // block, already known to the backend.
    void push(const std::int16_t* pcm, unsigned frames, float blockPeak) {
        const std::uint32_t taken = peakTaken_.load(std::memory_order_acquire);
        if (taken != peakSeen_) { peakSeen_ = taken; peakHeld_ = 0.0f; }
        if (blockPeak > peakHeld_) peakHeld_ = blockPeak; // false for NaN
        std::uint32_t bits;
        std::memcpy(&bits, &peakHeld_, sizeof(bits));
        peak_.store(bits, std::memory_order_relaxed);
        blocks_.store(blocks_.load(std::memory_order_relaxed) + 1u, std::memory_order_release);
        if (!enabled_.load(std::memory_order_relaxed)) return;
        std::uint32_t w = written_.load(std::memory_order_relaxed);
        for (unsigned i = 0; i < frames; ++i) {
            left_ += pcm[2 * i];
            right_ += pcm[2 * i + 1];
            if (++accCount_ < kDecimation) continue;
            constexpr int n = static_cast<int>(kDecimation);
            const std::uint32_t l = static_cast<std::uint16_t>(left_ / n), r = static_cast<std::uint16_t>(right_ / n);
            ring_[w & (kSize - 1u)].store(l | r << 16, std::memory_order_relaxed); // a pair is never torn
            left_ = right_ = 0;
            accCount_ = 0;
            if ((++w & 31u) == 0) written_.store(w, std::memory_order_release);
        }
        written_.store(w, std::memory_order_release);
    }

    // --- reader ----------------------------------------------------------------

    void enable(bool on) { enabled_.store(on, std::memory_order_relaxed); }
    bool enabled() const { return enabled_.load(std::memory_order_relaxed); }
    std::uint32_t sampleRate() const { return rate_.load(std::memory_order_relaxed); }
    std::uint32_t written() const { return written_.load(std::memory_order_acquire); }

    // The newest `n` samples of each channel, oldest first, -1..1. False when
    // fewer were recorded or the writer overtook the copy.
    bool read(float* left, float* right, unsigned n) const {
        const std::uint32_t end = written_.load(std::memory_order_acquire);
        if (n > kMaxRead || end < n) return false;
        const std::uint32_t begin = end - n;
        for (unsigned i = 0; i < n; ++i) {
            const std::uint32_t both = ring_[(begin + i) & (kSize - 1u)].load(std::memory_order_relaxed);
            left[i] = static_cast<float>(static_cast<std::int16_t>(both & 0xFFFFu)) * (1.0f / 32768.0f);
            right[i] = static_cast<float>(static_cast<std::int16_t>(both >> 16)) * (1.0f / 32768.0f);
        }
        // The writer may be up to 32 samples past what it published.
        return written_.load(std::memory_order_acquire) + 32u - begin <= kSize;
    }

    // Highest block peak since the previous call (linear), 0 when no block was
    // played in between (audio stopped). Works with the scope disabled, so the
    // output meter needs no samples.
    float takePeak() {
        const std::uint32_t blocks = blocks_.load(std::memory_order_acquire);
        if (blocks == blocksRead_) return 0.0f;
        blocksRead_ = blocks;
        const std::uint32_t bits = peak_.load(std::memory_order_relaxed);
        float v;
        std::memcpy(&v, &bits, sizeof(v));
        peakTaken_.store(peakTaken_.load(std::memory_order_relaxed) + 1u, std::memory_order_release);
        return v;
    }

private:
    std::array<std::atomic<std::uint32_t>, kSize> ring_{}; // left in the low half, right in the high half
    std::atomic<std::uint32_t> written_{0};
    std::atomic<std::uint32_t> rate_{44100 / kDecimation};
    std::atomic<std::uint32_t> peak_{0};      // float bits
    std::atomic<std::uint32_t> peakTaken_{0}; // reader's acknowledgement
    std::atomic<std::uint32_t> blocks_{0};
    std::atomic<bool> enabled_{false};
    // Writer side only.
    int left_ = 0, right_ = 0;
    unsigned accCount_ = 0;
    float peakHeld_ = 0.0f;
    std::uint32_t peakSeen_ = 0;
    std::uint32_t blocksRead_ = 0; // reader side only
};

} // namespace zero
