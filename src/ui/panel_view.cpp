#include "ui/panel_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace zero::ui {

namespace {

constexpr int kW = static_cast<int>(Ssd1306Display::kWidth);
constexpr int kBodyTop = 13;
constexpr int kFooterY = 57;

std::string clip(const std::string& s, std::size_t n) { return s.size() > n ? s.substr(0, n) : s; }

// Filled band across the top; text is drawn dark on it.
void header(Ssd1306Display& d, const std::string& title, const std::string& right = "") {
    d.fillRect(0, 0, kW, 11, true);
    d.drawTextScaled(3, 2, title, 1, false);
    if (!right.empty()) d.drawTextScaled(kW - 3 - Ssd1306Display::textWidth(right), 2, right, 1, false);
}

void meter(Ssd1306Display& d, int x, int y, int w, int h, float frac) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    d.drawRect(x, y, w, h, true);
    const int fill = static_cast<int>(std::lround(frac * (w - 4)));
    d.fillRect(x + 2, y + 2, fill, h - 4, true);
}

void segments(Ssd1306Display& d, int x, int y, int w, int h, unsigned active, unsigned cap) {
    if (cap == 0) return;
    const int pitch = std::max(3, w / static_cast<int>(cap));
    const int bw = pitch - 2;
    for (unsigned i = 0; i < cap; ++i) {
        const int px = x + static_cast<int>(i) * pitch;
        if (i < active) d.fillRect(px, y, bw, h, true);
        else d.drawRect(px, y, bw, h, true);
    }
}

std::string statusChip(const PanelTelemetry& t) {
    const std::string s = audioStatusText(t);
    if (s == "AUDIO OK") return "OK";
    if (s == "WAIT HOST") return "WAIT";
    if (s == "OFFLINE") return "OFF";
    return s; // XRUN
}

float peakFraction(const PanelTelemetry& t) {
    if (!t.valid || !t.hasSignal) return 0.0f;
    return std::clamp((t.peakDbfs + 60.0f) / 60.0f, 0.0f, 1.0f);
}

void list(Ssd1306Display& d, const std::string& title, const std::vector<std::string>& items, int cursor) {
    const int rows = 5, pitch = 10;
    const int n = static_cast<int>(items.size());
    char count[24];
    std::snprintf(count, sizeof(count), "%d/%d", n == 0 ? 0 : cursor + 1, n);
    header(d, title, count);
    if (n == 0) { d.drawTextScaled(4, 30, "(NONE)"); return; }
    const int top = std::clamp(cursor - (rows - 1), 0, std::max(0, n - rows));
    for (int i = 0; i < rows && top + i < n; ++i) {
        const int idx = top + i, y = kBodyTop + 1 + i * pitch;
        const bool sel = idx == cursor;
        if (sel) d.fillRect(0, y - 1, 122, 9, true);
        d.drawTextScaled(4, y, clip(items[static_cast<std::size_t>(idx)], 19), 1, !sel);
    }
    if (n > rows) { // scrollbar: dotted track + solid thumb
        for (int y = kBodyTop; y < 63; y += 2) d.setPixel(126, static_cast<unsigned>(y), true);
        const int track = 50, thumb = std::max(5, track * rows / n);
        const int ty = kBodyTop + (track - thumb) * top / std::max(1, n - rows);
        d.fillRect(125, ty, 3, thumb, true);
    }
}

