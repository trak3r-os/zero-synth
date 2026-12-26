#include "ui/gpio_panel_input.h"

#if defined(__linux__)
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <chrono>
#include <ctime>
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
    const std::uint64_t input = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    req.config.flags = input | GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING;
    req.event_buffer_size = 256; // a fast spin with bouncing contacts while the thread waits for the CPU
    edges_ = ioctl(chipFd_, GPIO_V2_GET_LINE_IOCTL, &req) >= 0;
    if (!edges_) req.config.flags = input; // no interrupts on these lines: poll all the time
    if (!edges_ && ioctl(chipFd_, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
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

namespace {
std::uint32_t monotonicMs() { // the clock of the edge events
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(t.tv_sec) * 1000u + static_cast<std::uint64_t>(t.tv_nsec) / 1000000u);
}
} // namespace

// New levels of the encoder lines.
void GpioPanelInput::turn(bool clk, bool dt) {
    if (clk == prevClk_ && dt == prevDt_) return;
    prevClk_ = clk;
    prevDt_ = dt;
    // Clockwise (CLK leads) decodes as +1 = Next; the panel setting
    // "reverse encoder" flips it for differently wired knobs.
    const int step = quad_.feed(clk, dt);
    if (step > 0) push(PanelAction::Next);
    else if (step < 0) push(PanelAction::Prev);
}

// The level of the key line at a moment; also called while nothing changes,
// because bounces and holds are a matter of time.
void GpioPanelInput::key(bool level, std::uint32_t ms) {
    const auto feed = [&](bool l) {
        const KeyEvent ke = key_.feed(!l, ms); // pressed = low
        if (ke == KeyEvent::ShortPress) push(PanelAction::Select);
        else if (ke == KeyEvent::LongPress) push(PanelAction::Back);
    };
    if (level != prevKey_) {
        feed(prevKey_); // it was like this until now: a late reader still sees a real press
        prevKey_ = level;
        keyQuiet_ = 0;
    } else if (keyQuiet_ < kKeyQuiet) {
        ++keyQuiet_;
    }
    feed(level);
}

// Waits for edges and follows them in the order they happened. The kernel
// notes every edge when it comes, so none is missed while the audio thread has
// the CPU, and a knob at rest costs nothing. (Sampling the lines every
// millisecond took 7 % of a Pi Zero and could skip levels under load.)
bool GpioPanelInput::followEdges() {
#if ZERO_GPIO_V2
    pollfd p{lineFd_, POLLIN, 0};
    const bool timing = !prevKey_ || keyQuiet_ < kKeyQuiet;
    const int ready = ::poll(&p, 1, timing ? kTimingMs : kRestMs);
    if (ready < 0) return errno == EINTR;
    if (ready == 0) { // quiet: the real levels, in case an edge got lost
        bool clk = prevClk_, dt = prevDt_, k = prevKey_;
        if (!readLines(clk, dt, k)) return false;
        turn(clk, dt);
        if (!timing && clk && dt) quad_.sync(clk, dt); // resting in a detent: forget half steps
        key(k, monotonicMs());
        return true;
    }
    gpio_v2_line_event events[16];
    const ssize_t got = ::read(lineFd_, events, sizeof(events));
    if (got < static_cast<ssize_t>(sizeof(events[0]))) return false;
    for (std::size_t i = 0; i < static_cast<std::size_t>(got) / sizeof(events[0]); ++i) {
        const bool level = events[i].id == GPIO_V2_LINE_EVENT_RISING_EDGE;
        if (events[i].offset == clkGpio_) turn(level, prevDt_);
        else if (events[i].offset == dtGpio_) turn(prevClk_, level);
        else if (events[i].offset == keyGpio_) key(level, static_cast<std::uint32_t>(events[i].timestamp_ns / 1000000u));
    }
    return true;
#else
    return false;
#endif
}

void GpioPanelInput::run() {
    // Lines idle high (pull-ups); the EC11 switch shorts KEY to ground, so a
    // press is a LOW level.
    {
        bool clk = true, dt = true, k = true;
        if (readLines(clk, dt, k)) {
            quad_.sync(clk, dt); // start from the detent the knob actually rests in
            prevClk_ = clk;
            prevDt_ = dt;
        }
    }
    bool reportedReadError = false;
    while (running_) {
        if (edges_) {
            edges_ = followEdges();
            if (edges_) continue;
            std::fprintf(stderr, "[zero-os] panel: no GPIO edge events (%s), sampling instead\n", std::strerror(errno));
        }
        // Without edge events: sample the levels every millisecond.
        bool clk = true, dt = true, k = true;
        if (readLines(clk, dt, k)) {
            turn(clk, dt);
            key(k, monotonicMs());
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
