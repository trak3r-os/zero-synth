#include "ui/panel_view.h"

#include "ui/engine_emblems.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace zero::ui {

using namespace gfx;
using Display = Ssd1306Display;

namespace {

constexpr int kLeft = 2, kRight = 126; // text stays inside; lines and fills may reach the edge
constexpr int kBody = 10;              // first row below the header
constexpr int kNav = 53;               // home menu
constexpr Rect kScope{kLeft, 27, ScopeTrace::kPoints, 25};
constexpr int kScopeMid = kScope.y + kScope.h / 2;

constexpr std::uint32_t kPageMs = 140, kScreenMs = 150, kIntroMs = 260;
constexpr std::uint64_t kHurryMs = 130; // changes closer than this are shown at once

int nearest(float v) { return static_cast<int>(v + (v < 0.0f ? -0.5f : 0.5f)); }
Str fraction(int a, int b) { return Str().add(a).add("/").add(b); }
std::size_t at(int i) { return static_cast<std::size_t>(i); }

// ---- shared pieces ------------------------------------------------------------------

// Title on a lit tab that stands on a hairline; the space to the right is free
// for details in rows 0..6.
int header(const Canvas& c, std::string_view title) {
    const int w = textWidth(Font::Text, title) + 6;
    fillRound(c, {0, 0, w, 9});
    c.fill(0, 8, kWidth, 1);
    drawText(c, 3, 1, title, Font::Text, false);
    return w;
}

// Detail at the right end of the header: Text when it fits, else Tiny, else shortened.
void headerRight(const Canvas& c, int tab, std::string_view text) {
    const int room = kRight - 1 - tab - 5;
    const Font f = textWidth(Font::Text, text) <= room ? Font::Text : Font::Tiny;
    drawTextRight(c, kRight, f == Font::Text ? 0 : 1, fitText(f, text, room), f);
}

// Small lit label that means "look here".
int badge(const Canvas& c, int x, int y, std::string_view text) {
    const int w = textWidth(Font::Tiny, text) + 4;
    fillRound(c, {x, y, w, 7});
    drawText(c, x + 2, y + 1, text, Font::Tiny, false);
    return x + w;
}
int badgeWidth(std::string_view text) { return textWidth(Font::Tiny, text) + 4; }

void scrollbar(const Canvas& c, int y0, int height, float position, int count) {
    if (count < 2) return;
    dottedV(c, 126, y0, y0 + height, 3);
    const int thumb = std::max(6, height / count);
    c.fill(125, y0 + nearest(static_cast<float>(height - thumb) * position / static_cast<float>(count - 1)), 3, thumb);
}

// Counters keep their width: 1234 becomes 1K.
Str compact(std::uint32_t n) {
    if (n < 1000) return number(static_cast<int>(n));
    if (n < 1000000) return number(static_cast<int>(n / 1000)).add("K");
    return number(static_cast<int>(n / 1000000)).add("M");
}

// One mark per voice in a field of 32 pixels: a block while it sounds, a low
// dash while it is free.
void voicePips(const Canvas& c, int right, int y, int height, unsigned active, unsigned cap) {
    if (cap == 0) return;
    const int pitch = std::clamp(32 / static_cast<int>(std::min(cap, 32u)), 1, 4), w = pitch > 1 ? pitch - 1 : 1;
    const int n = static_cast<int>(std::min(cap, 32u));
    int x = right - n * pitch + (pitch > 1 ? 1 : 0);
    for (int i = 0; i < n; ++i, x += pitch) {
        if (static_cast<unsigned>(i) < active) c.fill(x, y, w, height);
        else c.fill(x, y + height - 1, w, 1);
    }
}

// "(factory)" is how the text screens know the sound an engine starts with.
std::string_view soundName(const PanelModel& m) {
    return m.currentPresetName() == "(factory)" ? std::string_view("Init patch") : std::string_view(m.currentPresetName());
}

Icon homeIcon(int item) {
    switch (static_cast<HomeItem>(item)) {
    case HomeItem::Engine: return Icon::Engine;
    case HomeItem::Preset: return Icon::Preset;
    case HomeItem::Random: return Icon::Random;
    case HomeItem::Sound: return Icon::Sound;
    case HomeItem::Macros: return Icon::Macros;
    case HomeItem::Save: return Icon::Save;
    case HomeItem::Performance: return Icon::Performance;
    case HomeItem::Settings: return Icon::Settings;
    }
    return Icon::Settings;
}

void drawEmblem(const Canvas& c, int x, int y, std::string_view id, int scale = 1) {
    const Emblem e = emblemFor(id);
    for (int i = 0; i < Emblem::kSize; ++i) {
        if (scale == 1) { c.column(x + i, y, e.col[i]); continue; }
        for (int k = 0; k < Emblem::kSize; ++k)
            if ((e.col[i] >> k) & 1u) c.fill(x + i * scale, y + k * scale, scale, scale);
    }
}

void drawScope(const Canvas& c, Rect r, const ScopeTrace& t, ScopeMode mode) {
    const int mid = r.y + r.h / 2, half = r.h / 2;
    if (!t.live) {
        dottedH(c, r.x, r.x + r.w, mid, 3);
        return;
    }
    switch (mode) {
    case ScopeMode::Line:
    case ScopeMode::Fill: {
        std::array<int, ScopeTrace::kPoints> y{};
        for (int i = 0; i < ScopeTrace::kPoints; ++i) y[at(i)] = mid - nearest(static_cast<float>(t.y[at(i)] * half) * 0.01f);
        if (mode == ScopeMode::Fill)
            for (int i = 0; i < ScopeTrace::kPoints; ++i)
                c.shade(r.x + i, std::min(mid, y[at(i)]), std::max(mid, y[at(i)]) + 1, Tone::Half);
        drawTrace(c, r.x, y.data(), ScopeTrace::kPoints);
        break;
    }
    case ScopeMode::Mirror:
        for (int i = 0; i < ScopeTrace::kColumns; ++i) {
            const int h = t.level[at(i)] * half / 100;
            c.fill(r.x + i * 3 + 1, mid - h, 2, 2 * h + 1);
        }
        break;
    case ScopeMode::Spectrum: {
        const int base = r.y + r.h - 1;
        for (int i = 0; i < ScopeTrace::kBands; ++i) {
            const int h = t.band[at(i)] * (r.h - 1) / 100, top = t.hold[at(i)] * (r.h - 1) / 100;
            c.fill(r.x + i * 4, base - h, 3, h + 1);
            if (top > h) c.fill(r.x + i * 4, base - top, 3, 1);
        }
        break;
    }
    case ScopeMode::XY: {
        const int cx = r.x + r.w / 2, wide = 44;
        dottedH(c, cx - wide - 8, cx + wide + 9, mid, 4);
        dottedV(c, cx, r.y, r.y + r.h, 4);
        int px = 0, py = 0;
        for (int i = 0; i < ScopeTrace::kPoints; ++i) {
            const int x = cx + nearest(static_cast<float>(t.x[at(i)] * wide) * 0.01f);
            const int y = mid - nearest(static_cast<float>(t.y[at(i)] * half) * 0.01f);
            if (i > 0) c.line(px, py, x, y);
            px = x;
            py = y;
        }
        break;
    }
    }
}

} // namespace