void home(const PanelModel& m, Ssd1306Display& d) {
    const PanelTelemetry& t = m.telemetry();
    header(d, "ZERO-OS", statusChip(t));
    // MIDI activity lamp (filled = traffic since last clear).
    d.drawRect(62, 2, 7, 7, false);
    if (m.midiActivity()) d.fillRect(63, 3, 5, 5, false);
    d.drawTextScaled(72, 2, "MIDI", 1, false);

    const std::string name = m.engine() ? m.engine()->info().name : "-";
    const unsigned scale = Ssd1306Display::textWidth(name, 2) <= kW - 4 ? 2 : 1;
    d.drawTextScaled(2, scale == 2 ? 15 : 19, name, scale, true);
    // CPU = DSP load of the audio thread (render time / block time), right of the preset name.
    // Inverted when close to the block budget; "--" when the snapshot is stale.
    d.drawTextScaled(2, 31, clip(m.currentPresetName(), t.valid ? 12 : 21), 1, true);
    if (t.valid) {
        const std::string cpu = t.stale ? std::string("CPU --")
                                        : "CPU " + std::to_string(t.renderLoadPercent) + "%";
        const int w = Ssd1306Display::textWidth(cpu);
        const int x = kW - 4 - w;
        const bool hot = !t.stale && t.renderLoadPercent >= 90;
        if (hot) d.fillRect(x - 2, 30, w + 4, 9, true);
        d.drawTextScaled(x, 31, cpu, 1, !hot);
    }

    d.drawTextScaled(2, 40, "VOICES", 1, true);
    const unsigned active = t.valid ? t.voicesActive : (m.engine() ? m.engine()->activeVoiceCount() : 0);
    if (t.valid && t.voicesCap > 0 && t.voicesCap <= 16) {
        segments(d, 44, 39, 80, 7, active, t.voicesCap);
    } else {
        d.drawTextScaled(44, 40, std::to_string(active), 1, true);
    }
    d.drawTextScaled(2, 48, "OUT", 1, true);
    meter(d, 26, 47, 98, 7, peakFraction(t));

    // Menu selector: rotate to change the highlighted entry, push to enter.
    d.fillRect(0, 55, kW, 9, true);
    const std::string item = homeItemName(m.menuIndex());
    const int tw = Ssd1306Display::textWidth(item);
    d.drawTextScaled((kW - tw) / 2, kFooterY, item, 1, false);
    d.drawTextScaled(4, kFooterY, "<", 1, false);
    d.drawTextScaled(kW - 4 - 5, kFooterY, ">", 1, false);
    // Position dots, one per entry.
    for (int i = 0; i < kHomeItemCount; ++i) {
        const int x = 14 + i * 4;
        if (i == m.menuIndex()) d.fillRect(x, 58, 3, 3, false);
        else d.setPixel(static_cast<unsigned>(x + 1), 59, false);
    }
}

void macros(const PanelModel& m, Ssd1306Display& d) {
    header(d, "MACROS", clip(m.currentEngineId(), 14));
    const unsigned n = std::min<unsigned>(m.macroCount(), 4);
    if (n == 0) { d.drawTextScaled(4, 30, "NO MACROS", 2); return; }
    for (unsigned i = 0; i < n; ++i) {
        const int y = 15 + static_cast<int>(i) * 11;
        const bool sel = static_cast<int>(i) == m.cursor();
        const bool edit = sel && m.editing();
        const float v = edit ? m.editValue() : m.macroValue(i);
        if (sel) d.fillRect(0, y - 1, 38, 9, true);
        d.drawTextScaled(2, y, clip(m.macroName(i), 6), 1, !sel);
        if (edit) d.drawRect(40, y - 2, 64, 11, true); // edit frame around the bar
        meter(d, 42, y - 1, 60, 9, v);
        char pct[8];
        std::snprintf(pct, sizeof(pct), "%d", static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 100.0f)));
        d.drawTextScaled(108, y, pct, 1, true);
    }
    d.drawTextScaled(2, kFooterY, m.editing() ? "TURN:SET PUSH:OK" : "PUSH:EDIT HOLD:BACK", 1, true);
}

void chip(Ssd1306Display& d, int x, int y, const std::string& label, unsigned value) {
    const std::string text = label + " " + std::to_string(value);
    const int w = Ssd1306Display::textWidth(text) + 4;
    if (value > 0) d.fillRect(x, y - 1, w, 9, true);
    d.drawTextScaled(x + 2, y, text, 1, value == 0);
}

