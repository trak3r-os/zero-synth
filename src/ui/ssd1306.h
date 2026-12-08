// ZERO-OS — SSD1306 128x64 OLED framebuffer + I2C flush (Linux /dev/i2c-N).
// Hardware-independent drawing (framebuffer + original 5x7 font) so it is
// unit-tested on the host; only flush() touches hardware and runs on the UI
// worker thread, never in the audio thread. Absent device -> flush() false,
// panel keeps working headless.
#pragma once

#include <cstdint>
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

    const std::uint8_t* frame() const { return fb_.data(); }

    // Linux: open /dev/i2c-<bus> at address (default 0x3C) and push the
    // framebuffer with page addressing. Returns false when unavailable.
    bool openI2c(unsigned int bus, std::uint8_t address = 0x3C);
    bool flush();
    void closeI2c();

private:
    std::vector<std::uint8_t> fb_; // 128x64/8 = 1024 bytes, page-major
    int i2cFd_ = -1;
};

} // namespace zero::ui