// ---- frame --------------------------------------------------------------------------

unsigned PanelView::scrollPhase(const PanelModel& m) const {
    const std::uint64_t rest = m.restMs(); // stand still for a second, then 25 pixels per second
    return rest > 1000 ? static_cast<unsigned>((rest - 1000) / 40) : 0u;
}

void PanelView::field(const PanelModel& m, const Canvas& c, int x, int y, int width, std::string_view text) {
    if (textWidth(Font::Text, text) <= width) { drawText(c, x, y, text, Font::Text); return; }
    if (textWidth(Font::Tiny, text) <= width) { drawText(c, x, y + 1, text, Font::Tiny); return; }
    drawMarquee(c, x, y, width, text, Font::Text, scrollPhase(m));
    live_ = true;
}

void PanelView::loadValue(const PanelModel& m, unsigned index) {
    if (index >= follow_.size()) return;
    const ParameterDescriptor& d = m.descriptors()[index];
    real_[index] = m.paramValue(index);
    if (d.type == ParameterType::Enumerated || d.type == ParameterType::Toggle) follow_[index].jump(real_[index]);
    shown_[index] = follow_[index].to(clock_, real_[index], 0.004f, 24.0f);
}

void PanelView::loadValues(const PanelModel& m, const ParamPage& page) {
    for (const ParamSlot& s : page.slots) loadValue(m, s.index);
    for (const ParamSlot& s : page.related) loadValue(m, s.index);
}

void PanelView::enter(const PanelModel& m, const Scene& next) {
    const Scene before = scene_;
    scene_ = next;
    const bool hurry = clock_.now - changedMs_ < kHurryMs;
    changedMs_ = clock_.now;
    slide_.stop();
    const bool sameScreen = before.kind == next.kind && before.screen == next.screen;
    if (!sameScreen || next.screen == PanelScreen::Sound || next.screen == PanelScreen::Macros)
        for (Follow& f : follow_) f.forget();
    if (!sameScreen) {
        for (Follow* f : {&menu_, &menuWidth_, &marker_, &stripX_, &stripW_, &wheelPos_, &bar_, &listTop_, &toastY_}) f->forget();
        wheelAt_ = menuAt_ = -1;
        die_ = kDieRest;
        dieHop_ = 0.0f;
        dieFlying_ = false;
    }
    if (before.kind == Kind::Splash && next.kind == Kind::Screen) { intro_.start(clock_, kIntroMs); return; }
    if (before.kind != Kind::Screen || next.kind != Kind::Screen || m.engineCardActive()) return;
    from_ = settled_;
    slideTop_ = 0;
    slideBottom_ = kHeight;
    if (!sameScreen) { // screens rise out of the menu and sink back into it
        way_ = next.screen == PanelScreen::Home ? Way::Up : Way::Down;
        slide_.start(clock_, kScreenMs);
        return;
    }
    if (hurry) return; // the knob is faster than the animation
    way_ = m.turn() >= 0 ? Way::Right : Way::Left;
    slideTop_ = kBody - 1;
    if (next.screen == PanelScreen::Engine) slideBottom_ = 56; // the map below shows the way itself
    slide_.start(clock_, kPageMs);
}

// The finished new picture is in the display; pulls it back to where it is on its way.
void PanelView::compose(Display& d) {
    std::memcpy(settled_.data(), d.frame(), settled_.size());
    if (!slide_.running()) return;
    const float p = slide_.at(clock_);
    if (p >= 1.0f) return;
    auto column = [](const std::uint8_t* f, int x) {
        std::uint64_t v = 0;
        for (int page = 7; page >= 0; --page) v = v << 8 | f[page * kWidth + x];
        return v;
    };
    const int rows = slideBottom_ - slideTop_;
    const std::uint64_t window = (rows >= 64 ? ~0ull : (1ull << rows) - 1ull) << slideTop_;
    const bool sideways = way_ == Way::Left || way_ == Way::Right;
    const int size = sideways ? kWidth : rows, left = std::clamp(nearest((1.0f - p) * static_cast<float>(size)), 0, size);
    std::uint8_t* out = d.pixels();
    for (int x = 0; x < kWidth; ++x) {
        std::uint64_t moved = 0;
        if (sideways) {
            const int from = way_ == Way::Right ? x - left : x + left; // column of the new picture
            if (from >= 0 && from < kWidth) moved = column(settled_.data(), from);
            else moved = column(from_.data(), from < 0 ? from + kWidth : from - kWidth);
            moved &= window;
        } else {
            const std::uint64_t fresh = column(settled_.data(), x) & window, old = column(from_.data(), x) & window;
            const int gone = size - left;
            const auto down = [](std::uint64_t v, int n) { return n >= 64 ? 0 : v << n; };
            const auto up = [](std::uint64_t v, int n) { return n >= 64 ? 0 : v >> n; };
            moved = (way_ == Way::Down ? down(fresh, left) | up(old, gone) : up(fresh, left) | down(old, gone)) & window;
        }
        std::uint64_t v = (column(settled_.data(), x) & ~window) | moved;
        for (int page = 0; page < 8; ++page, v >>= 8) out[page * kWidth + x] = static_cast<std::uint8_t>(v);
    }
}

PanelView::Motion PanelView::draw(const PanelModel& m, Display& d) {
    clock_.begin(m.nowMs(), transitions_ && m.clocked());
    live_ = false;
    Scene next;
    next.screen = m.screen();
    if (m.splashActive()) next.kind = Kind::Splash;
    else if (m.screenState() == ScreenState::Sleep) next.kind = Kind::Sleep;
    else if (m.saverActive()) next.kind = Kind::Saver;
    else next.kind = Kind::Screen;
    if (next.kind == Kind::Screen) {
        if (m.screen() == PanelScreen::Sound) next.page = m.soundPage();
        else if (m.screen() == PanelScreen::Performance) next.page = m.performancePage();
        else if (m.screen() == PanelScreen::Engine) next.page = m.cursor();
    }
    if (!(next == scene_)) enter(m, next);

    d.clear();
    const Canvas c(d);
    switch (scene_.kind) {
    case Kind::Nothing: break;
    case Kind::Splash:
        drawSplash(c, static_cast<float>(m.splashElapsedMs()) / static_cast<float>(std::max<std::uint64_t>(1, m.splashLengthMs())),
                   m.splashElapsedMs(), m.splashVersion(), kScopeMid);
        return Motion::Smooth;
    case Kind::Sleep: { // minimum brightness: few lit pixels that change place every half minute
        const std::string_view name = m.engine() ? std::string_view(m.engineInfo().name) : std::string_view("ZERO-OS");
        const Str shown = fitText(Font::Text, name, 120);
        const int w = std::max(textWidth(Font::Text, shown), Emblem::kSize);
        const unsigned step = m.saverStep();
        const int x = kLeft + static_cast<int>(step * 37u % static_cast<unsigned>(std::max(1, kRight - kLeft - w)));
        const int y = static_cast<int>(step * 23u % 30u);
        drawEmblem(c, x + (w - Emblem::kSize) / 2, y, m.currentEngineId());
        drawText(c, x + (w - textWidth(Font::Text, shown)) / 2, y + 26, shown, Font::Text);
        return Motion::Still;
    }
    case Kind::Saver: saver(m, c); return Motion::Live;
    case Kind::Screen:
        switch (m.screen()) {
        case PanelScreen::Home: home(m, c); break;
        case PanelScreen::Engine: engines(m, c); break;
        case PanelScreen::Preset: presets(m, c); break;
        case PanelScreen::Random: random(m, c); break;
        case PanelScreen::Sound: sound(m, c); break;
        case PanelScreen::Macros: macros(m, c); break;
        case PanelScreen::Save: save(m, c); break;
        case PanelScreen::Performance: performance(m, c); break;
        case PanelScreen::Settings: settings(m, c); break;
        }
        compose(d);
        toast(m, c);
        if (m.engineCardActive()) engineCard(m, d);
        break;
    }
    return clock_.moving ? Motion::Smooth : live_ ? Motion::Live : Motion::Still;
}

