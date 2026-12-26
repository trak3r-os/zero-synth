// ZERO-OS — tests for the way from a screen to the glass: a simulated SSD1306
// decodes the I2C stream, so "what the controller shows" can be compared with
// "what was drawn", and the bytes of every frame can be counted.
#include "audio/scope_tap.h"
#include "core/engine_registry.h"
#include "test_framework.h"
#include "ui/gfx.h"
#include "ui/panel_view.h"
#include "ui/panel_worker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace zero;
using namespace zero::ui;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

namespace {

// The part of the SSD1306 the driver relies on: horizontal addressing with
// column and page windows, contrast, power and orientation commands.
class FakeController {
public:
    bool write(const std::uint8_t* p, std::size_t n) {
        ++writes;
        if (fail) return false;
        if (n < 1) return false;
        if (p[0] == 0x40) {
            for (std::size_t i = 1; i < n; ++i) data(p[i]);
            return true;
        }
        if (p[0] != 0x00) return false;
        for (std::size_t i = 1; i < n; ++i) command(p[i]);
        return true;
    }
    Ssd1306Display::Transport transport() {
        return [this](const std::uint8_t* p, std::size_t n) { return write(p, n); };
    }
    // What a real one forgets when its supply drops out for a moment.
    void powerCycle() {
        for (std::size_t i = 0; i < ram.size(); ++i) ram[i] = static_cast<std::uint8_t>(i * 37);
        on = horizontal = pumping = false;
        c0_ = p0_ = x_ = page_ = 0;
        c1_ = 127;
        p1_ = 7;
        want_ = 0;
    }
    bool showing() const { return on && horizontal && pumping; }
    std::array<std::uint8_t, 1024> ram{};
    bool on = false, horizontal = false, pumping = false;
    unsigned writes = 0;
    bool fail = false;
    std::uint8_t contrast = 0;

private:
    static int operands(std::uint8_t c) {
        switch (c) {
        case 0x21: case 0x22: return 2;
        case 0x20: case 0x81: case 0xA8: case 0xD3: case 0xD5: case 0xD9: case 0xDA: case 0xDB: case 0x8D: return 1;
        default: return 0;
        }
    }
    void command(std::uint8_t c) {
        if (want_ == 0) {
            op_ = c;
            have_ = 0;
            want_ = operands(c);
            if (c == 0xAF || c == 0xAE) on = c == 0xAF;
            return;
        }
        arg_[have_++] = c;
        if (--want_ > 0) return;
        if (op_ == 0x21) { c0_ = x_ = arg_[0]; c1_ = arg_[1]; }
        else if (op_ == 0x22) { p0_ = page_ = arg_[0]; p1_ = arg_[1]; }
        else if (op_ == 0x81) contrast = arg_[0];
        else if (op_ == 0x20) horizontal = arg_[0] == 0;
        else if (op_ == 0x8D) pumping = (arg_[0] & 0x04) != 0;
    }
    void data(std::uint8_t v) {
        if (!horizontal) return; // the driver's windows mean nothing in page mode
        ram[page_ * 128u + x_] = v;
        if (++x_ > c1_) { x_ = c0_; if (++page_ > p1_) page_ = p0_; }
    }
    std::uint8_t op_ = 0, arg_[2] = {};
    int want_ = 0, have_ = 0;
    unsigned c0_ = 0, c1_ = 127, p0_ = 0, p1_ = 7, x_ = 0, page_ = 0;
};

bool same(const FakeController& c, const Ssd1306Display& d) { return std::memcmp(c.ram.data(), d.frame(), 1024) == 0; }

class QueuedInput final : public PanelInputSource {
public:
    void push(PanelAction a) { actions.push_back(a); }
    bool pollAction(PanelAction& out) override {
        if (actions.empty()) return false;
        out = actions.front();
        actions.erase(actions.begin());
        return true;
    }
    std::vector<PanelAction> actions;
};

// An audio side that plays the panel's engine (a held chord), or nothing.
class FakeLive final : public PanelLiveSource {
public:
    void service() override { ++services; }
    std::uint32_t midiEvents() override { return midi; }
    float takePeak() override { return playing ? 0.5f : 0.0f; }
    void setScopeActive(bool on) override { active = on; }
    bool readScope(float* left, float* right, unsigned n) override {
        if (!playing || !active || !engine) return false;
        if (reads++ == 0) for (int note : {45, 57, 64}) engine->noteOn(note, 0.9f);
        // The 60 ms between two frames, after a run-up that fills the window once.
        tap_.enable(true);
        for (unsigned b = 0; b < (reads == 1 ? 20u : 10u); ++b) {
            std::array<float, 256> l{}, r{};
            engine->process(l.data(), r.data(), 256);
            for (unsigned i = 0; i < 256; ++i) {
                pcm_[2 * i] = static_cast<std::int16_t>(std::clamp(l[i], -1.0f, 1.0f) * 32767.0f);
                pcm_[2 * i + 1] = static_cast<std::int16_t>(std::clamp(r[i], -1.0f, 1.0f) * 32767.0f);
            }
            tap_.push(pcm_.data(), 256, 0.5f);
        }
        return tap_.read(left, right, n);
    }
    void resetCounters() override { ++resets; }
    bool playing = false, active = false;
    std::uint32_t midi = 0;
    unsigned services = 0, reads = 0, resets = 0;
    SynthEngine* engine = nullptr;

private:
    ScopeTap tap_;
    std::array<std::int16_t, 512> pcm_{};
};

struct Bench {
    explicit Bench(const std::string& engine = "chorus_poly")
        : model((EngineRegistry::instance().registerBuiltinEngines(), EngineRegistry::instance()), ZERO_PRESETS_DIR),
          worker(model, input, display) {
        model.selectEngine(engine);
        live.engine = model.engine();
        display.openTransport(controller.transport());
        worker.setClock([this] { return now; });
        worker.setLiveSource(&live);
    }
    void run(unsigned ms) {
        for (unsigned t = 0; t < ms; t += PanelWorker::kLoopMs) { now += PanelWorker::kLoopMs; worker.step(); }
    }
    std::uint64_t now = 1000;
    FakeController controller;
    Ssd1306Display display;
    QueuedInput input;
    FakeLive live;
    PanelModel model;
    PanelWorker worker;
};

} // namespace

