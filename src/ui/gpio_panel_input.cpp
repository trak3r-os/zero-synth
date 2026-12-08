#include "ui/gpio_panel_input.h"

#if defined(__linux__)
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <chrono>
#include <linux/gpio.h>
// The line request and the value read MUST use the same ABI generation: a
// handle obtained with the v2 request only answers v2 reads (a v1 read on it
// fails with EINVAL on every poll).
#if defined(GPIO_V2_GET_LINE_IOCTL) && defined(GPIO_V2_LINE_GET_VALUES_IOCTL)
#define ZERO_GPIO_V2 1
#else
#define ZERO_GPIO_V2 0
#endif
#endif

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace zero::ui {

GpioPanelInput::GpioPanelInput(unsigned int chip, unsigned int clkGpio, unsigned int dtGpio,
                               unsigned int keyGpio)
    : chip_(chip), clkGpio_(clkGpio), dtGpio_(dtGpio), keyGpio_(keyGpio) {}

GpioPanelInput::~GpioPanelInput() { stop(); }

bool GpioPanelInput::start() {
#if defined(__linux__)
    if (running_) return true;
    char path[32];
    std::snprintf(path, sizeof(path), "/dev/gpiochip%u", chip_);
    chipFd_ = ::open(path, O_RDWR | O_CLOEXEC);
    if (chipFd_ < 0) return false; // no GPIO on this host: simulator fallback
    bool c = true, d = true, k = true;
    if (!requestLines() || !readLines(c, d, k)) { // prove one read works before reporting "running"
        if (lineFd_ >= 0) { ::close(lineFd_); lineFd_ = -1; }
        std::fprintf(stderr, "[zero-os] panel: cannot read the encoder GPIO lines: %s\n", std::strerror(errno));
        ::close(chipFd_);
        chipFd_ = -1;
        return false;
    }
    running_ = true;
    thread_ = std::thread([this] { run(); });
    return true;
#else
    return false;
#endif
}

void GpioPanelInput::stop() {
    if (!running_) return;
    running_ = false;
    if (thread_.joinable()) thread_.join();
#if defined(__linux__)
    if (lineFd_ >= 0) { ::close(lineFd_); lineFd_ = -1; }
    if (chipFd_ >= 0) { ::close(chipFd_); chipFd_ = -1; }
#endif
}

bool GpioPanelInput::push(PanelAction a) {
    unsigned int h = head_.load(std::memory_order_relaxed);
    unsigned int t = tail_.load(std::memory_order_acquire);
    if ((h - t) >= kQueueCap) return false; // overflow: drop (defined policy)
    queue_[h % kQueueCap] = a;
    head_.store(h + 1, std::memory_order_release);
    return true;
}

bool GpioPanelInput::pollAction(PanelAction& out) {
    unsigned int t = tail_.load(std::memory_order_relaxed);
    unsigned int h = head_.load(std::memory_order_acquire);
    if (t == h) return false;
    out = queue_[t % kQueueCap];
    tail_.store(t + 1, std::memory_order_release);
    return true;
}

#if defined(__linux__)
// Requests CLK/DT/KEY as pulled-up inputs. Done synchronously in start() so a
// failure (line busy, no permission) is reported to the caller instead of
// leaving a "running" panel that never sees an edge.
bool GpioPanelInput::requestLines() {
#if ZERO_GPIO_V2
    gpio_v2_line_request req{};
    std::snprintf(req.consumer, sizeof(req.consumer), "zero-os-panel");
    req.num_lines = 3;
    req.offsets[0] = clkGpio_;
    req.offsets[1] = dtGpio_;
    req.offsets[2] = keyGpio_;
    req.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    if (ioctl(chipFd_, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
        std::fprintf(stderr, "[zero-os] panel: GPIO line request failed: %s\n", std::strerror(errno));
        return false;
    }
    lineFd_ = req.fd;
#else
    gpiohandle_request req{};
    std::snprintf(req.consumer, sizeof(req.consumer), "zero-os-panel");
    req.num_lines = 3;
    req.lineoffsets[0] = clkGpio_;
    req.lineoffsets[1] = dtGpio_;
    req.lineoffsets[2] = keyGpio_;
    req.flags = GPIOHANDLE_REQUEST_INPUT;
#if defined(GPIOHANDLE_REQUEST_BIAS_PULL_UP)
    req.flags |= GPIOHANDLE_REQUEST_BIAS_PULL_UP;
#endif
    if (ioctl(chipFd_, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        std::fprintf(stderr, "[zero-os] panel: GPIO line request failed: %s\n", std::strerror(errno));
        return false;
    }
    lineFd_ = req.fd;
#endif
    return true;
}

bool GpioPanelInput::readLines(bool& clk, bool& dt, bool& key) {
#if ZERO_GPIO_V2
    gpio_v2_line_values vals{};
    vals.mask = 0x7;
    if (ioctl(lineFd_, GPIO_V2_LINE_GET_VALUES_IOCTL, &vals) != 0) return false;
    clk = (vals.bits & (1ull << 0)) != 0;
    dt = (vals.bits & (1ull << 1)) != 0;
    key = (vals.bits & (1ull << 2)) != 0;
#else
    gpiohandle_data vals{};
    if (ioctl(lineFd_, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &vals) != 0) return false;
    clk = vals.values[0] != 0;
    dt = vals.values[1] != 0;
    key = vals.values[2] != 0;
#endif
    return true;
}

void GpioPanelInput::run() {
    // Poll values every 1 ms (simple, kernel-version independent).
    // Lines idle high (pull-ups); the EC11 switch shorts KEY to ground, so a
    // press is a LOW level.
    {
        bool clk = true, dt = true, key = true;
        if (readLines(clk, dt, key)) {
            quad_.sync(clk, dt); // start from the detent the knob actually rests in
            prevClk_ = clk;
            prevDt_ = dt;
        }
    }
    bool reportedReadError = false;
    while (running_) {
        bool clk = true, dt = true, key = true;
        if (readLines(clk, dt, key)) {
            if (clk != prevClk_ || dt != prevDt_) {
                // Clockwise (CLK leads) decodes as +1 = Next; the panel setting
                // "reverse encoder" flips it for differently wired knobs.
                int step = quad_.feed(clk, dt);
                if (step > 0) push(PanelAction::Next);
                else if (step < 0) push(PanelAction::Prev);
            }
            prevClk_ = clk;
            prevDt_ = dt;
            std::uint32_t nowMs = static_cast<std::uint32_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count());
            KeyEvent ke = key_.feed(!key, nowMs); // pressed = low
            if (ke == KeyEvent::ShortPress) push(PanelAction::Select);
            else if (ke == KeyEvent::LongPress) push(PanelAction::Back);
            prevKey_ = key;
        } else if (!reportedReadError) { // a persistent failure must not be silent
            reportedReadError = true;
            std::fprintf(stderr, "[zero-os] panel: GPIO read failed: %s\n", std::strerror(errno));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
#else
void GpioPanelInput::run() {}
#endif

} // namespace zero::ui