// ---- messages -----------------------------------------------------------------------

void PanelView::toast(const PanelModel& m, const Canvas& c) {
    if (m.toast().empty()) { toastY_.forget(); return; }
    const Str text = fitText(Font::TextBold, m.toast(), 98);
    const int w = textWidth(Font::TextBold, text) + 21, x = (kWidth - w) / 2;
    if (!toastY_.placed()) toastY_.jump(clock_.instant ? 28.0f : 64.0f);
    const int y = nearest(toastY_.to(clock_, 28.0f));
    c.fill(x - 2, y - 2, w + 4, 19, false);
    drawRound(c, {x, y, w, 15});
    drawIcon(c, x + 4, y + 4, m.toastIsError() ? Icon::Warning : Icon::Check);
    drawText(c, x + 15, y + 4, text, Font::TextBold);
}

// ---- home ---------------------------------------------------------------------------

void PanelView::home(const PanelModel& m, const Canvas& screen) {
    const float in = intro_.running() ? intro_.at(clock_) : 1.0f; // after the splash the parts fly in around the line
    const PanelTelemetry& t = m.telemetry();

    { // status: MIDI lamp, sound, CPU or what is wrong
        const Canvas c = screen.shifted(0, -nearest((1.0f - in) * 9.0f));
        if (m.midiActivity()) fillRound(c, {kLeft, 1, 5, 5});
        else drawRound(c, {kLeft, 1, 5, 5});
        const char* wrong = t.state == PanelAudioState::Offline ? "AUDIO OFF" : !t.valid ? "NO HOST" : m.xrunAlert() ? "XRUN" : nullptr;
        int right = kRight;
        if (wrong) {
            right -= badgeWidth(wrong);
            badge(c, right, 0, wrong);
        } else {
            const Str load = t.stale ? Str("--") : number(static_cast<int>(m.shownLoad())).add("%");
            if (!t.stale && m.shownLoad() >= 90) {
                right -= badgeWidth(load);
                badge(c, right, 0, load);
            } else {
                right = drawTextRight(c, kRight, 1, load, Font::Tiny);
            }
        }
        int x = 10;
        const bool fromDice = m.rolled(), fromUser = !fromDice && m.currentPresetIsUser();
        if (fromUser) { drawIcon(c, x, 0, Icon::User); x += 9; }
        const int room = right - 4 - x - (m.edited() ? 9 : 0);
        const std::string_view name = soundName(m);
        field(m, c, x, 0, room, name);
        if (m.edited()) {
            const int w = std::min(room, textWidth(Font::Text, name) <= room ? textWidth(Font::Text, name) : textWidth(Font::Tiny, name));
            drawIcon(c, x + w + 2, 0, Icon::Pencil);
        }
    }

    const bool waiting = !m.pendingEngineId().empty();
    { // engine
        const Canvas c = screen.shifted(-nearest((1.0f - in) * 128.0f), 0);
        std::string_view name = m.engine() ? std::string_view(m.engineInfo().name) : std::string_view("NO ENGINE");
        if (waiting) {
            const EngineCard* card = m.cardFor(m.pendingEngineId());
            name = card ? card->name : m.pendingEngineId();
        }
        drawHeadline(c, kLeft, 10, kRight - kLeft, upper(name));
    }
    { // output level with peak hold, voices
        const Canvas c = screen.shifted(nearest((1.0f - in) * 128.0f), 0);
        constexpr int w = 86;
        dottedH(c, kLeft, kLeft + w, 25, 3);
        const int level = nearest(m.outputLevel() * w), hold = nearest(m.outputHold() * w);
        c.fill(kLeft, 24, level, 2);
        if (hold > 0) c.fill(kLeft + hold - 1, 23, 1, 3);
        if (t.valid) voicePips(c, kRight, 23, 3, t.voicesActive, t.voicesCap); // clear of a long name above
    }

    const int macro = m.macroOverlay();
    if (waiting) { // asked for, the audio side has not switched yet
        drawText(screen, kLeft, 34, "Loading", Font::Text);
        dottedH(screen, 46, kRight, 37, 2);
        const int x = 46 + static_cast<int>(m.nowMs() / 12 % 80u);
        screen.clipped({46, 32, kRight - 46, 12}).fill(x - 20, 35, 20, 5);
        live_ = true;
    } else if (macro >= 0 && macro < static_cast<int>(m.macroCount())) { // a controller is moving this macro
        const unsigned index = m.macroIndex(static_cast<unsigned>(macro));
        const ParameterDescriptor& p = m.descriptors()[index];
        loadValue(m, index);
        const int x = drawValue(screen, kRight, 30, 76, p, real_[index], true, true);
        drawText(screen, kLeft, 34, fitText(Font::TextBold, upper(p.name), x - kLeft - 5), Font::TextBold);
        drawBar(screen, {kLeft, 45, kRight - kLeft, 4}, shown_[index], isBipolar(p));
    } else {
        drawScope(screen, kScope, m.scope(), m.settings().scope);
    }
    homeMenu(m, screen.shifted(0, nearest((1.0f - in) * 12.0f)));
    if (m.scope().live || m.outputHold() > 0.0f) live_ = true;
}

// The menu is a ring of icons that turns under a lens: the entry in the middle
// opens into a lit pill with its name.
void PanelView::homeMenu(const PanelModel& m, const Canvas& c) {
    const int selected = m.menuIndex();
    if (menuAt_ >= 0 && menuAt_ != selected) menu_.jump(std::clamp(menu_.value() + static_cast<float>(m.turn()), -1.6f, 1.6f));
    menuAt_ = selected;
    const float turn = menu_.to(clock_, 0.0f, 0.04f);
    const std::string_view label = homeItemName(selected);
    const int target = textWidth(Font::Text, label) + 18;
    const int w = nearest(menuWidth_.to(clock_, static_cast<float>(target)));
    const int pill = (kWidth - w) / 2;
    constexpr int kPitch = 13;
    // Icon of the entry `p` places away from the middle.
    auto xAt = [&](float p) {
        const float centre = static_cast<float>(pill + 4);
        if (p >= 1.0f) return static_cast<float>(pill + w + 4) + (p - 1.0f) * kPitch;
        if (p <= -1.0f) return static_cast<float>(pill - 13) + (p + 1.0f) * kPitch;
        return p >= 0.0f ? centre + p * static_cast<float>(w) : centre + p * 17.0f;
    };
    for (int k = -4; k <= 4; ++k) {
        const int x = nearest(xAt(static_cast<float>(k) + turn));
        if (x < kLeft || x + 9 > kRight) continue;
        drawIcon(c, x, kNav + 1, homeIcon((selected + k + 2 * kHomeItemCount) % kHomeItemCount));
    }
    c.fill(pill + 14, kNav, w - 14, 11, false);
    drawText(c.clipped({pill, kNav, w - 2, 11}), pill + 15, kNav + 2, label, Font::Text);
    c.invert({pill, kNav + 1, 1, 9});
    c.invert({pill + 1, kNav, w - 2, 11});
    c.invert({pill + w - 1, kNav + 1, 1, 9});
}