ZERO_TEST(PanelDisplay, FlushSendsOnlyWhatChangedAndTheGlassMatches) {
    FakeController c;
    c.ram.fill(0xA5); // power-up RAM is random
    Ssd1306Display d;
    ZERO_CHECK(d.openTransport(c.transport()));
    std::uint64_t mark = d.bytesSent();
    ZERO_CHECK(d.flush());
    ZERO_CHECK(same(c, d));
    ZERO_CHECK(d.bytesSent() - mark == 8u * (8 + 130)); // whole frame: 8 pages, window + data
    mark = d.bytesSent();
    ZERO_CHECK(d.flush());
    ZERO_CHECK(d.bytesSent() == mark);                  // unchanged: silence on the bus
    d.setPixel(5, 5);
    ZERO_CHECK(d.flush() && same(c, d));
    ZERO_CHECK(d.bytesSent() - mark == 8 + 3);          // one column
    // Two runs far apart are two writes, close together they are one.
    mark = d.bytesSent();
    d.setPixel(10, 20);
    d.setPixel(100, 20);
    ZERO_CHECK(d.flush() && same(c, d));
    ZERO_CHECK(d.bytesSent() - mark == 2 * (8 + 3));
    mark = d.bytesSent();
    d.setPixel(20, 40);
    d.setPixel(26, 40);
    ZERO_CHECK(d.flush() && same(c, d));
    ZERO_CHECK(d.bytesSent() - mark == 8 + 2 + 7);
    // Random pictures: the simulated glass always equals the framebuffer.
    unsigned seed = 12345;
    for (int frame = 0; frame < 200; ++frame) {
        for (int k = 0; k < 12; ++k) {
            seed = seed * 1664525u + 1013904223u;
            d.fillRect(static_cast<int>(seed >> 25), static_cast<int>((seed >> 16) & 63), static_cast<int>((seed >> 8) & 15),
                       static_cast<int>(seed & 7), (seed >> 5) & 1);
        }
        ZERO_CHECK(d.flush() && same(c, d));
    }
}

ZERO_TEST(PanelDisplay, ABusErrorIsHealedByAFullFrame) {
    FakeController c;
    Ssd1306Display d;
    ZERO_CHECK(d.openTransport(c.transport()));
    d.fillRect(0, 0, 64, 64);
    ZERO_CHECK(d.flush());
    d.fillRect(64, 0, 64, 32);
    c.fail = true;
    ZERO_CHECK(!d.flush());
    c.fail = false;
    c.powerCycle(); // the display lost its supply together with the wire
    d.setContrast(0x40);
    ZERO_CHECK(!c.showing());
    ZERO_CHECK(d.flush() && same(c, d));
    ZERO_CHECK(c.showing() && c.contrast == 0x40);
    // A command that fails has the same consequence: nothing is known any more.
    c.fail = true;
    d.setContrast(0x50);
    c.fail = false;
    c.powerCycle();
    ZERO_CHECK(d.flush() && same(c, d) && c.showing() && c.contrast == 0x50);
    // A glitch nobody noticed heals page by page.
    c.ram[300] ^= 0xFF;
    ZERO_CHECK(d.flush() && !same(c, d));
    for (unsigned page = 0; page < 8; ++page) { d.refreshPage(page); ZERO_CHECK(d.flush()); }
    ZERO_CHECK(same(c, d));
    // Turning the picture needs all of the RAM again.
    const std::uint64_t mark = d.bytesSent();
    d.setFlip(true);
    ZERO_CHECK(d.flush());
    ZERO_CHECK(d.bytesSent() - mark > 1024);
}

