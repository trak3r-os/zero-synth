#include "ui/ssd1306.h"

#if defined(__linux__)
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#endif

#include <cstdio>
#include <cstring>
#include <utility>

namespace zero::ui {

namespace {
// Original 5x7 font, ASCII 32..95 (space.._) + digits are inside that range;
// lowercase maps to uppercase, anything else renders as '?'. The panel text
// uses '[' ']' (macro bars), '^' (edit hint) and '_' (engine ids). Each glyph is
// 5 column bytes, bit 0 = top row. Designed for this project (MIT).
constexpr std::uint8_t kFont[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // space
    {0x00,0x00,0x5F,0x00,0x00}, // !
    {0x03,0x00,0x03,0x00,0x00}, // "
    {0x14,0x7F,0x14,0x7F,0x14}, // #
    {0x24,0x2A,0x7F,0x2A,0x12}, // $
    {0x23,0x13,0x08,0x64,0x62}, // %
    {0x36,0x49,0x55,0x22,0x50}, // &
    {0x03,0x00,0x00,0x00,0x00}, // '
    {0x00,0x1C,0x22,0x41,0x00}, // (
    {0x00,0x41,0x22,0x1C,0x00}, // )
    {0x08,0x2A,0x1C,0x2A,0x08}, // *
    {0x08,0x08,0x3E,0x08,0x08}, // +
    {0x00,0x50,0x30,0x00,0x00}, // ,
    {0x08,0x08,0x08,0x08,0x08}, // -
    {0x00,0x60,0x60,0x00,0x00}, // .
    {0x40,0x20,0x10,0x08,0x01}, // /
    {0x3E,0x51,0x49,0x45,0x3E}, // 0
    {0x00,0x42,0x7F,0x40,0x00}, // 1
    {0x42,0x61,0x51,0x49,0x46}, // 2
    {0x21,0x41,0x45,0x4B,0x31}, // 3
    {0x18,0x14,0x12,0x7F,0x10}, // 4
    {0x27,0x45,0x45,0x45,0x39}, // 5
    {0x3C,0x4A,0x49,0x49,0x30}, // 6
    {0x01,0x71,0x09,0x05,0x03}, // 7
    {0x36,0x49,0x49,0x49,0x36}, // 8
    {0x06,0x49,0x49,0x29,0x1E}, // 9
    {0x00,0x36,0x36,0x00,0x00}, // :
    {0x00,0x56,0x36,0x00,0x00}, // ;
    {0x08,0x14,0x22,0x41,0x00}, // <
    {0x14,0x14,0x14,0x14,0x14}, // =
    {0x00,0x41,0x22,0x14,0x08}, // >
    {0x02,0x01,0x51,0x09,0x06}, // ?
    {0x32,0x49,0x79,0x41,0x3E}, // @
    {0x7E,0x09,0x09,0x09,0x7E}, // A
    {0x7F,0x49,0x49,0x49,0x36}, // B
    {0x3E,0x41,0x41,0x41,0x22}, // C
    {0x7F,0x41,0x41,0x22,0x1C}, // D
    {0x7F,0x49,0x49,0x49,0x41}, // E
    {0x7F,0x09,0x09,0x09,0x01}, // F
    {0x3E,0x41,0x49,0x49,0x7A}, // G
    {0x7F,0x08,0x08,0x08,0x7F}, // H
    {0x00,0x41,0x7F,0x41,0x00}, // I
    {0x20,0x40,0x41,0x3F,0x01}, // J
    {0x7F,0x08,0x14,0x22,0x41}, // K
    {0x7F,0x40,0x40,0x40,0x40}, // L
    {0x7F,0x02,0x0C,0x02,0x7F}, // M
    {0x7F,0x04,0x08,0x10,0x7F}, // N
    {0x3E,0x41,0x41,0x41,0x3E}, // O
    {0x7F,0x09,0x09,0x09,0x06}, // P
    {0x3E,0x41,0x51,0x21,0x5E}, // Q
    {0x7F,0x09,0x19,0x29,0x46}, // R
    {0x46,0x49,0x49,0x49,0x31}, // S
    {0x01,0x01,0x7F,0x01,0x01}, // T
    {0x3F,0x40,0x40,0x40,0x3F}, // U
    {0x1F,0x20,0x40,0x20,0x1F}, // V
    {0x3F,0x40,0x38,0x40,0x3F}, // W
    {0x63,0x14,0x08,0x14,0x63}, // X
    {0x07,0x08,0x70,0x08,0x07}, // Y
    {0x61,0x51,0x49,0x45,0x43}, // Z
    {0x00,0x7F,0x41,0x41,0x00}, // [
    {0x01,0x06,0x08,0x30,0x40}, // backslash
    {0x00,0x41,0x41,0x7F,0x00}, // ]
    {0x04,0x02,0x01,0x02,0x04}, // ^
    {0x40,0x40,0x40,0x40,0x40}, // _
};

std::uint8_t glyphIndex(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (c >= 32 && c <= 95) return static_cast<std::uint8_t>(c - 32);
    return static_cast<std::uint8_t>('?' - 32);
}
} // namespace

void Ssd1306Display::clear() { fb_.fill(0x00); }

void Ssd1306Display::blitColumn(int x, int y, std::uint32_t bits, bool on) {
    if (x < 0 || x >= static_cast<int>(kWidth) || y <= -16 || y >= static_cast<int>(kHeight)) return;
    if (y < 0) { bits >>= -y; y = 0; }
    const unsigned page = static_cast<unsigned>(y) / 8u;
    bits <<= static_cast<unsigned>(y) % 8u;
    for (unsigned p = page; bits != 0 && p < kHeight / 8; ++p, bits >>= 8) {
        std::uint8_t& b = fb_[p * kWidth + static_cast<unsigned>(x)];
        const std::uint8_t m = static_cast<std::uint8_t>(bits & 0xFFu);
        b = on ? static_cast<std::uint8_t>(b | m) : static_cast<std::uint8_t>(b & ~m);
    }
}

void Ssd1306Display::setPixel(unsigned int x, unsigned int y, bool on) {
    if (x >= kWidth || y >= kHeight) return;
    unsigned int page = y / 8;
    std::uint8_t mask = static_cast<std::uint8_t>(1u << (y % 8));
    std::uint8_t& b = fb_[page * kWidth + x];
    if (on) b |= mask; else b &= static_cast<std::uint8_t>(~mask);
}

void Ssd1306Display::drawLine(int x0, int y0, int x1, int y1, bool on) {
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    const int dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (x0 >= 0 && y0 >= 0) setPixel(static_cast<unsigned>(x0), static_cast<unsigned>(y0), on);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Ssd1306Display::fillRect(int x, int y, int w, int h, bool on) {
    if (w <= 0) return;
    for (int row = 0; row < h; row += 16) {
        const int n = h - row < 16 ? h - row : 16;
        const std::uint32_t bits = (1u << n) - 1u;
        for (int i = 0; i < w; ++i) blitColumn(x + i, y + row, bits, on);
    }
}

void Ssd1306Display::drawRect(int x, int y, int w, int h, bool on) {
    if (w <= 0 || h <= 0) return;
    fillRect(x, y, w, 1, on);
    fillRect(x, y + h - 1, w, 1, on);
    fillRect(x, y, 1, h, on);
    fillRect(x + w - 1, y, 1, h, on);
}

void Ssd1306Display::invertRect(int x, int y, int w, int h) {
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            const int px = x + i, py = y + j;
            if (px < 0 || py < 0 || px >= static_cast<int>(kWidth) || py >= static_cast<int>(kHeight)) continue;
            fb_[(static_cast<unsigned>(py) / 8) * kWidth + static_cast<unsigned>(px)] ^=
                static_cast<std::uint8_t>(1u << (static_cast<unsigned>(py) % 8));
        }
    }
}

