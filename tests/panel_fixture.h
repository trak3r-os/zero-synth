// ZERO-OS — shared helpers of the panel tests: menu shortcuts, a layout check
// that reads every string of a frame, and a private user preset directory.
#pragma once

#include "ui/gfx.h"
#include "ui/panel_view.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

namespace zero::test {

inline void openMenu(ui::PanelModel& p, ui::HomeItem item) {
    for (int i = 0; i < 4 && p.screen() != ui::PanelScreen::Home; ++i) p.handleAction(ui::PanelAction::Back);
    while (p.menuIndex() != static_cast<int>(item)) p.handleAction(ui::PanelAction::Next);
    p.handleAction(ui::PanelAction::Select);
}

// Draws the settled frame and checks its layout: no letter cut, no two texts
// on top of each other, a margin at the left and right edge, and readable dark
// text on lit areas (thin strokes, a lit pixel on every side).
inline bool layoutIsClean(const ui::PanelModel& m, const std::string& what) {
    using namespace ui;
    struct Item { gfx::Rect r; Font font; std::string text; };
    std::vector<Item> items;
    bool ok = true;
    auto fail = [&](const Item& i, const char* why, const char* other = "") {
        std::printf("  %s: '%s' %s%s (x=%d y=%d w=%d)\n", what.c_str(), i.text.c_str(), why, other, i.r.x, i.r.y, i.r.w);
        ok = false;
    };
    const gfx::TextProbe probe = [&](const gfx::TextMark& t) {
        const Item item{t.box, t.font, std::string(t.text)};
        if (t.cut) fail(item, "is cut");
        for (const Item& o : items)
            if (item.r.x < o.r.x + o.r.w && o.r.x < item.r.x + item.r.w && item.r.y < o.r.y + o.r.h && o.r.y < item.r.y + item.r.h)
                fail(item, "overlaps ", o.text.c_str());
        items.push_back(item);
    };
    gfx::setTextProbe(&probe);
    Ssd1306Display d;
    drawPanel(m, d);
    gfx::setTextProbe(nullptr);
    for (const Item& i : items) {
        if (i.r.x < 2 || i.r.x + i.r.w > 126) fail(i, "has no margin at the edge");
        // The frame of pixels around the capitals tells which way round the text is.
        const int x0 = i.r.x - 1, x1 = i.r.x + i.r.w, y0 = i.r.y - 1, y1 = i.r.y + static_cast<int>(fontHeight(i.font));
        int lit = 0, all = 0;
        auto look = [&](int x, int y) {
            if (x < 0 || x >= gfx::kWidth || y < 0 || y >= gfx::kHeight) return;
            ++all;
            lit += d.pixel(static_cast<unsigned>(x), static_cast<unsigned>(y));
        };
        for (int x = x0; x <= x1; ++x) { look(x, y0); if (i.r.h <= static_cast<int>(fontHeight(i.font))) look(x, y1); }
        for (int y = y0 + 1; y < y1; ++y) { look(x0, y); look(x1, y); }
        if (lit * 10 < all * 7) continue;
        const std::uint16_t first = glyph(i.font, i.text[0]).col[0];
        int row = 0;
        while (row < 15 && !((first >> row) & 1u)) ++row;
        if (d.pixel(static_cast<unsigned>(i.r.x), static_cast<unsigned>(i.r.y + row))) continue; // light text in an outlined box
        if (i.font == Font::TextBold) fail(i, "is bold on a lit area");
        if (lit != all) fail(i, "touches the edge of its lit area");
    }
    return ok && !items.empty();
}

// A private directory for user presets, removed at the end.
struct TempRoot {
    TempRoot() {
        const char* base = std::getenv("TMPDIR");
        path = std::string(base && *base ? base : "/tmp") + "/zero-user-XXXXXX";
        if (!mkdtemp(path.data())) std::perror("mkdtemp");
    }
    ~TempRoot() {
        for (const std::string& f : files) ::unlink(f.c_str());
        for (const std::string& d : dirs) ::rmdir(d.c_str());
        ::rmdir(path.c_str());
    }
    std::string path;
    std::vector<std::string> files, dirs;
};

} // namespace zero::test
