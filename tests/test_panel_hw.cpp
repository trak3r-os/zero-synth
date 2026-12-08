// ZERO-OS — tests for the panel hardware layer's pure logic: quadrature
// decoder, key debouncer, SSD1306 framebuffer/font, and the panel worker
// with a scripted fake input source.
#include "ui/gpio_panel_input.h"
#include "ui/panel_input.h"
#include "ui/panel_model.h"
#include "ui/panel_worker.h"
#include "ui/panel_telemetry.h"
#include "ui/panel_view.h"
#include "ui/ssd1306.h"
#include "core/engine_registry.h"
#include "test_framework.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace zero;
using namespace zero::ui;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

namespace {

// Scripted input source for worker tests.
class FakeInput final : public PanelInputSource {
public:
    void push(PanelAction a) { actions_.push_back(a); }
    bool pollAction(PanelAction& out) override {
        if (pos_ >= actions_.size()) return false;
        out = actions_[pos_++];
        return true;
    }
    std::vector<PanelAction> actions_;
    size_t pos_ = 0;
};

} // namespace

ZERO_TEST(PanelHw, QuadratureOneDetentPerCycle) {
    QuadratureDecoder q;
    int steps = 0;
    for (int i = 0; i < 5; ++i) { // 5 CW cycles -> exactly five +1 detents
        q.feed(1, 0); q.feed(0, 0); q.feed(0, 1);
        steps += q.feed(1, 1);
    }
    ZERO_CHECK(steps == 5);
    q.reset();
    steps = 0;
    for (int i = 0; i < 3; ++i) { // 3 CCW cycles -> exactly three -1 detents
        q.feed(0, 1); q.feed(0, 0); q.feed(1, 0);
        steps += q.feed(1, 1);
    }
    ZERO_CHECK(steps == -3);
}

ZERO_TEST(PanelHw, QuadratureBounceDoesNotEmit) {
    QuadratureDecoder q;
    // Jitter around idle without completing a cycle: no detent.
    q.feed(1, 0); q.feed(1, 1); q.feed(1, 0); q.feed(1, 1);
    ZERO_CHECK(q.feed(1, 1) == 0);
    q.reset();
    q.feed(1, 0); q.feed(1, 1);
    ZERO_CHECK(q.feed(1, 1) == 0);
}

ZERO_TEST(PanelHw, KeyShortPressIsSelectLongPressIsBack) {
    KeyDebouncer k(600, 30);
    // Bounce below debounce: no event.
    ZERO_CHECK(k.feed(true, 0) == KeyEvent::None);
    ZERO_CHECK(k.feed(false, 10) == KeyEvent::None);
    // Clean short press at t=100..250.
    ZERO_CHECK(k.feed(true, 100) == KeyEvent::None);
    ZERO_CHECK(k.feed(true, 140) == KeyEvent::None); // past debounce, armed
    ZERO_CHECK(k.feed(false, 250) == KeyEvent::ShortPress);
    // Long press: hold past 600 ms -> LongPress once, release silent.
    ZERO_CHECK(k.feed(true, 1000) == KeyEvent::None);
    ZERO_CHECK(k.feed(true, 1500) == KeyEvent::None);
    ZERO_CHECK(k.feed(true, 1700) == KeyEvent::LongPress);
    ZERO_CHECK(k.feed(true, 1750) == KeyEvent::None);
    ZERO_CHECK(k.feed(false, 1800) == KeyEvent::None);
}

// '[' ']' (macro bars), '^' (edit hint) and '_' (engine ids) are used by the
// panel text; they must not fall back to the '?' glyph.
ZERO_TEST(PanelHw, PanelPunctuationHasOwnGlyphs) {
    auto glyph = [](char c) {
        Ssd1306Display d;
        d.clear();
        d.drawText(0, 0, std::string(1, c));
        return std::vector<std::uint8_t>(d.frame(), d.frame() + 5);
    };
    const auto question = glyph('?');
    const char used[] = {'[', ']', '^', '_'};
    for (char c : used) ZERO_CHECK(glyph(c) != question);
    ZERO_CHECK(glyph('[') != glyph(']'));
}

ZERO_TEST(PanelHw, FramebufferDrawsTextPixels) {
    Ssd1306Display d;
    d.clear();
    // Blank frame has no pixels.
    unsigned int lit = 0;
    for (unsigned int i = 0; i < 128 * 64 / 8; ++i) lit += __builtin_popcount(d.frame()[i]);
    ZERO_CHECK(lit == 0);
    d.drawText(0, 0, "ZERO-OS");
    lit = 0;
    for (unsigned int i = 0; i < 128 * 64 / 8; ++i) lit += __builtin_popcount(d.frame()[i]);
    ZERO_CHECK(lit > 50); // 7 glyphs lit
    // Second line at y=8 lands in page 1.
    d.clear();
    d.drawText(0, 8, "A");
    ZERO_CHECK(d.frame()[128] != 0); // page 1, first column
    ZERO_CHECK(d.frame()[0] == 0);
    // Out-of-range text does not crash and clips.
    d.drawText(120, 60, "WIDE TEXT THAT CLIPS");
    d.setPixel(200, 200, true); // ignored
}