// ---- wheel --------------------------------------------------------------------------

template <typename Name, typename Mark>
void PanelView::wheel(const Canvas& c, Rect area, Rect bar, int cursor, int count, int turn, bool solid,
                      unsigned phase, Name name, Mark mark) {
    if (count <= 0) return;
    if (wheelAt_ < 0 || wheelCount_ != count) {
        wheelPos_.jump(0.0f);
    } else if (wheelAt_ != cursor) { // roll one row, however far the cursor went
        const bool hurry = clock_.now - wheelMs_ < 90;
        wheelPos_.jump(hurry ? 0.0f : std::clamp(wheelPos_.value() + static_cast<float>(turn), -1.2f, 1.2f));
    }
    if (wheelAt_ != cursor) wheelMs_ = clock_.now;
    wheelAt_ = cursor;
    wheelCount_ = count;
    const float off = wheelPos_.to(clock_, 0.0f, 0.04f, 28.0f);

    constexpr int kPitch = 10;
    const int above = bar.y - 10, below = bar.y + bar.h + 3;
    const Canvas top = c.clipped({area.x, area.y, area.w, bar.y - area.y - 1});
    const Canvas bottom = c.clipped({area.x, bar.y + bar.h + 1, area.w, area.y + area.h - bar.y - bar.h - 1});
    const Canvas inside = c.clipped({bar.x + 1, bar.y + 1, bar.w - 2, bar.h - 2});
    if (solid) fillRound(c, bar);
    else drawRound(c, bar);
    const bool wraps = count > 3;
    auto text = [&](const Canvas& to, int i, int x, int y, int room, bool big, bool on) {
        if (const Icon icon = mark(i); icon != Icon::kCount) {
            drawIcon(to, x, big ? y + 3 : y, icon, on);
            x += 10;
            room -= 10;
        }
        const std::string_view s = name(i);
        if (!big) { drawText(to, x, y, fitText(Font::Text, s, room), Font::Text, on); return; }
        if (textWidth(Font::Text, s) <= room) { drawHeadline(to, x, y, room, s, on); return; }
        drawMarquee(to, x, y + 3, room, s, Font::Text, phase, on);
        live_ = true;
    };
    for (int k = -3; k <= 4; ++k) {
        const int raw = cursor + k;
        if (!wraps && (raw < 0 || raw >= count)) continue;
        if (wraps && std::abs(k) >= count) continue;
        const int i = ((raw % count) + count) % count;
        const float r = static_cast<float>(k) + off;
        if (std::fabs(r) < 1.0f) text(inside, i, bar.x + 4, bar.y + (bar.h - 12) / 2 + nearest(r * static_cast<float>(bar.h)), bar.w - 8, true, !solid);
        const int up = above + nearest((r + 1.0f) * kPitch), down = below + nearest((r - 1.0f) * kPitch);
        const bool rolling = off != 0.0f;
        if (r < 0.0f && up > area.y - 8 && (rolling || up >= area.y)) text(top, i, bar.x + 4, up, area.w - 8, false, true);
        if (r > 0.0f && down < area.y + area.h && (rolling || down + 9 <= area.y + area.h)) text(bottom, i, bar.x + 4, down, area.w - 8, false, true);
    }
}

// ---- browsers -----------------------------------------------------------------------

void PanelView::engines(const PanelModel& m, const Canvas& c) {
    const auto& cards = m.engineCards();
    const int n = static_cast<int>(cards.size());
    if (n == 0) { header(c, "ENGINE"); drawTextCentered(c, 64, 32, "No engines", Font::Text); return; }
    const int cursor = std::clamp(m.cursor(), 0, n - 1);
    const EngineCard& card = cards[at(cursor)];
    headerRight(c, header(c, familyName(card.category)), fraction(cursor + 1, n));

    drawEmblem(c, kLeft, 13, card.id);
    const int end = drawName(c, {31, 13, kRight - 31, 24}, upper(card.name));
    if (card.id == m.currentEngineId()) badge(c, 31, std::max(end + 3, 29), "PLAYING");
    else drawText(c, 31, std::max(end + 4, 30), card.voices > 1 ? Str().add(static_cast<int>(card.voices)).add(" VOICES") : Str("MONO"), Font::Tiny);
    field(m, c, kLeft, 43, kRight - kLeft, card.tagline.empty() ? Str(familyName(card.category)) : upper(card.tagline));

    // The whole collection as a skyline: one tick per engine, families apart, the current family taller.
    int families = 1;
    for (int i = 1; i < n; ++i)
        if (cards[at(i)].category != cards[at(i - 1)].category) ++families;
    const int pitch = std::clamp((kRight - kLeft - 3 * (families - 1)) / n, 1, 5), tick = std::max(1, pitch - 1);
    int x = (kWidth - (n * pitch + 3 * (families - 1))) / 2, here = x;
    for (int i = 0; i < n; ++i) {
        if (i > 0 && cards[at(i)].category != cards[at(i - 1)].category) x += 3;
        const int h = cards[at(i)].category == card.category ? 4 : 2;
        c.fill(x, 63 - h, tick, h);
        if (i == cursor) here = x;
        x += pitch;
    }
    c.fill(nearest(marker_.to(clock_, static_cast<float>(here), 0.5f, 26.0f)) - 1, 56, tick + 2, 7);
}

void PanelView::presets(const PanelModel& m, const Canvas& c) {
    if (!m.presetsReady()) { // a big bank takes a moment on a cold card
        header(c, "PRESET");
        const unsigned total = std::max(1u, m.presetList().total());
        drawTextCentered(c, 64, 26, "Reading presets", Font::Text);
        drawBar(c, {24, 40, 80, 4}, static_cast<float>(m.presetList().read()) / static_cast<float>(total), false);
        live_ = true;
        return;
    }
    const auto& list = m.presetList().entries();
    const int n = static_cast<int>(list.size());
    if (n == 0) {
        header(c, "PRESET");
        drawTextCentered(c, 64, 26, "No presets for", Font::Text);
        drawHeadline(c, (kWidth - textWidth(headlineFont(m.engineInfo().name, 120), m.engineInfo().name)) / 2, 37, 120, m.engineInfo().name);
        return;
    }
    const int cursor = std::clamp(m.cursor(), 0, n - 1);
    headerRight(c, header(c, PresetList::groupName(list[at(cursor)].group)), fraction(cursor + 1, n));
    wheel(c, {0, kBody, 122, 54}, {0, 22, 122, 17}, cursor, n, m.turn(), true, scrollPhase(m),
          [&](int i) { return std::string_view(list[at(i)].title); },
          [&](int i) { return list[at(i)].group == PresetList::kUser ? Icon::User : Icon::kCount; });
    scrollbar(c, 12, 50, bar_.to(clock_, static_cast<float>(cursor), 0.2f), n);
}