void Ssd1306Display::drawTextScaled(int x, int y, const std::string& text, unsigned int scale, bool on) {
    if (scale == 0) scale = 1;
    int cx = x;
    for (char c : text) {
        const std::uint8_t* g = kFont[glyphIndex(c)];
        for (unsigned int col = 0; col < 5; ++col)
            for (unsigned int row = 0; row < 7; ++row)
                if (g[col] & (1u << row))
                    fillRect(cx + static_cast<int>(col * scale), y + static_cast<int>(row * scale),
                             static_cast<int>(scale), static_cast<int>(scale), on);
        cx += static_cast<int>(6 * scale);
        if (cx >= static_cast<int>(kWidth)) break;
    }
}

void Ssd1306Display::drawText(unsigned int x, unsigned int y, const std::string& text) {
    unsigned int cx = x;
    for (char c : text) {
        if (cx + 5 > kWidth) break;
        const std::uint8_t* g = kFont[glyphIndex(c)];
        for (unsigned int col = 0; col < 5; ++col) {
            std::uint8_t bits = g[col];
            for (unsigned int row = 0; row < 7; ++row)
                if (bits & (1u << row)) setPixel(cx + col, y + row, true);
        }
        cx += 6; // 5 px glyph + 1 px spacing
    }
}

// ---- controller ---------------------------------------------------------------

namespace {
// SSD1306 init sequence for 128x64, horizontal addressing mode.
constexpr std::uint8_t kInit[] = {
    0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14,
    0x20, 0x00, 0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1,
    0xDB, 0x40, 0xA4, 0xA6, 0xAF,
};
// Opening another write window costs about this many bytes (address, control
// and six command bytes, then address and control of the data write), so two
// changed runs closer than this are cheaper sent as one.
constexpr unsigned kWindowOverhead = 10;
} // namespace

#if defined(__linux__)
bool Ssd1306Display::openI2c(unsigned int bus, std::uint8_t address) {
    closeI2c();
    char path[24];
    std::snprintf(path, sizeof(path), "/dev/i2c-%u", bus);
    const int fd = ::open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    if (::ioctl(fd, I2C_SLAVE, address) < 0) {
        ::close(fd);
        return false;
    }
    i2cFd_ = fd;
    if (openTransport([fd](const std::uint8_t* data, std::size_t n) {
            return ::write(fd, data, n) == static_cast<ssize_t>(n);
        }))
        return true;
    closeI2c();
    return false;
}

