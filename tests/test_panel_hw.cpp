// ZERO-OS — tests for the panel hardware layer's pure logic: quadrature
// decoder, key debouncer, SSD1306 framebuffer/font, and the panel worker
// with a scripted fake input source.
#include "ui/gpio_panel_input.h"
#include "ui/panel_input.h"
#include "ui/panel_settings.h"
#include "ui/panel_model.h"
#include "ui/panel_worker.h"
#include "ui/panel_telemetry.h"
#include "ui/panel_view.h"
#include "ui/ssd1306.h"
#include "core/engine_registry.h"
#include "test_framework.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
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

ZERO_TEST(PanelHw, WorkerPollsTheTelemetrySourceAndFeedsTheModel) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel model(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    FakeInput input;
    Ssd1306Display display;
    PanelWorker w(model, input, display);
    std::atomic<int> calls{0};
    w.setTelemetrySource([&](PanelTelemetry& t, std::uint64_t) {
        ++calls;
        t = scriptedTelemetry(2);
        t.renderLoadPercent = 42;
        return true;
    });
    ZERO_CHECK(w.start());
    for (int i = 0; i < 100 && calls.load() < 3; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    w.setTelemetrySource(nullptr);                            // can be cleared while running
    const int atClear = calls.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(450));
    w.stop();
    ZERO_CHECK(atClear >= 3);                                 // about 5 Hz
    ZERO_CHECK(calls.load() <= atClear + 1);                  // cleared: polling stopped
    ZERO_CHECK(model.telemetry().valid && model.telemetry().renderLoadPercent == 42);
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

ZERO_TEST(PanelHw, HomeDrawsTheCpuReadoutOnlyWithLiveTelemetry) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel panel(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    ZERO_CHECK(panel.selectEngine("sine"));
    // The readout sits right of the preset name: x 80..124, y 30..39 (nothing else draws there).
    auto litInReadout = [&](unsigned step) {
        panel.setTelemetry(scriptedTelemetry(step));
        Ssd1306Display d;
        drawPanel(panel, d);
        unsigned n = 0;
        for (unsigned y = 30; y < 40; ++y)
            for (unsigned x = 80; x < 125; ++x) n += pixel(d, x, y) ? 1u : 0u;
        return n;
    };
    ZERO_CHECK(litInReadout(0) == 0);              // offline: no number is invented
    ZERO_CHECK(litInReadout(2) > 20);              // 28 %: text
    ZERO_CHECK(litInReadout(6) > 20);              // stale: "CPU --" is drawn, not a stale number
    const unsigned normal = litInReadout(2);
    const unsigned hot = litInReadout(5);          // 96 %: inverted box, many more pixels lit
    ZERO_CHECK(hot > normal + 100);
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

// ---- settings, idle timer, display controls, worker power policy ----

ZERO_TEST(PanelHw, DecoderMatchesEdgesCapturedFromTheRealEncoder) {
    // Edge order recorded on the Pi (idle high): one direction is
    // CLK fall, DT fall, CLK rise, DT rise; the other has DT leading.
    QuadratureDecoder q;
    q.sync(true, true);
    int sum = 0;
    sum += q.feed(false, true);  // CLK fall
    sum += q.feed(false, false); // DT fall
    sum += q.feed(true, false);  // CLK rise
    sum += q.feed(true, true);   // DT rise
    ZERO_CHECK(sum == -1);
    sum = 0;
    sum += q.feed(true, false);  // DT fall
    sum += q.feed(false, false); // CLK fall
    sum += q.feed(false, true);  // DT rise
    sum += q.feed(true, true);   // CLK rise
    ZERO_CHECK(sum == 1);
    // sync() adopts a knob resting at a different detent without a step.
    q.sync(false, false);
    ZERO_CHECK(q.feed(false, false) == 0);
}

ZERO_TEST(PanelHw, StepChoiceWalksTheTableAndClamps) {
    const auto& t = SettingChoices::kDimAfter; // 0 1 2 5 10 15 30
    const unsigned n = sizeof(t) / sizeof(t[0]);
    ZERO_CHECK(stepChoice(t, n, 2, +1) == 5);
    ZERO_CHECK(stepChoice(t, n, 2, -1) == 1);
    ZERO_CHECK(stepChoice(t, n, 30, +1) == 30);
    ZERO_CHECK(stepChoice(t, n, 0, -1) == 0);
    ZERO_CHECK(stepChoice(t, n, 7, +1) == 10);  // off-table value moves forward
    ZERO_CHECK(stepChoice(t, n, 7, -1) == 5);   // ...and backward
    ZERO_CHECK(contrastForPercent(0) == 0);
    ZERO_CHECK(contrastForPercent(100) == 255);
    ZERO_CHECK(contrastForPercent(50) == 128);
}

ZERO_TEST(PanelHw, SettingsFileRoundTripsAndSanitizes) {
    const std::string path = "zero_panel_settings_test.conf";
    PanelSettings s;
    s.brightness = 40;
    s.dimAfterMin = 5;
    s.dimLevel = 20;
    s.sleepAfterMin = 60;
    s.flip = true;
    s.reverseEncoder = true;
    s.usbMode = UsbMode::Audio;
    ZERO_CHECK(savePanelSettings(path, s));
    PanelSettings back;
    ZERO_CHECK(loadPanelSettings(path, back));
    ZERO_CHECK(back == s);
    ZERO_CHECK(back.usbMode == UsbMode::Audio);
    {   // the privileged applier (scripts/usb-mode.sh) greps this exact line
        std::FILE* r = std::fopen(path.c_str(), "r");
        ZERO_CHECK(r != nullptr);
        char buf[256] = {0};
        const std::size_t n = std::fread(buf, 1, sizeof(buf) - 1, r);
        std::fclose(r);
        ZERO_CHECK(n > 0 && std::string(buf).find("\nusb_mode=audio\n") != std::string::npos);
    }
    s.usbMode = UsbMode::Ethernet;
    ZERO_CHECK(savePanelSettings(path, s));
    PanelSettings eth;
    eth.usbMode = UsbMode::Audio;                          // file must override the in-memory value
    ZERO_CHECK(loadPanelSettings(path, eth) && eth.usbMode == UsbMode::Ethernet);
    // Garbage values are clamped; unknown keys and bad lines are ignored.
    std::FILE* f = std::fopen(path.c_str(), "w");
    ZERO_CHECK(f != nullptr);
    std::fputs("brightness=0\ndim_level=0\nnonsense\nunknown=3\nsleep_after_min=999\nusb_mode=bogus\n", f);
    std::fclose(f);
    PanelSettings clamped;
    ZERO_CHECK(loadPanelSettings(path, clamped));
    ZERO_CHECK(clamped.brightness == 10);
    ZERO_CHECK(clamped.dimLevel == 1);
    ZERO_CHECK(clamped.sleepAfterMin == PanelSettings{}.sleepAfterMin); // 999 does not fit: line skipped
    ZERO_CHECK(clamped.usbMode == UsbMode::Ethernet);                   // unknown word: safe default kept
    for (const char* bogus : {"usb_mode=audiox\n", "usb_mode=Audio\n", "usb_mode=audio ;x\n", "usb_mode=\n"}) {
        std::FILE* g = std::fopen(path.c_str(), "w");
        ZERO_CHECK(g != nullptr);
        std::fputs(bogus, g);
        std::fclose(g);
        PanelSettings keep;                                              // default = Ethernet
        ZERO_CHECK(loadPanelSettings(path, keep) && keep.usbMode == UsbMode::Ethernet);
    }
    {   // exact "audio" with CRLF is still audio
        std::FILE* g = std::fopen(path.c_str(), "w");
        std::fputs("usb_mode=audio\r\n", g);
        std::fclose(g);
        PanelSettings a;
        ZERO_CHECK(loadPanelSettings(path, a) && a.usbMode == UsbMode::Audio);
    }
    std::remove(path.c_str());
    PanelSettings missing;
    ZERO_CHECK(!loadPanelSettings("does/not/exist.conf", missing));
}

ZERO_TEST(PanelHw, SettingsFileKeepsOnlyTheOfferedAudioPeriods) {
    const std::string path = "zero_panel_period_test.conf";
    PanelSettings s;
    ZERO_CHECK(s.blockFrames == 0);
    ZERO_CHECK(savePanelSettings(path, s));                 // never chosen: no block line at all
    {
        std::FILE* r = std::fopen(path.c_str(), "r");
        ZERO_CHECK(r != nullptr);
        char buf[256] = {0};
        std::fread(buf, 1, sizeof(buf) - 1, r);
        std::fclose(r);
        ZERO_CHECK(std::string(buf).find("block=") == std::string::npos);
    }
    for (std::uint16_t b : SettingChoices::kBlock) {        // 64, 128, 256, 512 (> 255: not an 8-bit key)
        s.blockFrames = b;
        ZERO_CHECK(savePanelSettings(path, s));
        PanelSettings back;
        ZERO_CHECK(loadPanelSettings(path, back) && back.blockFrames == b && back == s);
    }
    for (const char* bad : {"block=0\n", "block=100\n", "block=1024\n", "block=-128\n", "block=abc\n", "block=\n"}) {
        std::FILE* g = std::fopen(path.c_str(), "w");
        ZERO_CHECK(g != nullptr);
        std::fputs(bad, g);
        std::fclose(g);
        PanelSettings keep;
        keep.blockFrames = 128;                             // an invalid line keeps the current value
        ZERO_CHECK(loadPanelSettings(path, keep) && keep.blockFrames == 128);
    }
    PanelSettings dirty;
    dirty.blockFrames = 300;                                // sanitize() drops values that are not offered
    ZERO_CHECK(sanitize(dirty).blockFrames == 0);
    ZERO_CHECK(isValidBlock(64) && isValidBlock(512) && !isValidBlock(0) && !isValidBlock(192));
    ZERO_CHECK(stepChoice16(SettingChoices::kBlock, 4, 256, +1) == 512);
    ZERO_CHECK(stepChoice16(SettingChoices::kBlock, 4, 64, -1) == 64);
    std::remove(path.c_str());
}

ZERO_TEST(PanelHw, WorkerCallsTheSettingsListenerOnlyWhenASettingIsConfirmed) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel model(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    model.setActiveBlock(256);
    Ssd1306Display display;
    std::atomic<int> calls{0};
    std::atomic<unsigned> lastBlock{0};
    {   // Phase 1: navigate to PERIOD and preview 128 without confirming. All input goes through the worker.
        FakeInput input;
        for (int i = 0; i < 4; ++i) input.push(PanelAction::Next);          // Home menu: Settings
        input.push(PanelAction::Select);
        for (int i = 0; i < static_cast<int>(SettingsRow::Period); ++i) input.push(PanelAction::Next);
        input.push(PanelAction::Select);                                      // edit
        input.push(PanelAction::Prev);                                        // 256 -> 128 (preview)
        PanelWorker w(model, input, display);                                 // no settings path: listener still runs
        w.setSettingsListener([&](const PanelSettings& s) { ++calls; lastBlock = s.blockFrames; });
        ZERO_CHECK(w.start());
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        w.stop();
        ZERO_CHECK(calls.load() == 0);                                        // only previewed
    }
    ZERO_CHECK(model.settingsEditing() && model.settings().blockFrames == 128);
    {   // Phase 2: confirm.
        FakeInput input;
        input.push(PanelAction::Select);
        PanelWorker w(model, input, display);
        w.setSettingsListener([&](const PanelSettings& s) { ++calls; lastBlock = s.blockFrames; });
        ZERO_CHECK(w.start());
        for (int i = 0; i < 100 && calls.load() == 0; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        w.stop();
    }
    ZERO_CHECK(calls.load() == 1);
    ZERO_CHECK(lastBlock.load() == 128);
}

ZERO_TEST(PanelHw, IdleTimerDimsThenSleepsAndWakesOnActivity) {
    PanelSettings s;
    s.dimAfterMin = 2;
    s.sleepAfterMin = 10;
    IdleTimer t;
    t.activity(0);
    ZERO_CHECK(t.update(119'999, s) == ScreenState::Awake);
    ZERO_CHECK(t.update(120'000, s) == ScreenState::Dimmed);
    ZERO_CHECK(t.update(599'999, s) == ScreenState::Dimmed);
    ZERO_CHECK(t.update(600'000, s) == ScreenState::Sleep);
    ZERO_CHECK(t.activity(601'000) == ScreenState::Sleep); // reports what it woke from
    ZERO_CHECK(t.update(601'000, s) == ScreenState::Awake);
    s.dimAfterMin = 0;
    s.sleepAfterMin = 0; // both disabled: never leaves Awake
    ZERO_CHECK(t.update(100'000'000, s) == ScreenState::Awake);
}

ZERO_TEST(PanelHw, DisplayControlsAreTrackedHeadless) {
    Ssd1306Display d;
    ZERO_CHECK(d.powered() && !d.flipped());
    d.setContrast(0x20);
    d.setPower(false);
    d.setFlip(true);
    ZERO_CHECK(d.contrast() == 0x20);
    ZERO_CHECK(!d.powered());
    ZERO_CHECK(d.flipped());
}

namespace {
class LiveInput final : public PanelInputSource {
public:
    void push(PanelAction a) {
        std::lock_guard<std::mutex> g(m_);
        q_.push_back(a);
    }
    bool pollAction(PanelAction& out) override {
        std::lock_guard<std::mutex> g(m_);
        if (q_.empty()) return false;
        out = q_.front();
        q_.erase(q_.begin());
        return true;
    }
private:
    std::mutex m_;
    std::vector<PanelAction> q_;
};

template <typename F>
bool waitFor(F cond) {
    for (int i = 0; i < 400; ++i) {
        if (cond()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return cond();
}
} // namespace

ZERO_TEST(PanelHw, WorkerDimsThenMinimumBrightnessNeverOffAndInputWakes) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel model(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    PanelSettings s;
    s.brightness = 80;
    s.dimAfterMin = 1;
    s.dimLevel = 10;
    s.sleepAfterMin = 2;
    model.setSettings(s);
    LiveInput input;
    Ssd1306Display display;
    std::atomic<std::uint64_t> clock{0};
    PanelWorker w(model, input, display);
    w.setClock([&] { return clock.load(); });
    ZERO_CHECK(w.start());
    ZERO_CHECK(waitFor([&] { return display.contrast() == contrastForPercent(80); }));
    clock = 60'000;
    ZERO_CHECK(waitFor([&] { return display.contrast() == contrastForPercent(10); }));
    clock = 120'000;
    ZERO_CHECK(waitFor([&] { return display.contrast() == 0; }));
    ZERO_CHECK(display.powered()); // minimum brightness, never display-off
    // Any input restores full brightness and is handled normally.
    input.push(PanelAction::Next);
    ZERO_CHECK(waitFor([&] { return display.contrast() == contrastForPercent(80); }));
    ZERO_CHECK(waitFor([&] { return model.menuIndex() == 1; }));
    ZERO_CHECK(display.powered());
    // Idle again: it dims again from the moment of that input.
    clock = 120'000 + 60'000;
    ZERO_CHECK(waitFor([&] { return display.contrast() == contrastForPercent(10); }));
    w.stop();
}

ZERO_TEST(PanelHw, WorkerPersistsConfirmedSettingsAndReloadsThem) {
    const std::string path = "zero_worker_settings_test.conf";
    std::remove(path.c_str());
    {
        EngineRegistry::instance().registerBuiltinEngines();
        PanelModel model(EngineRegistry::instance(), ZERO_PRESETS_DIR);
        LiveInput input;
        Ssd1306Display display;
        PanelWorker w(model, input, display);
        w.setSettingsPath(path); // file missing: defaults stay
        ZERO_CHECK(w.start());
        // Home -> SETTINGS (4 turns + push), edit BRIGHTNESS down one step, confirm.
        for (int i = 0; i < 4; ++i) input.push(PanelAction::Next);
        input.push(PanelAction::Select);
        input.push(PanelAction::Select);
        input.push(PanelAction::Prev);
        input.push(PanelAction::Select);
        ZERO_CHECK(waitFor([&] {
            PanelSettings on;
            return loadPanelSettings(path, on) && on.brightness == 70;
        }));
        w.stop();
    }
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel again(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    LiveInput input2;
    Ssd1306Display display2;
    PanelWorker w2(again, input2, display2);
    w2.setSettingsPath(path);
    ZERO_CHECK(again.settings().brightness == 70);
    std::remove(path.c_str());
}
