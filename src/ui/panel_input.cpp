#include "ui/panel_input.h"

namespace zero::ui {

// Standard 4-state quadrature transition table, indexed by
// (prevClk prevDt clk dt). +1 = clockwise detent quarter, -1 = counter.
int QuadratureDecoder::feed(bool clk, bool dt) {
    std::uint8_t cur = (clk ? 2 : 0) | (dt ? 1 : 0);
    std::uint8_t idx = static_cast<std::uint8_t>((state_ << 2) | cur);
    // idx = prev<<2 | cur. Valid CW (clk leads) edges: 3->2, 2->0, 0->1, 1->3.
    // CCW edges: 3->1, 1->0, 0->2, 2->3. Same-state and double-bit jumps: 0.
    static const int8_t kTable[16] = {
        0, 1, -1, 0,
        -1, 0, 0, 1,
        1, 0, 0, -1,
        0, -1, 1, 0,
    };
    state_ = cur;
    int8_t step = kTable[idx & 0x0F];
    if (step == 0) return 0;
    acc_ += step;
    if (acc_ >= 4) { acc_ = 0; return 1; }
    if (acc_ <= -4) { acc_ = 0; return -1; }
    return 0;
}

KeyEvent KeyDebouncer::feed(bool pressed, std::uint32_t nowMs) {
    KeyEvent ev = KeyEvent::None;
    if (pressed && !rawPrev_) {
        // candidate press; wait for debounce before arming
        pressStart_ = nowMs;
        armed_ = false;
        longFired_ = false;
    } else if (pressed && !armed_) {
        if (nowMs - pressStart_ >= debounceMs_) armed_ = true;
    }
    if (pressed && armed_ && !longFired_ && nowMs - pressStart_ >= longPressMs_) {
        longFired_ = true;
        ev = KeyEvent::LongPress;
    }
    if (!pressed && rawPrev_) {
        // release
        if (armed_ && !longFired_) ev = KeyEvent::ShortPress;
        armed_ = false;
        longFired_ = false;
    }
    rawPrev_ = pressed;
    return ev;
}

} // namespace zero::ui
