// ZERO-OS — drawing helpers of the panel on top of Ssd1306Display: a clipped,
// movable canvas, measured proportional text, icons, dials, bars and curves.
// Pure drawing, UI thread only, no heap: labels are built in fixed buffers.
//
// Text on a lit surface (`on` = false, or inverted afterwards) uses the faces
// with one-pixel strokes, Tiny and Text, or the 12 px Big one, and keeps at
// least one lit pixel around it. Bold 7 px letters fill in when inverted.
#pragma once

#include "ui/gfx_font.h"
#include "ui/ssd1306.h"

#include <cstdint>
#include <functional>
#include <string_view>

namespace zero::ui::gfx {

constexpr int kWidth = static_cast<int>(Ssd1306Display::kWidth);
constexpr int kHeight = static_cast<int>(Ssd1306Display::kHeight);

struct Rect { int x = 0, y = 0, w = 0, h = 0; };

// Short text in a fixed buffer. What does not fit is dropped, never split
// into the next string.
class Str {
public:
    static constexpr unsigned kMax = 63;
    Str() = default;
    Str(std::string_view s) { add(s); }           // NOLINT: implicit on purpose
    Str(const char* s) { add(std::string_view(s)); } // NOLINT
    Str& add(std::string_view s) {
        for (char c : s)
            if (n_ < kMax) buf_[n_++] = c;
        return *this;
    }
    Str& add(int value);
    Str& upper() {
        for (unsigned i = 0; i < n_; ++i)
            if (buf_[i] >= 'a' && buf_[i] <= 'z') buf_[i] = static_cast<char>(buf_[i] - 'a' + 'A');
        return *this;
    }
    void pop() { if (n_ > 0) --n_; }
    bool empty() const { return n_ == 0; }
    unsigned size() const { return n_; }
    char back() const { return n_ ? buf_[n_ - 1] : '\0'; }
    operator std::string_view() const { return {buf_, n_}; } // NOLINT

private:
    char buf_[kMax] = {};
    unsigned n_ = 0;
};

Str upper(std::string_view s);
Str number(int value);

enum class Tone : std::uint8_t { Light, Half, Solid }; // 25, 50 and 100 % of the pixels

// A window onto the framebuffer: everything clips to it, and its content can
// be drawn shifted. Cheap to copy.
class Canvas {
public:
    explicit Canvas(Ssd1306Display& d) : fb_(d.pixels()) { setRows(0, kHeight); }

    // The same coordinates, seen through `r` as well.
    Canvas clipped(Rect r) const;
    // Everything drawn through the result lands (dx, dy) further right/down;
    // the clip window stays where it is.
    Canvas shifted(int dx, int dy) const {
        Canvas c = *this;
        c.dx_ += dx;
        c.dy_ += dy;
        return c;
    }
    Rect clip() const { return {x0_ - dx_, y0_ - dy_, x1_ - x0_, y1_ - y0_}; } // in this canvas' coordinates
    Rect onFrame(Rect r) const { return {r.x + dx_, r.y + dy_, r.w, r.h}; }

    // Up to 32 vertical pixels at column x, bit 0 at row y.
    void column(int x, int y, std::uint32_t bits, bool on = true) const;
    void fill(int x, int y, int w, int h, bool on = true) const;
    void fill(Rect r, bool on = true) const { fill(r.x, r.y, r.w, r.h, on); }
    void invert(Rect r) const;
    void dot(int x, int y, bool on = true) const { column(x, y, 1u, on); }
    void line(int x0, int y0, int x1, int y1, bool on = true) const;
    // Rows y0..y1-1 of one column in a dither pattern.
    void shade(int x, int y0, int y1, Tone tone) const;

private:
    void setRows(int y0, int y1);
    void apply(int x, std::uint64_t mask, bool on) const;

    std::uint8_t* fb_;
    int x0_ = 0, y0_ = 0, x1_ = kWidth, y1_ = kHeight; // absolute clip window
    int dx_ = 0, dy_ = 0;
    std::uint64_t rows_ = ~0ull; // bit y set = row y is inside the window
};

// Layout check for tests: receives every string drawn on this thread, where it
// landed and whether its window cut a glyph. nullptr = off.
struct TextMark {
    Rect box; // absolute, capitals plus descenders
    bool cut = false;
    Font font = Font::Text;
    std::string_view text;
};
using TextProbe = std::function<void(const TextMark&)>;
void setTextProbe(const TextProbe* probe);

int textWidth(Font font, std::string_view text);
// Draws `text` with its capital height starting at row y. Returns the x after
// the last glyph (without trailing space).
int drawText(const Canvas& c, int x, int y, std::string_view text, Font font, bool on = true);
int drawTextRight(const Canvas& c, int right, int y, std::string_view text, Font font, bool on = true);
void drawTextCentered(const Canvas& c, int centre, int y, std::string_view text, Font font, bool on = true);

// The text itself when it fits, otherwise shortened with "..", "" when not
// even one letter fits.
Str fitText(Font font, std::string_view text, int maxWidth);
// As many leading letters as fit, without dots: for places so narrow that the
// dots would take the room of the letters that tell one word from another.
Str headOf(Font font, std::string_view text, int maxWidth);
// Largest face `text` fits in: Big, then `middle`, then Text (Text also when
// nothing fits). Pass Text as `middle` for text on a lit surface.
Font headlineFont(std::string_view text, int maxWidth, Font middle = Font::TextBold);
// Headline in the largest face that fits, vertically centred in a Big-high row;
// shortened when even Text is too wide.
int drawHeadline(const Canvas& c, int x, int y, int maxWidth, std::string_view text, bool on = true);
// A name in a box: one line in Big, else two bold lines broken at a space,
// else one shortened line. Returns the row after the text.
int drawName(const Canvas& c, Rect box, std::string_view text);
// Text in a window of `width` pixels: still when it fits, otherwise it scrolls
// by `phase` pixels in a loop with a gap. Glyphs enter and leave at the window
// edges only.
void drawMarquee(const Canvas& c, int x, int y, int width, std::string_view text, Font font,
                 unsigned phase, bool on = true);

void drawBitmap(const Canvas& c, int x, int y, const IconBitmap& bitmap, bool on = true);
void drawIcon(const Canvas& c, int x, int y, Icon icon, bool on = true);

// Filled rectangle / outline with single-pixel rounded corners.
void fillRound(const Canvas& c, Rect r, bool on = true);
void drawRound(const Canvas& c, Rect r, bool on = true);
void dottedH(const Canvas& c, int x0, int x1, int y, int step = 2, bool on = true);
void dottedV(const Canvas& c, int x, int y0, int y1, int step = 2, bool on = true);

// Rotary dial of radius r around (cx, cy): 270 degree track, filled arc from
// the start (or from the centre when bipolar) to `value` (0..1). `thickness`
// is the width of the arc; `pointer` adds the hand, otherwise the middle stays
// free for a number.
void drawDial(const Canvas& c, int cx, int cy, int r, float value, bool bipolar, int thickness, bool pointer);
// Horizontal value bar: a dotted track with a solid fill, from the left or
// from the centre.
void drawBar(const Canvas& c, Rect r, float value, bool bipolar);
// Joins the points of a curve y[0..n) starting at x0.
void drawTrace(const Canvas& c, int x0, const int* y, int n, bool on = true);

} // namespace zero::ui::gfx
