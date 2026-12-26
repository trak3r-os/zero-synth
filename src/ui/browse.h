// ZERO-OS — moving through long grouped lists (engines by family, presets by
// category) with one knob: slow turns go entry by entry, a flick goes group by
// group. Pure logic.
#pragma once

#include <cstdint>

namespace zero::ui {

// First entry of the next group (+1); or of this group, and from there of the
// previous one (-1). Wraps around. `groupOf(i)` tells the group of entry i.
template <typename GroupOf>
int groupJump(int count, int from, int direction, GroupOf groupOf) {
    if (count <= 0) return 0;
    int i = from < 0 ? 0 : from >= count ? count - 1 : from;
    if (direction > 0) {
        const auto here = groupOf(i);
        while (i < count && groupOf(i) == here) ++i;
        return i % count;
    }
    if (i == 0 || groupOf(i - 1) != groupOf(i)) i = (i + count - 1) % count;
    while (i > 0 && groupOf(i - 1) == groupOf(i)) --i;
    return i;
}

class SpinJump {
public:
    static constexpr std::uint64_t kGapMs = 60;  // detents closer than this belong to a flick
    static constexpr int kRunUp = 4;             // that many of them before the first jump
    static constexpr int kPerJump = 3;           // and then one jump for every three
    // Feed every detent; true when this one jumps to another group.
    bool detent(int direction, std::uint64_t nowMs) {
        const bool fast = direction == direction_ && nowMs - last_ <= kGapMs;
        direction_ = direction;
        last_ = nowMs;
        run_ = fast ? run_ + 1 : 0;
        return run_ >= kRunUp && (run_ - kRunUp) % kPerJump == 0;
    }
    // During a flick the detents between two jumps do not move at all.
    bool flicking() const { return run_ >= kRunUp; }
    void reset() { run_ = 0; direction_ = 0; }

private:
    int direction_ = 0, run_ = 0;
    std::uint64_t last_ = 0;
};

} // namespace zero::ui