ZERO_TEST(PanelDisplay, SilentHomeCostsNothing) {
    Bench b;
    b.model.setTelemetry(scriptedTelemetry(1));
    b.run(500);
    const unsigned frames = b.worker.framesDrawn();
    ZERO_CHECK(same(b.controller, b.display));
    const std::uint64_t mark = b.display.bytesSent();
    b.run(10000);
    ZERO_CHECK(b.worker.framesDrawn() == frames);                   // no redraw at all
    const std::uint64_t sent = b.display.bytesSent() - mark;
    ZERO_CHECK(sent <= 5u * (8 + 130));                             // only the slow self-healing rewrite
    ZERO_CHECK(b.live.services > 400);                              // while the loop keeps running
}

static void playHomeAndCount(const char* engine) {
    Bench b(engine);
    b.model.setTelemetry(scriptedTelemetry(2));
    b.live.playing = true;
    b.run(1000);
    ZERO_CHECK(b.live.active);
    ZERO_CHECK(b.model.scope().live);
    const unsigned frames = b.worker.framesDrawn();
    const std::uint64_t mark = b.display.bytesSent();
    b.run(10000);
    const unsigned drawn = b.worker.framesDrawn() - frames;
    const double perFrame = static_cast<double>(b.display.bytesSent() - mark) / drawn;
    std::printf("  Home, %s playing: %.1f frames/s, %.0f bytes per frame (whole frame: 1104)\n", engine, drawn / 10.0,
                perFrame);
    ZERO_CHECK(drawn >= 130 && drawn <= 170);                       // about 16 per second
    ZERO_CHECK(perFrame < 520.0);                                   // the scope's pages, not the screen
    ZERO_CHECK(same(b.controller, b.display));
    // Sound stops: the picture settles, then the bus goes quiet.
    b.live.playing = false;
    b.run(4000);
    ZERO_CHECK(!b.model.scope().live);
    ZERO_CHECK(b.model.outputHold() == 0.0f);
    const unsigned rest = b.worker.framesDrawn();
    b.run(3000);
    ZERO_CHECK(b.worker.framesDrawn() == rest);
    // Any other screen switches the tap off.
    b.input.push(PanelAction::Select);
    b.run(100);
    ZERO_CHECK(b.model.screen() == PanelScreen::Engine);
    ZERO_CHECK(!b.live.active);
}

ZERO_TEST(PanelDisplay, PlayingHomeStaysUnderTheFrameAndByteBudget) {
    for (const char* engine : {"chorus_poly", "ladder_mono", "layered_pcm"}) playHomeAndCount(engine);
}

ZERO_TEST(PanelDisplay, EveryScopeViewStaysUnderTheByteBudget) {
    for (ScopeMode mode : {ScopeMode::Line, ScopeMode::Fill, ScopeMode::Mirror, ScopeMode::Spectrum, ScopeMode::XY}) {
        Bench b("chorus_poly");
        PanelSettings s = b.model.settings();
        s.scope = mode;
        b.model.setSettings(s);
        b.model.setTelemetry(scriptedTelemetry(2));
        b.live.playing = true;
        b.run(4000);
        const unsigned frames = b.worker.framesDrawn();
        const std::uint64_t mark = b.display.bytesSent();
        b.run(10000);
        const unsigned drawn = b.worker.framesDrawn() - frames;
        const double perSecond = static_cast<double>(b.display.bytesSent() - mark) / 10.0;
        // 400 kHz carry about 44000 bytes a second, nine clocks each.
        std::printf("  %-8s %.1f frames/s, %5.0f bytes/s, %.0f %% of a 400 kHz bus\n", scopeModeName(mode), drawn / 10.0,
                    perSecond, perSecond / 444.0);
        ZERO_CHECK(b.model.scope().live && drawn >= 130 && drawn <= 170);
        ZERO_CHECK(perSecond < 8500.0);
        ZERO_CHECK(same(b.controller, b.display));
    }
}