ZERO_TEST(PanelHw, WorkerAppliesInputToModel) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel model(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    FakeInput input;
    Ssd1306Display display; // headless: flush() is a no-op
    // Home -> Select (Engine screen) -> Down x2 -> Select picks "fm".
    input.push(PanelAction::Select);
    input.push(PanelAction::Down);
    input.push(PanelAction::Down);
    input.push(PanelAction::Select);
    PanelWorker w(model, input, display);
    ZERO_CHECK(w.start());
    // Let the worker consume the queued actions.
    for (int i = 0; i < 100 && model.currentEngineId() != "fm"; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    w.stop();
    ZERO_CHECK(model.currentEngineId() == "fm");
    ZERO_CHECK(model.screen() == PanelScreen::Home);
}

// ---- graphics primitives and the graphical panel view ----

namespace {
unsigned litPixels(const Ssd1306Display& d) {
    unsigned n = 0;
    for (unsigned i = 0; i < 128 * 64 / 8; ++i) n += static_cast<unsigned>(__builtin_popcount(d.frame()[i]));
    return n;
}
bool pixel(const Ssd1306Display& d, unsigned x, unsigned y) {
    return (d.frame()[(y / 8) * 128 + x] >> (y % 8)) & 1u;
}
} // namespace

ZERO_TEST(PanelHw, GraphicsPrimitivesClipAndDraw) {
    Ssd1306Display d;
    d.fillRect(10, 10, 4, 3);
    ZERO_CHECK(litPixels(d) == 12);
    d.invertRect(10, 10, 4, 3);
    ZERO_CHECK(litPixels(d) == 0);
    d.drawRect(0, 0, 128, 64);                  // frame outline: 2*(128+64)-4
    ZERO_CHECK(litPixels(d) == 2u * (128 + 64) - 4);
    d.clear();
    d.fillRect(-5, -5, 10, 10);                 // clipped at the top-left corner
    ZERO_CHECK(litPixels(d) == 25);
    d.fillRect(120, 60, 50, 50);                // clipped at the bottom-right
    ZERO_CHECK(litPixels(d) == 25 + 8 * 4);
    d.clear();
    d.drawLine(0, 0, 127, 63);
    ZERO_CHECK(pixel(d, 0, 0) && pixel(d, 127, 63));
    d.clear();
    d.drawLine(-10, -10, 200, 200);             // fully off-grid ends must not crash
    ZERO_CHECK(litPixels(d) > 0);
    d.clear();
    d.drawTextScaled(0, 0, "A", 2);
    ZERO_CHECK(litPixels(d) == 4 * [] { Ssd1306Display t; t.drawText(0, 0, "A"); return litPixels(t); }());
    ZERO_CHECK(Ssd1306Display::textWidth("ABC") == 17);
}

ZERO_TEST(PanelHw, GraphicalViewRendersEveryScreenInsideTheFrame) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel panel(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    ZERO_CHECK(panel.selectEngine("sine"));
    std::vector<std::vector<std::uint8_t>> frames;
    auto snap = [&](unsigned telemetryStep) {
        panel.setTelemetry(scriptedTelemetry(telemetryStep));
        Ssd1306Display d;
        drawPanel(panel, d);
        ZERO_CHECK(litPixels(d) > 100);          // never a blank screen
        frames.emplace_back(d.frame(), d.frame() + 1024);
    };
    snap(2);                                      // Home
    panel.handleAction(PanelAction::Select); snap(2);  // Engine list
    panel.handleAction(PanelAction::Back);
    panel.handleAction(PanelAction::Down); snap(2);    // Preset list
    panel.handleAction(PanelAction::Back);
    panel.handleAction(PanelAction::Up); snap(2);      // Macros
    panel.handleAction(PanelAction::Back);
    panel.handleAction(PanelAction::Left);
    for (unsigned step = 0; step < kScriptedTelemetryCount; ++step) snap(step);   // Performance, all scenarios
    panel.handleAction(PanelAction::Select);
    for (unsigned step = 0; step < kScriptedTelemetryCount; ++step) snap(step);   // Details
    // Distinct screens look distinct.
    ZERO_CHECK(frames[0] != frames[1]);
    ZERO_CHECK(frames[1] != frames[2]);
    ZERO_CHECK(frames[2] != frames[3]);
    ZERO_CHECK(frames[4 + 2] != frames[4 + 5]);   // normal vs xrun telemetry
}