// ---- sound --------------------------------------------------------------------------

// Names of the page's parameters along the bottom, the selected one lit, each
// under a thin value bar.
void PanelView::slotStrip(const PanelModel& m, const Canvas& c, const ParamPage& page, int selected, bool bars) {
    const int n = static_cast<int>(page.slots.size());
    for (int i = 0; i < n; ++i) {
        const ParamSlot& s = page.slots[at(i)];
        const int x0 = i * kWidth / n, w = (i + 1) * kWidth / n - x0;
        const Font f = textWidth(Font::Text, s.shortName) <= w - 4 ? Font::Text : Font::Tiny;
        drawTextCentered(c, x0 + w / 2, f == Font::Text ? 56 : 57, fitText(f, s.shortName, w - 2), f);
        if (bars) drawBar(c, {x0 + 2, 51, w - 4, 2}, shown_[s.index], isBipolar(m.descriptors()[s.index]));
    }
    if (selected < 0) { stripX_.forget(); stripW_.forget(); return; }
    const int x0 = selected * kWidth / n, x1 = (selected + 1) * kWidth / n;
    const int x = nearest(stripX_.to(clock_, static_cast<float>(x0), 0.5f, 26.0f));
    const int w = nearest(stripW_.to(clock_, static_cast<float>(x1 - x0), 0.5f, 26.0f));
    c.invert({x, 56, 1, 7});
    c.invert({x + 1, 55, w - 2, 9});
    c.invert({x + w - 1, 56, 1, 7});
}

void PanelView::soundPage(const PanelModel& m, const Canvas& c, const ParamPage& page) {
    const ParamValues v{m.descriptors(), shown_.data(), real_.data()};
    const Rect r{kLeft, 12, kRight - kLeft, 36};
    const int n = static_cast<int>(page.slots.size());
    bool pictured = true;
    switch (page.graph) {
    case PageGraph::Envelope: {
        bool two = false;
        for (const ParamSlot& s : page.slots) two = two || (isEnvelopeRole(s.role) && s.set == 1);
        if (two) { // two envelopes side by side
            drawEnvelope(c, {r.x, r.y, r.w / 2 - 3, r.h}, page, 0, v, ParamRole::None);
            drawEnvelope(c, {r.x + r.w / 2 + 3, r.y, r.w / 2 - 3, r.h}, page, 1, v, ParamRole::None);
        } else {
            drawEnvelope(c, r, page, 0, v, ParamRole::None);
        }
        break;
    }
    case PageGraph::Filter: drawFilter(c, r, page, v); break;
    case PageGraph::Wave: pictured = drawWave(c, {r.x, r.y + 2, r.w, r.h - 4}, page, v); break;
    case PageGraph::Algorithm: {
        pictured = drawAlgorithm(c, {r.x, r.y - 1, 88, r.h + 1}, m.currentEngineId(), page, v);
        const ParamSlot* a = page.find(ParamRole::Algorithm);
        if (!pictured || !a) break;
        const ParameterDescriptor& d = m.descriptors()[a->index];
        const Str name = upper(formatValue(d, real_[a->index]).number);
        const Font f = textWidth(Font::Big, name) <= 34 ? Font::Big : textWidth(Font::Text, name) <= 36 ? Font::Text : Font::Tiny;
        drawTextRight(c, kRight, 20, fitText(f, name, 36), f);
        drawTextRight(c, kRight, 36, fraction(nearest(real_[a->index] * static_cast<float>(discreteSteps(d) - 1)) + 1, discreteSteps(d)), Font::Tiny);
        break;
    }
    case PageGraph::Dials: pictured = false; break;
    }
    if (!pictured)
        for (int i = 0; i < n; ++i) {
            const ParamSlot& s = page.slots[at(i)];
            const int x0 = i * kWidth / n, x1 = (i + 1) * kWidth / n;
            drawParamCell(c, {x0, 11, x1 - x0, 42}, m.descriptors()[s.index], shown_[s.index], real_[s.index]);
        }
    slotStrip(m, c, page, -1, pictured);
}

void PanelView::soundParameter(const PanelModel& m, const Canvas& c, const ParamPage& page, int slot) {
    const ParamSlot& s = page.slots[at(slot)];
    const ParameterDescriptor& p = m.descriptors()[s.index];
    const ParamValues v{m.descriptors(), shown_.data(), real_.data()};
    const int steps = discreteSteps(p);
    const bool list = (p.type == ParameterType::Enumerated || p.type == ParameterType::Toggle) && steps > 1;
    const int option = list ? nearest(std::clamp(real_[s.index], 0.0f, 1.0f) * static_cast<float>(steps - 1)) : 0;

    // Left: the picture this parameter shapes, or its dial.
    const Rect left{kLeft, 12, 60, 36};
    bool pictured = false;
    if (page.graph == PageGraph::Envelope && isEnvelopeRole(s.role)) {
        drawEnvelope(c, left, page, s.set, v, s.role);
        pictured = true;
    } else if (page.graph == PageGraph::Filter && isFilterRole(s.role)) {
        drawFilter(c, left, page, v);
        pictured = true;
    } else if (s.role == ParamRole::Algorithm) {
        pictured = drawAlgorithm(c, {kLeft, 11, 60, 37}, m.currentEngineId(), page, v);
    } else if (s.role == ParamRole::Waveform || s.role == ParamRole::PulseWidth || (page.graph == PageGraph::Wave && s.role == ParamRole::Rate)) {
        pictured = drawWave(c, {kLeft, 14, 60, 31}, page, v);
    }

    if (list && !pictured) { // a selector: its options on a wheel
        char buffer[12];
        wheel(c, {8, kBody, 112, 41}, {8, 22, 112, 17}, option, steps, m.turn(), m.editing(), scrollPhase(m),
              [&](int i) -> std::string_view {
                  if (static_cast<std::size_t>(i) < p.options.size()) return p.options[at(i)];
                  if (steps == 2) return i ? "ON" : "OFF";
                  std::snprintf(buffer, sizeof(buffer), "%d", i);
                  return buffer;
              },
              [](int) { return Icon::kCount; });
        drawTextRight(c, 117, 28, fraction(option + 1, steps), Font::Tiny, !m.editing());
        slotStrip(m, c, page, slot, true);
        return;
    }
    if (!pictured) drawDial(c, 32, 31, 18, shown_[s.index], isBipolar(p), 3, true);

    // Right: the value, lit while the knob belongs to it.
    constexpr int kX = 70, kRoom = kRight - kX;
    const bool edit = m.editing();
    if (edit) fillRound(c, {kX - 4, 18, kWidth - kX + 4, 18});
    drawValue(c, kX, 21, kRoom, p, real_[s.index], !edit);
    if (list) drawText(c, kX, 42, fraction(option + 1, steps), Font::Tiny);
    else drawText(c, kX, 42, edit ? "HOLD=UNDO" : "PUSH=EDIT", Font::Tiny);
    slotStrip(m, c, page, slot, true);
}

