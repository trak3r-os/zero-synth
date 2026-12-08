// ZERO-OS — hot-plug reconnect policy for the standalone (USB host) profile.
//
// Pure logic, no threads and no I/O: the daemon's control thread drives it.
// Guarantees: "no Tracker" is a recoverable device error — retries are spaced
// by an exponential backoff (min..max), counted and reported, and never spin.
// A disconnect latches an all-notes-off request that the caller consumes once
// (so no voice is left sustaining after the device is gone).
#pragma once

#include <chrono>
#include <cstdint>

namespace zero::usb {

class ReconnectController {
public:
    struct Config {
        std::chrono::milliseconds minDelay{1000};  // first retry after 1 s
        std::chrono::milliseconds maxDelay{30000}; // backoff ceiling
        double multiplier = 2.0;                   // exponential growth
    };

    enum class State : std::uint8_t {
        Connected,    // device present, endpoints open
        Waiting,      // device missing/failed, backoff running
    };

    ReconnectController() : cfg_(Config{}) {}
    explicit ReconnectController(const Config& cfg) : cfg_(cfg) {}

    State state() const { return state_; }
    std::uint64_t attempts() const { return attempts_; }
    std::uint64_t failures() const { return failures_; }

    using Clock = std::chrono::steady_clock;

    // True when a new connection attempt may start at `now`.
    bool shouldAttempt(Clock::time_point now) const {
        return state_ == State::Waiting && now >= nextAttemptAt_;
    }

    // How long to wait from `now` until the next attempt is allowed.
    std::chrono::milliseconds delayUntilNext(Clock::time_point now) const {
        if (state_ != State::Waiting) return std::chrono::milliseconds(0);
        if (now >= nextAttemptAt_) return std::chrono::milliseconds(0);
        return std::chrono::duration_cast<std::chrono::milliseconds>(nextAttemptAt_ - now);
    }

    // Record that an attempt is starting now.
    void beginAttempt(Clock::time_point now) {
        ++attempts_;
        state_ = State::Waiting;
        nextAttemptAt_ = now; // while attempting, no new attempt is due
    }

    // The device was found and the endpoints opened: reset the backoff.
    void onConnected(Clock::time_point now) {
        state_ = State::Connected;
        consecutiveFailures_ = 0;
        nextAttemptAt_ = now;
    }

    // The attempt failed or the device vanished mid-stream. Returns the delay
    // to wait before the next attempt (never zero).
    std::chrono::milliseconds onFailure(Clock::time_point now) {
        ++failures_;
        ++consecutiveFailures_;
        allNotesOffPending_ = true;
        state_ = State::Waiting;
        std::chrono::milliseconds delay = cfg_.minDelay;
        for (std::uint64_t i = 1; i < consecutiveFailures_ && delay < cfg_.maxDelay; ++i)
            delay = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::duration<double>(delay.count() / 1000.0 * cfg_.multiplier));
        if (delay > cfg_.maxDelay) delay = cfg_.maxDelay;
        nextAttemptAt_ = now + delay;
        return delay;
    }

    // Consume the latched all-notes-off request (exactly once per disconnect).
    bool takeAllNotesOff() {
        bool pending = allNotesOffPending_;
        allNotesOffPending_ = false;
        return pending;
    }

private:
    Config cfg_;
    State state_ = State::Waiting;
    Clock::time_point nextAttemptAt_{};
    std::uint64_t attempts_ = 0;
    std::uint64_t failures_ = 0;
    std::uint64_t consecutiveFailures_ = 0;
    bool allNotesOffPending_ = false;
};

} // namespace zero::usb
