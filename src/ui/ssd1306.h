// ZERO-OS — SSD1306 128x64 OLED framebuffer + I2C flush (Linux /dev/i2c-N).
// Hardware-independent drawing (framebuffer, primitives, plain 5x7 text; the
// panel's own typography is in gfx.h) so it is unit-tested on the host; only
// flush() touches hardware and runs on the UI worker thread, never in the
// audio thread. Absent device -> flush() false, panel keeps working headless.
//
// flush() sends only what changed: it keeps a copy of the controller's RAM and
// writes, per 8-pixel page, the column ranges that differ. A whole frame is
// 1 KB (about 25 ms of bus time at 400 kHz, 95 ms at the Pi's default 100 kHz);
// moving a menu highlight or a scope trace is a fraction of that.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace zero::ui {

class Ssd1306Display {
public:
    static constexpr unsigned int kWidth = 128;
    static constexpr unsigned int kHeight = 64;

    Ssd1306Display() { clear(); }

    void clear();
    // Draw text with the built-in 5x7 font at pixel (x, y), 8 px advance.
    void drawText(unsigned int x, unsigned int y, const std::string& text);
    void setPixel(unsigned int x, unsigned int y, bool on = true);

    // Graphics primitives (all clip to the 128x64 frame). `on` = lit pixel.
    void drawLine(int x0, int y0, int x1, int y1, bool on = true);
    void drawRect(int x, int y, int w, int h, bool on = true);  // outline
    void fillRect(int x, int y, int w, int h, bool on = true);
    void invertRect(int x, int y, int w, int h);
    // Text at an integer scale (1 = 5x7 glyphs on a 6 px advance). `on` false
    // draws dark text, for use on a filled bar.
    void drawTextScaled(int x, int y, const std::string& text, unsigned int scale = 1, bool on = true);
    // Sets (or clears) up to 16 vertical pixels at column x, bit 0 at row y.
    // Clips; the fast path for glyphs and icons.
    void blitColumn(int x, int y, std::uint32_t bits, bool on = true);
    bool pixel(int x, int y) const {
        return x >= 0 && y >= 0 && x < static_cast<int>(kWidth) && y < static_cast<int>(kHeight) &&
               ((fb_[(static_cast<unsigned>(y) / 8) * kWidth + static_cast<unsigned>(x)] >> (y % 8)) & 1u);
    }
    static int textWidth(const std::string& text, unsigned int scale = 1) {
        return text.empty() ? 0 : static_cast<int>(text.size()) * 6 * static_cast<int>(scale) - static_cast<int>(scale);
    }

    const std::uint8_t* frame() const { return fb_.data(); }
    std::uint8_t* pixels() { return fb_.data(); } // page-major, for gfx::Canvas and whole-frame effects

    // One I2C write transaction (control byte first); false on failure.
    using Transport = std::function<bool(const std::uint8_t* data, std::size_t n)>;
    // Linux: open /dev/i2c-<bus> at address (default 0x3C) and initialize the
    // controller. Returns false when unavailable.
    bool openI2c(unsigned int bus, std::uint8_t address = 0x3C);
    // Any other way to reach a controller (tests use a simulated one). Runs the
    // same init sequence. False when the first writes fail.
    bool openTransport(Transport transport);
    void closeI2c();
    bool connected() const { return transport_ != nullptr; }

    // Sends the parts of the framebuffer the controller does not show yet.
    // Returns false when headless or when a write failed. After any failed
    // write (this or a command) the next flush starts from nothing: it repeats
    // the init sequence, because a display that lost its supply comes back
    // switched off and in another addressing mode, and sends the whole frame.
    bool flush();
    // Forget what the controller shows: the next flush sends the whole frame.
    void invalidate() { synced_ = false; }
    // Marks one of the 8 pages for a rewrite even if unchanged. The worker
    // walks through them slowly, so a glitch on the bus cannot leave a wrong
    // pixel on a still screen for good.
    void refreshPage(unsigned page) { stalePages_ |= static_cast<std::uint8_t>(1u << (page & 7u)); }
    // Bytes handed to the bus since construction, I2C address bytes included.
    std::uint64_t bytesSent() const { return bytesSent_; }

    // Panel controls. The values are remembered so they survive (re)opening
    // the bus, and they are tracked even headless, which keeps the logic that
    // drives them testable. Each call talks to the controller only when the
    // value actually changed.
    void setContrast(std::uint8_t value);  // 0x81 command, 0..255
    void setPower(bool on);                // display on/off (0xAF / 0xAE); RAM is kept
    void setFlip(bool flipped);            // rotate the picture 180 degrees
    std::uint8_t contrast() const { return contrast_; }
    bool powered() const { return powered_; }
    bool flipped() const { return flipped_; }
    unsigned commandErrors() const { return commandErrors_; } // failed I2C command writes

private:
    bool write(const std::uint8_t* data, std::size_t n);
    bool initController();
    bool sendCommands(const std::uint8_t* cmds, std::size_t n);
    void applyState(); // push contrast / orientation / power after the init sequence

    static constexpr std::size_t kFrameBytes = kWidth * kHeight / 8;
    std::array<std::uint8_t, kFrameBytes> fb_{};    // page-major
    std::array<std::uint8_t, kFrameBytes> shown_{}; // what the controller's RAM holds
    bool synced_ = false;                           // shown_ is valid
    bool lost_ = false;                             // a write failed: initialize again
    std::uint8_t stalePages_ = 0;
    std::uint64_t bytesSent_ = 0;
    Transport transport_;
    int i2cFd_ = -1;
    std::uint8_t contrast_ = 0xCF;
    bool powered_ = true;
    bool flipped_ = false;
    unsigned commandErrors_ = 0;
};

} // namespace zero::ui