void PanelView::sound(const PanelModel& m, const Canvas& c) {
    if (m.pages().empty()) {
        header(c, "SOUND");
        drawTextCentered(c, 64, 32, "No parameters", Font::Text);
        return;
    }
    const ParamPage& page = m.pages()[at(m.soundPage())];
    loadValues(m, page);
    const int slot = m.soundSlot(), tab = header(c, page.title);
    if (slot < 0) {
        // Where the page stands among the others: one dot each.
        const int n = static_cast<int>(m.pages().size()), pitch = std::min(5, (kRight - tab - 6) / n);
        if (pitch >= 3) {
            for (int i = 0; i < n; ++i) {
                const int x = kRight - (n - i) * pitch + pitch / 2;
                if (i == m.soundPage()) c.fill(x - 1, 2, 3, 3);
                else c.dot(x, 3);
            }
        } else {
            headerRight(c, tab, fraction(m.soundPage() + 1, n));
        }
        soundPage(m, c, page);
    } else {
        headerRight(c, tab, upper(m.descriptors()[page.slots[at(slot)].index].name));
        soundParameter(m, c, page, slot);
    }
    if (m.rolling()) { // this section is being rolled
        moveDie(m);
        c.fill(40, 10, 48, 42, false);
        drawRound(c, {40, 10, 48, 42});
        drawDie(c, 64.0f, 32.0f - dieHop_ * 0.6f, 10.0f, die_, m.dieFace());
    }
}

// ---- macros -------------------------------------------------------------------------

void PanelView::macros(const PanelModel& m, const Canvas& c) {
    headerRight(c, header(c, "MACROS"), upper(m.engineInfo().name));
    const int n = static_cast<int>(std::min(m.macroCount(), 4u));
    if (n == 0) { drawTextCentered(c, 64, 32, "No macros", Font::Text); return; }
    const int sel = std::clamp(m.cursor(), 0, n - 1);
    std::array<Str, 4> names;
    std::array<int, 5> left{};
    left[at(n)] = kRight + 3;
    for (int i = 0; i < n; ++i) {
        const unsigned index = m.macroIndex(static_cast<unsigned>(i));
        loadValue(m, index);
        const int cx = (2 * i + 1) * kWidth / (2 * n);
        const ParameterDescriptor& p = m.descriptors()[index];
        drawValueDial(c, cx, 24, 13, i == sel ? 4 : 1, p, shown_[index], real_[index]);
        names[at(i)] = upper(p.name);
        if (textWidth(Font::Tiny, names[at(i)]) > 31) names[at(i)] = Str(m.shortNameOf(index));
        left[at(i)] = cx - textWidth(Font::Tiny, names[at(i)]) / 2;
    }
    // Long names lean away from each other, so that there is always a gap between two of them.
    for (int i = n - 1; i >= 0; --i) left[at(i)] = std::min(left[at(i)], left[at(i + 1)] - 3 - textWidth(Font::Tiny, names[at(i)]));
    for (int i = 0, from = kLeft; i < n; ++i) {
        const int x = std::max(left[at(i)], from), room = (i + 1 < n ? 32 * (i + 1) + 2 : kRight) - x;
        from = drawText(c, x, 40, fitText(Font::Tiny, names[at(i)], room), Font::Tiny) + 3;
    }
    // Bottom line: the selected macro in full, lit while it is being turned.
    const unsigned index = m.macroIndex(static_cast<unsigned>(sel));
    const ParameterDescriptor& p = m.descriptors()[index];
    const bool edit = m.editing();
    const int under = nearest(marker_.to(clock_, static_cast<float>((2 * sel + 1) * kWidth / (2 * n)), 0.5f, 26.0f));
    if (edit) fillRound(c, {0, 48, kWidth, 16});
    else c.fill(0, 48, kWidth, 1);
    for (int k = 0; k < 3; ++k) c.fill(under - k, 45 + k, 2 * k + 1, 1); // points at the dial it belongs to
    const int x = drawValue(c, kRight - 2, 50, 74, p, real_[index], !edit, true);
    const Font f = edit ? Font::Text : Font::TextBold;
    drawText(c, kLeft + 2, 53, fitText(f, upper(p.name), x - kLeft - 7), f, !edit);
}

// ---- save ---------------------------------------------------------------------------

void PanelView::save(const PanelModel& m, const Canvas& c) {
    headerRight(c, header(c, "SAVE"), soundName(m));
    const SaveRows rows = m.saveRows();
    const int cursor = std::clamp(m.cursor(), 0, rows.count - 1);
    if (m.saveConfirming()) {
        drawRound(c, {6, 14, 116, 45});
        const Str question = Str(rows[cursor] == SaveRow::Replace ? "REPLACE " : "DELETE ").add(upper(m.currentPresetName())).add("?");
        const Font f = textWidth(Font::TextBold, question) <= 108 ? Font::TextBold : Font::Text;
        drawTextCentered(c, 64, 22, fitText(f, question, 108), f);
        for (int i = 0; i < 2; ++i) {
            drawRound(c, {18 + i * 52, 37, 40, 14});
            drawTextCentered(c, 38 + i * 52, 41, i ? "YES" : "NO", Font::Text);
        }
        const int x = nearest(bar_.to(clock_, m.saveConfirmYes() ? 70.0f : 18.0f, 0.5f, 26.0f));
        c.invert({x + 2, 39, 36, 10});
        return;
    }
    bar_.forget();
    for (int i = 0; i < rows.count; ++i) {
        const int y = 14 + i * 13;
        const char* verb = rows[i] == SaveRow::New ? "Save as" : rows[i] == SaveRow::Replace ? "Replace" : "Delete";
        const int x = drawText(c, 5, y, verb, Font::Text);
        const std::string& target = m.saveRowTarget(rows[i]);
        const std::string_view name = target.empty() ? std::string_view("--") : std::string_view(target);
        drawTextRight(c, 122, y, fitText(Font::Text, name, 122 - x - 8), Font::Text);
    }
    const int y = nearest(marker_.to(clock_, static_cast<float>(12 + cursor * 13), 0.5f, 26.0f));
    c.invert({0, y + 1, 1, 9});
    c.invert({1, y, 126, 11});
    c.invert({127, y + 1, 1, 9});
    if (rows.count == 1) {
        drawText(c, 5, 31, "Stores every setting of", Font::Text);
        drawText(c, 5, 41, "this sound as a preset", Font::Text);
        drawText(c, 5, 56, "PUSH=SAVE", Font::Tiny);
        drawTextRight(c, 122, 56, "HOLD=BACK", Font::Tiny);
    }
}

// ---- random -------------------------------------------------------------------------