void performance(const PanelModel& m, Ssd1306Display& d) {
    const PanelTelemetry& t = m.telemetry();
    if (m.performancePage() == 0) {
        header(d, "PERFORMANCE", t.stale ? "STALE" : statusChip(t));
        if (!t.valid) { d.drawTextScaled(10, 28, "WAIT HOST", 2); return; }
        d.drawTextScaled(2, 16, "VOICES", 1, true);
        segments(d, 44, 15, 54, 7, t.voicesActive, std::min(16u, std::max(1u, t.voicesCap)));
        d.drawTextScaled(104, 16, std::to_string(t.voicesActive) + "/" + std::to_string(t.voicesCap), 1, true);
        d.drawTextScaled(2, 26, "LOAD", 1, true);
        meter(d, 44, 24, 54, 9, std::min(1.0f, t.renderLoadPercent / 100.0f));
        d.drawTextScaled(104, 26, std::to_string(t.renderLoadPercent) + "%", 1, true);
        d.drawTextScaled(2, 36, "PEAK", 1, true);
        meter(d, 44, 34, 54, 9, peakFraction(t));
        char db[16];
        if (t.hasSignal) std::snprintf(db, sizeof(db), "%.0f", static_cast<double>(t.peakDbfs));
        else std::snprintf(db, sizeof(db), "--");
        d.drawTextScaled(104, 36, db, 1, true);
        chip(d, 2, 46, "XRUN", t.xruns);
        chip(d, 44, 46, "LATE", t.lateBlocks);
        chip(d, 86, 46, "CLIP", t.clips);
        d.drawTextScaled(2, kFooterY, "PUSH:DETAILS", 1, true);
    } else {
        header(d, "PERF DETAILS", t.stale ? "STALE" : "");
        if (!t.valid) { d.drawTextScaled(10, 28, "WAIT HOST", 2); return; }
        struct Row { const char* k; std::string v; };
        char worst[16];
        std::snprintf(worst, sizeof(worst), "%.4gMS", static_cast<double>(t.worstBlockMs));
        const Row rows[] = {{"RATE", std::to_string(t.sampleRate)}, {"PERIOD", std::to_string(t.periodFrames)},
                            {"WORST", worst}, {"CLIPS", std::to_string(t.clips)},
                            {"DROPS", std::to_string(t.eventDrops)}};
        int y = kBodyTop + 2;
        for (const Row& r : rows) {
            d.drawTextScaled(2, y, r.k, 1, true);
            d.drawTextScaled(kW - 3 - Ssd1306Display::textWidth(r.v), y, r.v, 1, true);
            y += 8;
        }
        if (m.resetConfirming()) {
            d.fillRect(0, kFooterY - 2, kW, 9, true);
            d.drawTextScaled(3, kFooterY, "RESET? PUSH=YES HOLD=NO", 1, false);
        } else {
            d.drawTextScaled(2, kFooterY, "PUSH:RESET COUNTERS", 1, true);
        }
    }
}

void settings(const PanelModel& m, Ssd1306Display& d) {
    const int rows = 5, pitch = 10, n = kSettingsRowCount;
    char count[24];
    std::snprintf(count, sizeof(count), "%d/%d", m.cursor() + 1, n);
    header(d, "SETTINGS", count);
    const int cursor = m.cursor();
    const int top = std::clamp(cursor - (rows - 1), 0, n - rows);
    for (int i = 0; i < rows && top + i < n; ++i) {
        const int idx = top + i, y = kBodyTop + 1 + i * pitch;
        const bool sel = idx == cursor;
        const bool edit = sel && m.settingsEditing();
        if (sel) d.fillRect(0, y - 1, 122, 9, true);
        d.drawTextScaled(4, y, PanelModel::settingsRowName(idx), 1, !sel);
        std::string v = m.settingsRowValue(idx);
        if (edit) v = "< " + v + " >"; // rotate to change, push to confirm
        const int vx = 118 - Ssd1306Display::textWidth(v);
        d.drawTextScaled(vx, y, v, 1, !sel);
    }
    for (int y = kBodyTop; y < 63; y += 2) d.setPixel(126, static_cast<unsigned>(y), true);
    const int track = 50, thumb = std::max(5, track * rows / n);
    const int ty = kBodyTop + (track - thumb) * top / std::max(1, n - rows);
    d.fillRect(125, ty, 3, thumb, true);
}

} // namespace

void drawPanel(const PanelModel& model, Ssd1306Display& display) {
    display.clear();
    switch (model.screen()) {
    case PanelScreen::Home: home(model, display); break;
    case PanelScreen::Engine: list(display, "ENGINE", model.engineIds(), model.cursor()); break;
    case PanelScreen::Preset: list(display, "PRESET", model.presetNames(), model.cursor()); break;
    case PanelScreen::Macros: macros(model, display); break;
    case PanelScreen::Performance: performance(model, display); break;
    case PanelScreen::Settings: settings(model, display); break;
    }
}

} // namespace zero::ui
