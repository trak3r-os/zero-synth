// ZERO-OS — the live engine's parameter values, copied out by the audio thread
// for the panel. The panel never calls getParameter() on an engine another
// thread renders: it reads this copy, so knob moves that arrive as CC or from
// a TRACK3R LINK restore show up too, and SAVE stores what really plays.
//
//   writer — audio thread (service(), one value every kFramesPerValue frames),
//            or the control thread while no audio thread runs (publishAll())
//   reader — panel thread
//
// Values are addressed by their position in engine.parameterDescriptors().
// Every slot is a 32-bit atomic: no locks, no allocation, no torn floats.
#pragma once

#include "core/engine.h"
#include "core/patch_values.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace zero {

class ParamMirror {
public:
    static constexpr unsigned kMax = PatchValues::kMax;
    // One getParameter() per 64 frames: a 70-parameter engine is refreshed
    // every 0.1 s for well under 1 % of the block budget.
    static constexpr unsigned kFramesPerValue = 64;

    // --- writer ----------------------------------------------------------------

    void service(const SynthEngine& engine, unsigned frames) {
        if (&engine != writing_) begin(engine);
        const auto& d = engine.parameterDescriptors();
        const unsigned n = count(d.size());
        if (n == 0) return;
        for (credit_ += frames; credit_ >= kFramesPerValue; credit_ -= kFramesPerValue) {
            put(next_, engine.getParameter(d[next_].id));
            if (++next_ >= n) finishPass();
        }
    }

    void publishAll(const SynthEngine& engine) {
        if (&engine != writing_) begin(engine);
        const auto& d = engine.parameterDescriptors();
        for (unsigned i = 0; i < count(d.size()); ++i) put(i, engine.getParameter(d[i].id));
        finishPass();
    }

    // --- reader ----------------------------------------------------------------

    // Complete passes over the current engine's parameters; 0 = none yet.
    std::uint32_t passes() const { return passes_.load(std::memory_order_acquire); }
    bool covers(const SynthEngine* engine) const {
        return engine_.load(std::memory_order_acquire) == engine && passes() > 0;
    }
    // Copies the first `n` values if they belong to `engine`. False when the
    // writer has not completed a pass for it, or moved on while copying.
    bool snapshot(const SynthEngine* engine, float* out, unsigned n) const {
        const std::uint32_t before = epoch_.load(std::memory_order_acquire);
        if (n > kMax || !covers(engine)) return false;
        for (unsigned i = 0; i < n; ++i) out[i] = get(i);
        return epoch_.load(std::memory_order_acquire) == before;
    }

private:
    static unsigned count(std::size_t n) { return n < kMax ? static_cast<unsigned>(n) : kMax; }
    void begin(const SynthEngine& engine) {
        passes_.store(0, std::memory_order_release);
        epoch_.store(epoch_.load(std::memory_order_relaxed) + 1u, std::memory_order_release);
        engine_.store(&engine, std::memory_order_release);
        writing_ = &engine;
        next_ = 0;
        credit_ = 0;
    }
    void finishPass() {
        next_ = 0;
        std::uint32_t p = passes_.load(std::memory_order_relaxed) + 1u;
        passes_.store(p == 0 ? 1u : p, std::memory_order_release);
    }
    // Release/acquire on the values themselves: a reader that sees a value of
    // the next engine is then certain to see the new epoch as well.
    void put(unsigned i, float v) {
        std::uint32_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        values_[i].store(bits, std::memory_order_release);
    }
    float get(unsigned i) const {
        const std::uint32_t bits = values_[i].load(std::memory_order_acquire);
        float v;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    }

    std::array<std::atomic<std::uint32_t>, kMax> values_{};
    std::atomic<const SynthEngine*> engine_{nullptr};
    std::atomic<std::uint32_t> epoch_{0};
    std::atomic<std::uint32_t> passes_{0};
    // Writer side only.
    const SynthEngine* writing_ = nullptr;
    unsigned next_ = 0, credit_ = 0;
};

} // namespace zero