// In the air the die spins on; when the roll is finished it falls back into its
// resting pose with the new number in front.
void PanelView::moveDie(const PanelModel& m) {
    constexpr float kTurn = 6.2831853f;
    const float dt = clock_.step * 0.001f;
    const std::uint64_t landed = m.landedMs();
    const std::uint64_t landing = landed == PanelModel::kNever ? 0 : m.nowMs() - landed;
    if (clock_.instant) { // stills: one fixed moment of the flight
        die_ = m.rolling() ? DiePose{1.4f, 0.9f, 0.5f} : kDieRest;
        dieHop_ = m.rolling() ? 4.0f : 0.0f;
        dieLanded_ = landing;
        live_ = live_ || m.rolling();
        return;
    }
    if (landing != dieLanded_) { // finished; also when no frame ever saw it fly
        dieLanded_ = landing;
        if (!dieFlying_ && landed < 200) die_ = {kDieRest.yaw + 4.0f, kDieRest.pitch + 3.0f, 1.5f};
        dieFlying_ = false;
    }
    if (m.rolling()) {
        dieFlying_ = true;
        const float t = static_cast<float>(m.rollMs()) * 0.001f;
        die_.yaw += 11.0f * dt;
        die_.pitch += 8.0f * dt;
        die_.roll += 5.0f * dt;
        dieHop_ = 6.0f * std::fabs(std::sin(t * 7.0f));
        clock_.moving = true;
        return;
    }
    dieFlying_ = false;
    const float k = clock_.step / (clock_.step + 55.0f);
    auto settle = [&](float& angle, float rest) {
        float away = std::remainder(angle - rest, kTurn);
        away -= away * k;
        if (std::fabs(away) < 0.03f) away = 0.0f;
        else clock_.moving = true;
        angle = rest + away;
    };
    settle(die_.yaw, kDieRest.yaw);
    settle(die_.pitch, kDieRest.pitch);
    settle(die_.roll, kDieRest.roll);
    dieHop_ = dieHop_ < 0.5f ? 0.0f : dieHop_ * (1.0f - k);
}

void PanelView::random(const PanelModel& m, const Canvas& c) {
    headerRight(c, header(c, "RANDOM"), upper(m.engineInfo().name));
    moveDie(m);
    constexpr int kX = 26, kY = 32;
    const int shadow = 15 - nearest(dieHop_ * 0.7f);
    dottedH(c, kX - shadow, kX + shadow + 1, 52, 2);
    drawDie(c.clipped({0, kBody, kWidth, 44}), kX, static_cast<float>(kY) - dieHop_, 12.5f, die_, m.dieFace());
    const std::uint64_t landed = m.landedMs();
    if (landed < 420 && !m.rolling()) {
        drawBurst(c.clipped({0, kBody, 64, 44}), kX, kY, static_cast<float>(landed + 20) / 420.0f);
        clock_.moving = clock_.moving || !clock_.instant;
    }

    const int cursor = std::clamp(m.cursor(), 0, m.randomChoiceCount() - 1);
    const Rect bar{54, 23, 74, 17};
    wheel(c, {54, kBody, 74, 43}, bar, cursor, m.randomChoiceCount(), m.turn(), !m.rolling(), scrollPhase(m),
          [&](int i) { return std::string_view(m.randomChoiceName(i)); }, [](int) { return Icon::kCount; });
    if (m.randomChoice(cursor) == RandomChoice::Undo)
        drawTextRight(c, 123, 29, number(static_cast<int>(m.undoDepth())), Font::Tiny, m.rolling());

    // Bottom: the sound that plays, typed out when it is new.
    c.fill(0, 54, kWidth, 10, false);
    if (m.rolling()) {
        drawText(c, kLeft, 55, "Rolling", Font::Text);
        const int x = 46 + static_cast<int>(m.rollMs() / 9 % 100u);
        dottedH(c, 46, kRight, 58, 2);
        c.clipped({46, 54, kRight - 46, 9}).fill(x - 20, 57, 20, 3);
        return;
    }
    std::string_view name = soundName(m);
    int x = kLeft;
    if (m.edited()) { drawIcon(c, x, 55, Icon::Pencil); x += 10; }
    else if (m.currentPresetIsUser()) { drawIcon(c, x, 55, Icon::User); x += 10; }
    if (landed < 400 && !clock_.instant) {
        name = name.substr(0, static_cast<std::size_t>(landed / 20 + 1));
        clock_.moving = true;
    }
    field(m, c, x, 55, kRight - x, name);
}

// ---- performance --------------------------------------------------------------------

void PanelView::performance(const PanelModel& m, const Canvas& c) {
    const PanelTelemetry& t = m.telemetry();
    const bool off = t.state == PanelAudioState::Offline;
    headerRight(c, header(c, m.performancePage() == 0 ? "PERFORMANCE" : "DETAILS"), off ? "AUDIO OFF" : !t.valid ? "NO HOST" : t.stale ? "NO DATA" : "");
    if (!t.valid) {
        drawTextCentered(c, 64, 26, off ? "Audio is off" : "Waiting for the", Font::Text);
        drawTextCentered(c, 64, 37, off ? "no output device open" : "USB host to play", Font::Text);
        return;
    }
    if (m.performancePage() == 0) {
        const int end = drawText(c, kLeft, 13, number(static_cast<int>(m.shownLoad())), Font::Big);
        drawText(c, end + 3, 20, "%", Font::Tiny);
        drawText(c, kLeft, 29, "CPU LOAD", Font::Tiny);
        // Load over the last quarter of a minute; the dotted line is the block budget.
        const auto& history = m.loadHistory();
        const int n = static_cast<int>(PanelModel::kLoadHistory), x0 = kRight - n;
        dottedH(c, x0, kRight, 13, 3);
        for (int i = 0; i < n; ++i) { // newest at the right edge
            const int h = 1 + history[at(i)] * 19 / 100;
            c.shade(x0 + i, 35 - h, 35, Tone::Half);
            c.dot(x0 + i, 34 - h + 1);
        }
        drawText(c, kLeft, 40, "VOICES", Font::Tiny);
        voicePips(c, 66, 40, 4, t.voicesActive, t.voicesCap);
        drawTextRight(c, kRight, 40, fraction(static_cast<int>(t.voicesActive), static_cast<int>(t.voicesCap)), Font::Tiny);
        drawText(c, kLeft, 48, "PEAK", Font::Tiny);
        char db[16];
        if (t.hasSignal) std::snprintf(db, sizeof(db), "%.0f dB", static_cast<double>(t.peakDbfs));
        else std::snprintf(db, sizeof(db), "--");
        drawTextRight(c, kRight, 48, db, Font::Tiny);
        drawBar(c, {34, 49, 62, 3}, t.hasSignal ? std::clamp((t.peakDbfs + 60.0f) / 60.0f, 0.0f, 1.0f) : 0.0f, false);

        int x = kLeft - 2;
        auto counter = [&](int from, const char* what, std::uint32_t count) {
            const Str text = Str(what).add(compact(count));
            x = std::max(x + 2, from);
            if (count > 0) x = badge(c, x, 56, text);
            else x = drawText(c, x + 2, 57, text, Font::Tiny) + 2;
        };
        counter(0, "XRUN ", t.xruns);
        counter(43, "LATE ", t.lateBlocks);
        counter(86, "CLIP ", t.clips);
        return;
    }
    char text[24];
    int y = 12;
    auto row = [&](const char* what, std::string_view value) {
        drawText(c, kLeft, y, what, Font::Text);
        drawTextRight(c, kRight, y, value, Font::Text);
        y += 9;
    };
    row("Sample rate", number(static_cast<int>(t.sampleRate)));
    std::snprintf(text, sizeof(text), "%u  %.1f ms", static_cast<unsigned>(t.periodFrames),
                  t.sampleRate ? 1000.0 * t.periodFrames / t.sampleRate : 0.0);
    row("Period", text);
    std::snprintf(text, sizeof(text), "%.1f ms", static_cast<double>(t.worstBlockMs));
    row("Worst block", text);
    row("Lost events", compact(t.eventDrops));
    const bool sure = m.resetConfirming();
    if (sure) fillRound(c, {0, 51, kWidth, 12});
    else drawRound(c, {0, 51, kWidth, 12});
    drawTextCentered(c, 64, 53, sure ? "PUSH AGAIN TO RESET" : "RESET COUNTERS", Font::Text, !sure);
}

