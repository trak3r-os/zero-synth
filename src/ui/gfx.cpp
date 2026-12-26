#include "ui/gfx.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace zero::ui::gfx {

// ---- text buffers ---------------------------------------------------------------

Str& Str::add(int value) {
    char digits[12];
    unsigned n = 0;
    unsigned v = value < 0 ? 0u - static_cast<unsigned>(value) : static_cast<unsigned>(value);
    do { digits[n++] = static_cast<char>('0' + v % 10u); v /= 10u; } while (v > 0);
    if (value < 0) digits[n++] = '-';
    while (n > 0) add(std::string_view(&digits[--n], 1));
    return *this;
}

Str upper(std::string_view s) { return Str(s).upper(); }
Str number(int value) { return Str().add(value); }

// ---- canvas ----------------------------------------------------------------------

namespace {
// Rows y..y+h-1 of the frame as a bit mask, bit 0 = top row.
std::uint64_t rowMask(int y, int h) {
    const int a = std::max(y, 0), b = std::min(y + h, kHeight);
    return b <= a ? 0 : (~0ull >> (64 - (b - a))) << a;
}
} // namespace

void Canvas::setRows(int y0, int y1) {
    y0_ = std::clamp(y0, 0, kHeight);
    y1_ = std::clamp(y1, y0_, kHeight);
    rows_ = rowMask(y0_, y1_ - y0_);
}

Canvas Canvas::clipped(Rect r) const {
    Canvas c = *this;
    c.x0_ = std::clamp(r.x + dx_, x0_, x1_);
    c.x1_ = std::clamp(r.x + dx_ + r.w, c.x0_, x1_);
    c.setRows(std::max(r.y + dy_, y0_), std::min(r.y + dy_ + r.h, y1_));
    return c;
}

void Canvas::apply(int x, std::uint64_t mask, bool on) const {
    std::uint8_t* p = fb_ + x;
    for (; mask; mask >>= 8, p += kWidth) {
        const std::uint8_t b = static_cast<std::uint8_t>(mask);
        if (b == 0) continue;
        if (on) *p = static_cast<std::uint8_t>(*p | b);
        else *p = static_cast<std::uint8_t>(*p & ~b);
    }
}

void Canvas::column(int x, int y, std::uint32_t bits, bool on) const {
    x += dx_;
    y += dy_;
    if (x < x0_ || x >= x1_ || y >= kHeight || y <= -32) return;
    const std::uint64_t mask =
        (y >= 0 ? static_cast<std::uint64_t>(bits) << y : static_cast<std::uint64_t>(bits) >> -y) & rows_;
    if (mask) apply(x, mask, on);
}

void Canvas::fill(int x, int y, int w, int h, bool on) const {
    const std::uint64_t mask = rowMask(y + dy_, h) & rows_;
    if (!mask) return;
    const int a = std::max(x + dx_, x0_), b = std::min(x + dx_ + w, x1_);
    for (int i = a; i < b; ++i) apply(i, mask, on);
}

void Canvas::invert(Rect r) const {
    std::uint64_t mask = rowMask(r.y + dy_, r.h) & rows_;
    const int a = std::max(r.x + dx_, x0_), b = std::min(r.x + dx_ + r.w, x1_);
    for (std::uint8_t* p = fb_; mask && a < b; mask >>= 8, p += kWidth)
        if (const std::uint8_t bits = static_cast<std::uint8_t>(mask))
            for (int i = a; i < b; ++i) p[i] = static_cast<std::uint8_t>(p[i] ^ bits);
}

