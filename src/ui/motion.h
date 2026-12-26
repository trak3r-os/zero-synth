// ZERO-OS — movement on the panel, all of it driven by the panel clock.
//
//   Follow  a number that runs after its target. A new target bends the path
//           at once, so the newest input always wins and nothing queues up.
//   Slide   a one-shot 0..1 run with an eased end, for whole pages.
//
// Values printed as text never go through here: the number on screen is always
// the real one, only bars, dials and highlights travel.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace zero::ui {

constexpr float easeOut(float t) { return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }

// Time of one view: the step since the previous frame. After a rest the first
// frame counts as kFirstStepMs, so a movement neither jumps to its end nor
// waits a frame before it starts.
struct FrameClock {
    static constexpr float kFirstStepMs = 20.0f, kLongestStepMs = 60.0f;
    std::uint64_t now = 0;
    float step = kFirstStepMs;
    bool instant = true;  // no animation: everything is where it belongs
    bool moving = false;  // something is still on its way after this frame

    void begin(std::uint64_t nowMs, bool animate) {
        const float since = nowMs >= now ? static_cast<float>(std::min<std::uint64_t>(nowMs - now, 1000)) : 0.0f;
        step = moving ? std::min(since, kLongestStepMs) : kFirstStepMs;
        now = nowMs;
        instant = !animate;
        moving = false;
    }
};

class Follow {
public:
    // Moves towards `target`; closer than `eps` it arrives. `tau` is the time
    // constant in ms: 95 % of the way takes three of them.
    float to(FrameClock& c, float target, float eps = 0.5f, float tau = 32.0f) {
        if (!set_ || c.instant) { v_ = target; set_ = true; return v_; }
        v_ += (target - v_) * c.step / (c.step + tau);
        if (std::fabs(target - v_) < eps) v_ = target;
        else c.moving = true;
        return v_;
    }
    void jump(float v) { v_ = v; set_ = true; }
    void forget() { set_ = false; }
    bool placed() const { return set_; }
    float value() const { return v_; }

private:
    float v_ = 0.0f;
    bool set_ = false;
};

class Slide {
public:
    void start(const FrameClock& c, std::uint32_t lengthMs) {
        begin_ = c.now;
        length_ = static_cast<float>(lengthMs);
        running_ = !c.instant;
    }
    void stop() { running_ = false; }
    bool running() const { return running_; }
    // 0..1, eased; ends the run when it arrives.
    float at(FrameClock& c) {
        if (!running_) return 1.0f;
        const float t = (static_cast<float>(c.now - begin_) + FrameClock::kFirstStepMs) / length_;
        if (t >= 1.0f || c.instant) { running_ = false; return 1.0f; }
        c.moving = true;
        return easeOut(t);
    }

private:
    std::uint64_t begin_ = 0;
    float length_ = 1.0f;
    bool running_ = false;
};

} // namespace zero::ui