// ---- settings -----------------------------------------------------------------------

void PanelView::settings(const PanelModel& m, const Canvas& c) {
    constexpr int kRows = 5, kPitch = 10, kTop = 14;
    const int cursor = m.cursor();
    headerRight(c, header(c, "SETTINGS"), fraction(cursor + 1, kSettingsRowCount));
    const int top = std::clamp(cursor - kRows / 2, 0, kSettingsRowCount - kRows);
    const float scrolled = listTop_.to(clock_, static_cast<float>(top), 0.06f, 26.0f);
    const float mark = marker_.to(clock_, static_cast<float>(cursor), 0.06f, 26.0f);
    const bool still = scrolled == static_cast<float>(top);
    const Canvas list = c.clipped({0, kBody, 123, 54});
    for (int row = std::max(0, top - 1); row < std::min(kSettingsRowCount, top + kRows + 1); ++row) {
        const int y = kTop + nearest((static_cast<float>(row) - scrolled) * kPitch);
        if (still && (row < top || row >= top + kRows)) continue;
        const bool edit = row == cursor && m.settingsEditing();
        drawText(list, 4, y, PanelModel::settingsRowName(row), Font::Text);
        Str value(m.settingsRowValue(row));
        if (row == static_cast<int>(SettingsRow::Period)) value.add(" MS");
        if (row == static_cast<int>(SettingsRow::Back)) value = Str();
        const int x = drawTextRight(list, edit ? 111 : 118, y, value, Font::Text);
        if (!edit) continue;
        for (int k = 0; k < 3; ++k) { // arrows: turning changes this
            list.fill(x - 4 - k, y + 3 - (2 - k), 1, 2 * (2 - k) + 1);
            list.fill(114 + k, y + 3 - (2 - k), 1, 2 * (2 - k) + 1);
        }
    }
    const int y = kTop - 1 + nearest((mark - scrolled) * kPitch);
    if (!m.settingsEditing()) {
        list.invert({0, y, 1, 9});
        list.invert({1, y - 1, 120, 11});
        list.invert({121, y, 1, 9});
    } else { // the value under change stands alone, framed
        drawRound(list, {0, y - 1, 122, 11});
    }
    scrollbar(c, 12, 50, mark, kSettingsRowCount);
}

// ---- screensaver and engine card ------------------------------------------------------

void PanelView::saver(const PanelModel& m, const Canvas& c) {
    const float dt = saverMs_ && m.nowMs() > saverMs_ ? static_cast<float>(std::min<std::uint64_t>(m.nowMs() - saverMs_, 250)) : 100.0f;
    saverMs_ = std::max<std::uint64_t>(1, m.nowMs());
    if (m.settings().saver == SaverMode::Stars) {
        stars_.step(m.outputLevel(), dt);
        stars_.draw(c);
    } else {
        terrain_.step(m.scope(), m.outputLevel(), dt);
        terrain_.draw(c);
    }
}

// A full-screen greeting that a bright edge wipes in over Home and out again.
void PanelView::engineCard(const PanelModel& m, Display& d) {
    const EngineCard* card = m.cardFor(m.engineCardId());
    if (!card) return;
    constexpr float kIn = 170.0f, kOut = 130.0f, kAll = static_cast<float>(PanelModel::kCardMs);
    const float t = static_cast<float>(m.engineCardMs());
    std::array<std::uint8_t, 1024>& under = from_; // no page slides while a card is up
    std::memcpy(under.data(), d.frame(), under.size());

    d.clear();
    const Canvas c(d);
    const Canvas big = c.shifted(clock_.instant ? 0 : nearest(18.0f * (1.0f - easeOut(std::min(1.0f, t / 260.0f)))), 0);
    drawEmblem(c, 2, 2, card->id, 2);
    drawText(big, 58, 5, familyName(card->category), Font::Tiny);
    const Str name = upper(card->name);
    // Up to three lines, broken at spaces, in the largest face that lets every word stand whole.
    constexpr int kRoom = kRight - 58;
    std::string_view rest = name;
    Font f = Font::Big;
    for (std::size_t i = 0, from = 0; i <= rest.size(); ++i)
        if (i == rest.size() || rest[i] == ' ') {
            if (textWidth(Font::Big, rest.substr(from, i - from)) > kRoom) f = Font::TextBold;
            from = i + 1;
        }
    int y = 15;
    const int pitch = fontHeight(f) + 3;
    while (!rest.empty() && y + fontHeight(f) <= 50) {
        std::size_t cut = rest.size();
        while (cut != std::string_view::npos && cut > 0 && textWidth(f, rest.substr(0, cut)) > kRoom) cut = rest.rfind(' ', cut - 1);
        if (cut == std::string_view::npos || cut == 0) { drawText(big, 58, y, fitText(f, rest, kRoom), f); break; }
        drawText(big, 58, y, rest.substr(0, cut), f);
        rest = cut < rest.size() ? rest.substr(cut + 1) : std::string_view();
        y += pitch;
    }
    const Str line = upper(card->tagline);
    const Font tag = textWidth(Font::Text, line) <= kRight - kLeft ? Font::Text : Font::Tiny;
    drawTextCentered(c, 64, tag == Font::Text ? 54 : 56, fitText(tag, line, kRight - kLeft), tag);
    if (clock_.instant) return;

    clock_.moving = true;
    const bool leaving = t > kAll - kOut;
    const float p = leaving ? easeOut((t - (kAll - kOut)) / kOut) : easeOut(std::min(1.0f, (t + 20.0f) / kIn));
    const int edge = nearest(p * 134.0f);
    if (!leaving && edge >= kWidth) return;
    std::uint8_t* out = d.pixels();
    for (int x = 0; x < kWidth; ++x) {
        const bool ofCard = leaving ? x >= edge : x < edge;
        if (ofCard) continue;
        for (int page = 0; page < 8; ++page) out[page * kWidth + x] = under[at(page * kWidth + x)];
    }
    c.fill(edge - 3, 0, 3, kHeight);
    for (int x = edge; x < edge + 5; ++x) c.shade(x, 0, kHeight, Tone::Half);
}

bool drawPanel(const PanelModel& model, Display& display) {
    PanelView view;
    view.setTransitions(false);
    return view.draw(model, display) != PanelView::Motion::Still;
}

} // namespace zero::ui