ZERO_TEST(PanelDisplay, MovementsAreShortCappedAndEndInSilence) {
    Bench b;
    b.model.setTelemetry(scriptedTelemetry(1));
    b.run(2000);
    auto cost = [&](const char* what, PanelAction a, unsigned maxFrames, unsigned maxBytes) {
        const unsigned frames = b.worker.framesDrawn();
        const std::uint64_t mark = b.display.bytesSent();
        b.input.push(a);
        b.run(600);
        const unsigned drawn = b.worker.framesDrawn() - frames;
        const unsigned sent = static_cast<unsigned>(b.display.bytesSent() - mark);
        std::printf("  %-22s %2u frames, %5u bytes\n", what, drawn, sent);
        ZERO_CHECK(drawn >= 1 && drawn <= maxFrames && sent <= maxBytes);
        const unsigned rest = b.worker.framesDrawn();
        b.run(400);
        ZERO_CHECK(b.worker.framesDrawn() == rest); // over is over
        ZERO_CHECK(same(b.controller, b.display));
    };
    cost("one menu step", PanelAction::Next, 6, 1800);
    b.input.push(PanelAction::Prev);
    b.run(500);
    cost("open the engines", PanelAction::Select, 8, 8000);
    cost("next engine", PanelAction::Next, 8, 6000);
    cost("back home", PanelAction::Back, 8, 8000);
}

ZERO_TEST(PanelDisplay, ASlowBusSwitchesTheMovingPagesOff) {
    // 100 kHz, the board's default without the config.txt line: a whole frame takes a tenth of a second.
    Bench b;
    b.model.setTelemetry(scriptedTelemetry(1));
    double owed = 0.0;
    std::uint64_t before = 0;
    b.worker.setClock([&] { // the bus eats time while bytes go out
        owed += static_cast<double>(b.display.bytesSent() - before) * 9.0 / 100.0;
        before = b.display.bytesSent();
        b.now += static_cast<std::uint64_t>(owed);
        owed -= std::floor(owed);
        return b.now;
    });
    auto frames = [&](PanelAction a) {
        const unsigned mark = b.worker.framesDrawn();
        b.input.push(a);
        for (int i = 0; i < 40; ++i) { b.now += PanelWorker::kLoopMs; b.worker.step(); }
        return b.worker.framesDrawn() - mark;
    };
    for (int i = 0; i < 4; ++i) { frames(PanelAction::Select); frames(PanelAction::Back); } // it finds out by itself
    ZERO_CHECK(frames(PanelAction::Select) <= 2);
    ZERO_CHECK(frames(PanelAction::Back) <= 2);
    ZERO_CHECK(same(b.controller, b.display));
    ZERO_CHECK(b.model.screen() == PanelScreen::Home);
}

ZERO_TEST(PanelDisplay, RollingKeepsTheKnobAlive) {
    Bench b;
    b.model.setTelemetry(scriptedTelemetry(2));
    b.run(100);
    while (b.model.menuIndex() != static_cast<int>(HomeItem::Random)) { b.input.push(PanelAction::Next); b.run(20); }
    b.input.push(PanelAction::Select);
    b.run(1500);
    ZERO_CHECK(b.model.screen() == PanelScreen::Random && !b.model.working());
    // How long a roll takes is a matter of luck; a fast machine often needs a single slice. Take one that lasts.
    bool caught = false;
    for (int attempt = 0; attempt < 60 && !caught; ++attempt) {
        while (b.model.randomChoice(b.model.cursor()) != RandomChoice::New) { b.input.push(PanelAction::Prev); b.run(20); }
        b.input.push(PanelAction::Select);
        b.run(20);
        caught = b.model.rolling();
        // The next detent is taken by the very next round, in the middle of the work.
        const int cursor = b.model.cursor();
        b.input.push(PanelAction::Next);
        b.run(20);
        ZERO_CHECK(b.model.cursor() == cursor + 1);
        for (int i = 0; i < 4000 && b.model.rolling(); ++i) b.run(20);
        ZERO_CHECK(!b.model.rolling() && b.model.rolled());
    }
    ZERO_CHECK(caught);
    b.run(1500);
    const unsigned rest = b.worker.framesDrawn();
    b.run(2000);
    ZERO_CHECK(b.worker.framesDrawn() == rest); // the die lies still
}

