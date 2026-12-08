// ZERO-OS — panel input abstraction.
// PanelInputSource produces logical PanelActions; implementations: the Linux
// GPIO source (gpio_panel_input) on the Pi, a keyboard source in the
// simulator. The quadrature decoder and key debouncer are pure logic and
// unit-tested on the host. Input runs on its own worker thread — never in
// the audio thread.
#pragma once

#include "ui/panel_model.h"

#include <cstdint>

namespace zero::ui {

class PanelInputSource {
public:
    virtual ~PanelInputSource() = default;
    // Non-blocking. Returns true and sets `out` when an action is pending.
    virtual bool pollAction(PanelAction& out) = 0;
};

// EC11 quadrature decoder. Feed the raw (clk, dt) levels on every change;
// a full quadrature cycle (4 transitions) emits one detent (+1/-1).
// Direction is configurable (swap clk/dt or invert sign at the call site).
class QuadratureDecoder {
public:
    // Returns -1, 0 or +1 for one detent step.
    int feed(bool clk, bool dt);
    void reset() { state_ = 3; acc_ = 0; } // idle with pull-ups: clk=dt=1
    // Adopt the levels the knob currently rests at (no step emitted).
    void sync(bool clk, bool dt) { state_ = static_cast<std::uint8_t>((clk ? 2 : 0) | (dt ? 1 : 0)); acc_ = 0; }

private:
    std::uint8_t state_ = 3; // last (clk<<1 | dt) sample; 3 = both high (idle)
    int acc_ = 0;
};

enum class KeyEvent : std::uint8_t { None, ShortPress, LongPress };

// Push-key debouncer with monotonic timestamps (ms). Short press = Select,
// hold >= longPressMs = LongPress (Back), emitted once per press.
class KeyDebouncer {
public:
    explicit KeyDebouncer(std::uint32_t longPressMs = 600, std::uint32_t debounceMs = 30)
        : longPressMs_(longPressMs), debounceMs_(debounceMs) {}

    KeyEvent feed(bool pressed, std::uint32_t nowMs);

private:
    std::uint32_t longPressMs_;
    std::uint32_t debounceMs_;
    bool armed_ = false;       // saw a stable press
    bool longFired_ = false;
    std::uint32_t pressStart_ = 0;
    bool rawPrev_ = false;
};

} // namespace zero::ui
