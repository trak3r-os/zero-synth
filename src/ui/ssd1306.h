// ZERO-OS — SSD1306 128x64 OLED framebuffer + I2C flush (Linux /dev/i2c-N).
// Hardware-independent drawing (framebuffer + original 5x7 font) so it is
// unit-tested on the host; only flush() touches hardware and runs on the UI
// worker thread, never in the audio thread. Absent device -> flush() false,
// panel keeps working headless.
#pragma once

#include <cstddef>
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

    // Graphics primitives (all clip to the 128x64 frame). `on` = lit pixel.
    void drawLine(int x0, int y0, int x1, int y1, bool on = true);
    void drawRect(int x, int y, int w, int h, bool on = true);  // outline
    void fillRect(int x, int y, int w, int h, bool on = true);
    void invertRect(int x, int y, int w, int h);
    // Text at an integer scale (1 = 5x7 glyphs on a 6 px advance). `on` false
    // draws dark text, for use on a filled bar.
    void drawTextScaled(int x, int y, const std::string& text, unsigned int scale = 1, bool on = true);
    static int textWidth(const std::string& text, unsigned int scale = 1) {
        return text.empty() ? 0 : static_cast<int>(text.size()) * 6 * static_cast<int>(scale) - static_cast<int>(scale);
    }

    const std::uint8_t* frame() const { return fb_.data(); }

    // Linux: open /dev/i2c-<bus> at address (default 0x3C) and push the
    // framebuffer with page addressing. Returns false when unavailable.
    bool openI2c(unsigned int bus, std::uint8_t address = 0x3C);
    bool flush();
    void closeI2c();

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
    bool sendCommands(const std::uint8_t* cmds, std::size_t n);
    void applyState(); // push contrast / orientation / power after the init sequence

    std::vector<std::uint8_t> fb_; // 128x64/8 = 1024 bytes, page-major
    int i2cFd_ = -1;
    std::uint8_t contrast_ = 0xCF;
    bool powered_ = true;
    bool flipped_ = false;
    unsigned commandErrors_ = 0;
};

} // namespace zero::ui