void Canvas::line(int x0, int y0, int x1, int y1, bool on) const {
    const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dot(x0, y0, on);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Canvas::shade(int x, int y0, int y1, Tone tone) const {
    const int ax = x + dx_;
    if (ax < x0_ || ax >= x1_) return;
    std::uint64_t mask = rowMask(y0 + dy_, y1 - y0) & rows_;
    // The pattern is fixed to the glass, so neighbouring areas join without a seam.
    if (tone == Tone::Half) mask &= (ax & 1) ? 0xAAAAAAAAAAAAAAAAull : 0x5555555555555555ull;
    else if (tone == Tone::Light) mask &= (ax & 1) ? 0ull : (ax & 2) ? 0x4444444444444444ull : 0x1111111111111111ull;
    if (mask) apply(ax, mask, true);
}

// ---- text ------------------------------------------------------------------------

namespace {
thread_local const TextProbe* g_probe = nullptr;

void probe(const Canvas& c, int x, int y, int w, Font font, std::string_view text) {
    if (!g_probe || w == 0) return;
    const bool descends = font == Font::Text && text.find_first_of("gjpqy") != std::string_view::npos;
    const Rect box{x, y, w, fontHeight(font) + (descends ? 2 : 0)};
    const Rect window = c.clip();
    TextMark mark;
    mark.cut = x < window.x || y < window.y || x + w > window.x + window.w || y + box.h > window.y + window.h;
    mark.box = c.onFrame(box);
    mark.font = font;
    mark.text = text;
    (*g_probe)(mark);
}

void glyphs(const Canvas& c, int x, int y, std::string_view text, Font font, bool on) {
    const int gap = fontAdvance(font);
    const Rect window = c.clip();
    for (char ch : text) {
        if (x >= window.x + window.w) break;
        const Glyph& g = glyph(font, ch);
        for (int i = 0; i < g.width; ++i)
            if (g.col[i]) c.column(x + i, y, g.col[i], on);
        x += g.width + gap;
    }
}
} // namespace

void setTextProbe(const TextProbe* p) { g_probe = p; }

int textWidth(Font font, std::string_view text) {
    int w = 0;
    for (char c : text) w += glyph(font, c).width + fontAdvance(font);
    return w > 0 ? w - fontAdvance(font) : 0;
}

int drawText(const Canvas& c, int x, int y, std::string_view text, Font font, bool on) {
    const int w = textWidth(font, text);
    probe(c, x, y, w, font, text);
    glyphs(c, x, y, text, font, on);
    return x + w;
}

int drawTextRight(const Canvas& c, int right, int y, std::string_view text, Font font, bool on) {
    const int x = right - textWidth(font, text);
    drawText(c, x, y, text, font, on);
    return x;
}

void drawTextCentered(const Canvas& c, int centre, int y, std::string_view text, Font font, bool on) {
    drawText(c, centre - textWidth(font, text) / 2, y, text, font, on);
}

Str fitText(Font font, std::string_view text, int maxWidth) {
    if (textWidth(font, text) <= maxWidth) return Str(text);
    Str s(text);
    const int dots = textWidth(font, "..") + fontAdvance(font);
    while (!s.empty()) {
        s.pop();
        while (s.back() == ' ' || s.back() == '-') s.pop();
        if (s.empty()) break;
        if (textWidth(font, s) + dots <= maxWidth) return s.add("..");
    }
    return Str();
}

Str headOf(Font font, std::string_view text, int maxWidth) {
    Str s(text);
    while (!s.empty() && (textWidth(font, s) > maxWidth || s.back() == ' ' || s.back() == '-')) s.pop();
    return s;
}

Font headlineFont(std::string_view text, int maxWidth, Font middle) {
    if (textWidth(Font::Big, text) <= maxWidth) return Font::Big;
    if (textWidth(middle, text) <= maxWidth) return middle;
    return Font::Text;
}

int drawHeadline(const Canvas& c, int x, int y, int maxWidth, std::string_view text, bool on) {
    const Font f = headlineFont(text, maxWidth, on ? Font::TextBold : Font::Text);
    const int dy = (fontHeight(Font::Big) - fontHeight(f) + 1) / 2;
    return drawText(c, x, y + dy, fitText(f, text, maxWidth), f, on);
}

int drawName(const Canvas& c, Rect box, std::string_view text) {
    if (textWidth(Font::Big, text) <= box.w) {
        drawText(c, box.x, box.y, text, Font::Big);
        return box.y + fontHeight(Font::Big);
    }
    // The break that leaves the two lines most alike in length.
    std::size_t best = std::string_view::npos;
    int bestWidth = 1 << 20;
    for (std::size_t i = 1; i + 1 < text.size(); ++i) {
        if (text[i] != ' ') continue;
        const int w = std::max(textWidth(Font::TextBold, text.substr(0, i)),
                               textWidth(Font::TextBold, text.substr(i + 1)));
        if (w < bestWidth) { bestWidth = w; best = i; }
    }
    if (best != std::string_view::npos && bestWidth <= box.w && box.h >= 16) {
        drawText(c, box.x, box.y, text.substr(0, best), Font::TextBold);
        drawText(c, box.x, box.y + 9, text.substr(best + 1), Font::TextBold);
        return box.y + 16;
    }
    drawHeadline(c, box.x, box.y, box.w, text);
    return box.y + fontHeight(Font::Big);
}

void drawMarquee(const Canvas& c, int x, int y, int width, std::string_view text, Font font,
                 unsigned phase, bool on) {
    const int w = textWidth(font, text);
    if (w <= width) { drawText(c, x, y, text, font, on); return; }
    probe(c, x, y, width, font, text);
    const int loop = w + 16;
    const int shift = static_cast<int>(phase % static_cast<unsigned>(loop));
    const Canvas window = c.clipped({x, y, width, 16});
    glyphs(window, x - shift, y, text, font, on);
    glyphs(window, x - shift + loop, y, text, font, on);
}

// ---- shapes ----------------------------------------------------------------------

void drawBitmap(const Canvas& c, int x, int y, const IconBitmap& b, bool on) {
    for (int i = 0; i < b.width; ++i)
        if (b.col[i]) c.column(x + i, y, b.col[i], on);
}

void drawIcon(const Canvas& c, int x, int y, Icon icon, bool on) { drawBitmap(c, x, y, iconBitmap(icon), on); }

void fillRound(const Canvas& c, Rect r, bool on) {
    if (r.w < 3 || r.h < 3) { c.fill(r, on); return; }
    c.fill(r.x, r.y + 1, 1, r.h - 2, on);
    c.fill(r.x + 1, r.y, r.w - 2, r.h, on);
    c.fill(r.x + r.w - 1, r.y + 1, 1, r.h - 2, on);
}

void drawRound(const Canvas& c, Rect r, bool on) {
    if (r.w < 3 || r.h < 3) { c.fill(r, on); return; }
    c.fill(r.x + 1, r.y, r.w - 2, 1, on);
    c.fill(r.x + 1, r.y + r.h - 1, r.w - 2, 1, on);
    c.fill(r.x, r.y + 1, 1, r.h - 2, on);
    c.fill(r.x + r.w - 1, r.y + 1, 1, r.h - 2, on);
}

void dottedH(const Canvas& c, int x0, int x1, int y, int step, bool on) {
    for (int x = x0; x < x1; x += step) c.dot(x, y, on);
}

void dottedV(const Canvas& c, int x, int y0, int y1, int step, bool on) {
    for (int y = y0; y < y1; y += step) c.dot(x, y, on);
}

namespace {
constexpr int kDialSteps = 96; // enough for a closed arc up to radius 19
struct Direction { float x, y; };

// Unit vectors along the dial's track: 0 at 7 o'clock, clockwise over 270
// degrees, y downwards. Computed once: sine and cosine are library calls.
const std::array<Direction, kDialSteps + 1>& dialTrack() {
    static const std::array<Direction, kDialSteps + 1> track = [] {
        std::array<Direction, kDialSteps + 1> t{};
        for (int i = 0; i <= kDialSteps; ++i) {
            const float a = (0.75f + 1.5f * static_cast<float>(i) / kDialSteps) * 3.14159265f;
            t[static_cast<std::size_t>(i)] = {std::cos(a), std::sin(a)};
        }
        return t;
    }();
    return track;
}

int nearest(float v) { return static_cast<int>(v + (v < 0.0f ? -0.5f : 0.5f)); }
} // namespace

void drawDial(const Canvas& c, int cx, int cy, int r, float value, bool bipolar, int thickness, bool pointer) {
    const auto& track = dialTrack();
    value = std::clamp(value, 0.0f, 1.0f);
    auto plot = [&](int step, float radius) {
        const Direction& u = track[static_cast<std::size_t>(step)];
        c.dot(cx + nearest(u.x * radius), cy + nearest(u.y * radius));
    };
    const float rf = static_cast<float>(r);
    const int dots = r >= 14 ? 24 : 12;
    for (int i = 0; i <= dots; ++i) plot(i * kDialSteps / dots, rf);
    const int at = nearest(value * kDialSteps);
    const int from = bipolar ? std::min(kDialSteps / 2, at) : 0;
    const int to = bipolar ? std::max(kDialSteps / 2, at) : at;
    for (int i = from; i <= to; ++i)
        for (int k = 0; k < thickness; ++k) plot(i, rf - static_cast<float>(k));
    const Direction& u = track[static_cast<std::size_t>(at)];
    const float inner = pointer ? rf * 0.2f : rf - static_cast<float>(thickness) - 1.5f;
    const int x0 = cx + nearest(u.x * inner), y0 = cy + nearest(u.y * inner);
    const int x1 = cx + nearest(u.x * rf), y1 = cy + nearest(u.y * rf);
    c.line(x0, y0, x1, y1);
    if (thickness > 2) { // a hand of two pixels
        if (std::abs(x1 - x0) > std::abs(y1 - y0)) c.line(x0, y0 + 1, x1, y1 + 1);
        else c.line(x0 + 1, y0, x1 + 1, y1);
    }
}

void drawBar(const Canvas& c, Rect r, float value, bool bipolar) {
    value = std::clamp(value, 0.0f, 1.0f);
    const int end = nearest(value * static_cast<float>(r.w - 1));
    const int centre = (r.w - 1) / 2;
    const int from = bipolar ? std::min(centre, end) : 0, to = bipolar ? std::max(centre, end) : end;
    dottedH(c, r.x, r.x + r.w, r.y + r.h / 2);
    c.fill(r.x + from, r.y, to - from + 1, r.h, true);
    if (bipolar) c.fill(r.x + centre, r.y - 1, 1, r.h + 2, true);
}

void drawTrace(const Canvas& c, int x0, const int* y, int n, bool on) {
    for (int i = 0; i < n; ++i) {
        // Half of the step to each neighbour, so the line is joined and one pixel wide.
        const int a = i > 0 ? (y[i - 1] + y[i]) / 2 : y[i];
        const int b = i + 1 < n ? (y[i] + y[i + 1]) / 2 : y[i];
        const int lo = std::min({a, b, y[i]}), hi = std::max({a, b, y[i]});
        c.fill(x0 + i, lo, 1, hi - lo + 1, on);
    }
}

} // namespace zero::ui::gfx
