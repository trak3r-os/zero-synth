// ZERO-OS — tests for the hot-plug reconnect state machine (standalone
// profile). Pure logic with an injected clock; no threads, no hardware.
#include "test_framework.h"
#include "usb/reconnect.h"

using namespace zero;
using namespace std::chrono;

ZERO_TEST(Reconnect, BackoffProgressionAndCap) {
    usb::ReconnectController r;
    auto t0 = usb::ReconnectController::Clock::now();
    r.beginAttempt(t0);
    ZERO_CHECK(r.state() == usb::ReconnectController::State::Waiting);
    // Failures: 1s, 2s, 4s, 8s, 16s, then capped at 30s.
    const long long expected[] = {1000, 2000, 4000, 8000, 16000, 30000, 30000};
    for (long long ms : expected) {
        auto d = r.onFailure(t0);
        ZERO_CHECK(d.count() == ms);
    }
    ZERO_CHECK(r.failures() == 7);
    ZERO_CHECK(r.attempts() == 1);
}

ZERO_TEST(Reconnect, ShouldAttemptRespectsSchedule) {
    usb::ReconnectController r;
    auto t0 = usb::ReconnectController::Clock::now();
    ZERO_CHECK(r.shouldAttempt(t0)); // initial state: Waiting, due immediately
    r.beginAttempt(t0);
    r.onFailure(t0); // next attempt due at t0+1s
    ZERO_CHECK(!r.shouldAttempt(t0 + milliseconds(999)));
    ZERO_CHECK(r.shouldAttempt(t0 + milliseconds(1000)));
    ZERO_CHECK(r.delayUntilNext(t0 + milliseconds(400)).count() == 600);
    ZERO_CHECK(r.delayUntilNext(t0 + milliseconds(2000)).count() == 0);
}

ZERO_TEST(Reconnect, ConnectResetsBackoff) {
    usb::ReconnectController r;
    auto t0 = usb::ReconnectController::Clock::now();
    r.beginAttempt(t0);
    r.onFailure(t0);
    r.onFailure(t0);
    r.onFailure(t0); // would be 4s next
    r.beginAttempt(t0);
    r.onConnected(t0);
    ZERO_CHECK(r.state() == usb::ReconnectController::State::Connected);
    ZERO_CHECK(!r.shouldAttempt(t0 + seconds(60))); // connected: no retries
    r.onFailure(t0); // after disconnect the backoff restarts at minDelay
    ZERO_CHECK(r.onFailure(t0).count() == 2000); // 2nd consecutive failure
}

ZERO_TEST(Reconnect, FailureNeverSpins) {
    // Even at attempt 1 the delay is minDelay (1000 ms), never zero.
    usb::ReconnectController r;
    auto t0 = usb::ReconnectController::Clock::now();
    r.beginAttempt(t0);
    for (int i = 0; i < 100; ++i) {
        auto d = r.onFailure(t0);
        ZERO_CHECK(d.count() >= 1000);
        ZERO_CHECK(d.count() <= 30000);
    }
    ZERO_CHECK(r.failures() == 100);
}

ZERO_TEST(Reconnect, AllNotesOffLatchedOnce) {
    usb::ReconnectController r;
    auto t0 = usb::ReconnectController::Clock::now();
    ZERO_CHECK(!r.takeAllNotesOff()); // nothing pending before any failure
    r.beginAttempt(t0);
    r.onFailure(t0);
    ZERO_CHECK(r.takeAllNotesOff());  // disconnect -> release all voices
    ZERO_CHECK(!r.takeAllNotesOff()); // exactly once
    r.onFailure(t0);
    ZERO_CHECK(r.takeAllNotesOff());  // next disconnect latches again
}