ZERO_TEST(PanelDisplay, DimmedAnimatesSlowerAndSleepRests) {
    Bench b;
    PanelSettings s = b.model.settings();
    s.dimAfterMin = 1;
    s.sleepAfterMin = 5;
    b.model.setSettings(s);
    b.live.playing = true;
    b.run(61000);
    ZERO_CHECK(b.model.screenState() == ScreenState::Dimmed);
    // Dimmed: the screensaver, ten frames a second at most...
    ZERO_CHECK(b.model.saverActive());
    unsigned frames = b.worker.framesDrawn();
    b.run(10000);
    ZERO_CHECK(b.worker.framesDrawn() - frames >= 60 && b.worker.framesDrawn() - frames <= 105);
    // ...or, with the screensaver switched off, the current screen at 5-6.
    s.saver = SaverMode::Off;
    b.model.setSettings(s);
    b.run(200);
    ZERO_CHECK(!b.model.saverActive() && b.model.screenState() == ScreenState::Dimmed);
    frames = b.worker.framesDrawn();
    b.run(10000);
    ZERO_CHECK(b.worker.framesDrawn() - frames <= 60);
    b.now += 5 * 60000;
    b.run(100);
    ZERO_CHECK(b.model.screenState() == ScreenState::Sleep);
    ZERO_CHECK(b.controller.contrast == 0);
    ZERO_CHECK(!b.live.active);                                     // no scope work for the audio thread
    b.run(1000);
    frames = b.worker.framesDrawn();
    b.run(120000);
    const unsigned moves = b.worker.framesDrawn() - frames;
    ZERO_CHECK(moves >= 3 && moves <= 5);                           // the name changes place every 30 s
    unsigned lit = 0;
    for (unsigned i = 0; i < 1024; ++i) lit += static_cast<unsigned>(__builtin_popcount(b.display.frame()[i]));
    ZERO_CHECK(lit > 0 && lit < 400);                               // hardly any light
    b.input.push(PanelAction::Next);
    b.run(100);
    ZERO_CHECK(b.model.screenState() == ScreenState::Awake && b.live.active);
}

ZERO_TEST(PanelDisplay, MidiLampLightsAndGoesOutByItself) {
    Bench b;
    b.run(200);
    ZERO_CHECK(!b.model.midiActivity());
    ++b.live.midi;
    b.run(40);
    ZERO_CHECK(b.model.midiActivity());
    b.run(300);
    ZERO_CHECK(!b.model.midiActivity());
}

ZERO_TEST(PanelDisplay, ResetCountersReachesTheAudioOwner) {
    Bench b;
    b.model.setTelemetry(scriptedTelemetry(5));
    for (int i = 0; i < static_cast<int>(HomeItem::Performance); ++i) b.input.push(PanelAction::Next);
    for (int i = 0; i < 3; ++i) b.input.push(PanelAction::Select); // open, details, arm
    b.run(100);
    ZERO_CHECK(b.model.resetConfirming() && b.live.resets == 0);
    b.input.push(PanelAction::Select);
    b.run(100);
    ZERO_CHECK(b.live.resets == 1);
}

ZERO_TEST(PanelDisplay, ABrokenDisplayDoesNotStallTheLoop) {
    Bench b;
    b.run(200);
    b.controller.fail = true;
    b.input.push(PanelAction::Next);
    const unsigned writes = b.controller.writes;
    b.run(5000);
    ZERO_CHECK(b.controller.writes - writes <= 12);                 // one attempt every half second
    b.controller.powerCycle();
    b.controller.fail = false;
    b.run(1000);
    ZERO_CHECK(same(b.controller, b.display) && b.controller.showing()); // and it comes back
    // Unplugged and plugged in again while the screen is still and nobody
    // touches the knob: noticed by the slow refresh, healed without help.
    b.controller.fail = true;
    b.run(5000);
    b.controller.powerCycle();
    b.controller.fail = false;
    b.run(3000);
    ZERO_CHECK(same(b.controller, b.display) && b.controller.showing());
}

ZERO_TEST(PanelDisplay, SplashAnimatesThenGivesWayToHome) {
    Bench b;
    b.model.startSplash("version 1", 1300);
    b.run(200);
    ZERO_CHECK(b.model.splashActive());
    const unsigned frames = b.worker.framesDrawn();
    b.run(900);
    ZERO_CHECK(b.worker.framesDrawn() - frames >= 12);
    b.run(400);
    ZERO_CHECK(!b.model.splashActive());
    // The first touch skips it and does nothing else.
    b.model.startSplash("version 1", 1300);
    b.input.push(PanelAction::Next);
    b.run(40);
    ZERO_CHECK(!b.model.splashActive() && b.model.menuIndex() == 0);
}
