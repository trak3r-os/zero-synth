// ZERO-OS — GPIO panel input for the Pi Zero (Linux gpiochip ABI).
// Confirmed wiring: encoder CLK=GPIO4, DT=GPIO14, KEY=GPIO17 (active-low,
// internal pull-ups). A dedicated thread follows the edges the kernel reports
// (or samples the levels where there are none) and pushes
// logical PanelActions into a bounded lock-free queue; never runs in the
// audio thread. On non-Linux hosts the class is inert (pollAction = false).
#pragma once

#include "ui/panel_input.h"

#include <atomic>
#include <cstdint>
#include <thread>

namespace zero::ui {

class GpioPanelInput final : public PanelInputSource {
public:
    GpioPanelInput(unsigned int chip = 0, unsigned int clkGpio = 4, unsigned int dtGpio = 14,
                   unsigned int keyGpio = 17);
    ~GpioPanelInput() override;

    // Starts the poll thread if the gpiochip device exists; returns false on
    // hosts without GPIO (simulator builds) so the caller can fall back.
    bool start();
    void stop();

    bool pollAction(PanelAction& out) override;

private:
    void run();
    bool requestLines();
    bool followEdges(); // false: edge events do not work here
    void turn(bool clk, bool dt);
    void key(bool level, std::uint32_t ms);
    bool readLines(bool& clk, bool& dt, bool& key);
    bool push(PanelAction a);

    unsigned int chip_, clkGpio_, dtGpio_, keyGpio_;
    std::atomic<bool> running_{false};
    std::thread thread_;
    int chipFd_ = -1;  // gpiochip fd
    int lineFd_ = -1;  // gpiochip v2 line handle for the 3 input lines
    bool edges_ = false; // the kernel reports edges on lineFd_
    static constexpr int kRestMs = 250;       // longest sleep; also how long stop() may take
    static constexpr int kTimingMs = 5;       // while the key is down or may still bounce
    static constexpr unsigned kKeyQuiet = 20; // calls without a change until it cannot bounce any more
    unsigned keyQuiet_ = kKeyQuiet;

    QuadratureDecoder quad_;
    KeyDebouncer key_;
    bool prevClk_ = true, prevDt_ = true, prevKey_ = true;

    // Bounded SPSC ring of actions. Deep enough for a fast spin during the
    // slowest thing the panel thread does (a full frame at 100 kHz I2C, a save).
    static constexpr unsigned int kQueueCap = 64;
    PanelAction queue_[kQueueCap]{};
    std::atomic<unsigned int> head_{0}, tail_{0};
};

} // namespace zero::ui