void Ssd1306Display::closeI2c() {
    transport_ = nullptr;
    synced_ = false;
    if (i2cFd_ >= 0) { ::close(i2cFd_); i2cFd_ = -1; }
}
#else
bool Ssd1306Display::openI2c(unsigned int, std::uint8_t) { return false; }
void Ssd1306Display::closeI2c() { transport_ = nullptr; synced_ = false; }
#endif

bool Ssd1306Display::openTransport(Transport transport) {
    transport_ = std::move(transport);
    if (initController()) return true;
    transport_ = nullptr;
    return false;
}

bool Ssd1306Display::initController() {
    synced_ = false;
    std::uint8_t buf[1 + sizeof(kInit)] = {0x00};
    std::memcpy(buf + 1, kInit, sizeof(kInit));
    if (!write(buf, sizeof(buf))) return false;
    lost_ = false;
    applyState();
    return !lost_;
}

bool Ssd1306Display::write(const std::uint8_t* data, std::size_t n) {
    if (!transport_) return false;
    bytesSent_ += n + 1; // + the I2C address byte
    if (transport_(data, n)) return true;
    lost_ = true;
    return false;
}

bool Ssd1306Display::sendCommands(const std::uint8_t* cmds, std::size_t n) {
    if (!transport_ || n == 0 || n > 8) return false;
    std::uint8_t buf[9] = {0x00}; // control byte: command stream
    std::memcpy(buf + 1, cmds, n);
    if (write(buf, 1 + n)) return true;
    ++commandErrors_;
    return false;
}

void Ssd1306Display::applyState() {
    // Orientation: A1/C8 is the normal mounting, A0/C0 rotates 180 degrees.
    const std::uint8_t orient[] = {static_cast<std::uint8_t>(flipped_ ? 0xA0 : 0xA1),
                                   static_cast<std::uint8_t>(flipped_ ? 0xC0 : 0xC8)};
    sendCommands(orient, sizeof(orient));
    const std::uint8_t contrast[] = {0x81, contrast_};
    sendCommands(contrast, sizeof(contrast));
    const std::uint8_t power[] = {static_cast<std::uint8_t>(powered_ ? 0xAF : 0xAE)};
    sendCommands(power, sizeof(power));
}

void Ssd1306Display::setContrast(std::uint8_t value) {
    if (value == contrast_) return;
    contrast_ = value;
    const std::uint8_t cmd[] = {0x81, value};
    sendCommands(cmd, sizeof(cmd));
}

void Ssd1306Display::setPower(bool on) {
    if (on == powered_) return;
    powered_ = on;
    const std::uint8_t cmd[] = {static_cast<std::uint8_t>(on ? 0xAF : 0xAE)};
    sendCommands(cmd, sizeof(cmd));
}

void Ssd1306Display::setFlip(bool flipped) {
    if (flipped == flipped_) return;
    flipped_ = flipped;
    const std::uint8_t cmd[] = {static_cast<std::uint8_t>(flipped ? 0xA0 : 0xA1),
                                static_cast<std::uint8_t>(flipped ? 0xC0 : 0xC8)};
    sendCommands(cmd, sizeof(cmd));
    // The segment remap only acts on data written from now on: send all of it again.
    synced_ = false;
}

bool Ssd1306Display::flush() {
    if (!transport_) return false;
    if (lost_ && !initController()) return false;
    const bool all = !synced_;
    for (unsigned page = 0; page < kHeight / 8; ++page) {
        const std::uint8_t* want = fb_.data() + page * kWidth;
        std::uint8_t* have = shown_.data() + page * kWidth;
        const bool whole = all || (stalePages_ & (1u << page));
        unsigned x = 0;
        while (x < kWidth) {
            while (x < kWidth && !whole && want[x] == have[x]) ++x;
            if (x >= kWidth) break;
            unsigned end = whole ? kWidth : x + 1; // one past the last changed column of this run
            for (unsigned i = end, gap = 0; i < kWidth && gap <= kWindowOverhead; ++i) {
                if (want[i] != have[i]) { end = i + 1; gap = 0; }
                else ++gap;
            }
            const std::uint8_t window[] = {0x00, 0x21, static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(end - 1),
                                           0x22, static_cast<std::uint8_t>(page), static_cast<std::uint8_t>(page)};
            std::uint8_t data[1 + kWidth];
            data[0] = 0x40; // control byte: data stream
            std::memcpy(data + 1, want + x, end - x);
            if (!write(window, sizeof(window)) || !write(data, 1 + end - x)) return false; // see lost_
            std::memcpy(have + x, want + x, end - x);
            x = end;
        }
    }
    synced_ = true;
    stalePages_ = 0;
    return true;
}

} // namespace zero::ui
