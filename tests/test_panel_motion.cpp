// ZERO-OS — tests for everything on the panel that moves: animations end and
// end on the right picture, they never hold an input back, the screensaver
// keeps every pixel busy, and a frame allocates nothing.
#include "core/engine_registry.h"
#include "panel_fixture.h"
#include "test_framework.h"
#include "ui/panel_view.h"
#include "ui/param_pages.h"
#include "ui/scope_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

using namespace zero;
using namespace zero::ui;
using zero::test::openMenu;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

// Counts the allocations of the calling thread, in the whole test program. Not
// under AddressSanitizer, which needs its own operator new to check the others.
#if defined(__SANITIZE_ADDRESS__)
#define ZERO_COUNTS_ALLOCATIONS 0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define ZERO_COUNTS_ALLOCATIONS 0
#endif
#endif
#ifndef ZERO_COUNTS_ALLOCATIONS
#define ZERO_COUNTS_ALLOCATIONS 1
#endif

namespace { thread_local unsigned long allocations = 0; }
#if ZERO_COUNTS_ALLOCATIONS
// noinline: once inlined, the pairs look mismatched to GCC's -Wmismatched-new-delete.
__attribute__((noinline)) void* operator new(std::size_t n) {
    ++allocations;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
__attribute__((noinline)) void operator delete(void* p) noexcept { std::free(p); }
__attribute__((noinline)) void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#endif

namespace {

using Frame = std::array<std::uint8_t, 1024>;
Frame frameOf(const Ssd1306Display& d) {
    Frame f;
    std::memcpy(f.data(), d.frame(), f.size());
    return f;
}
unsigned litIn(const Frame& f) {
    unsigned n = 0;
    for (std::uint8_t b : f) n += static_cast<unsigned>(__builtin_popcount(b));
    return n;
}

// A panel with its view, drawn whenever the view asks for it, 40 ms a frame.
struct Stage {
    explicit Stage(const std::string& engine = "chorus_poly")
        : m((EngineRegistry::instance().registerBuiltinEngines(), EngineRegistry::instance()), ZERO_PRESETS_DIR) {
        m.selectEngine(engine);
        m.setTelemetry(scriptedTelemetry(2));
        m.tick(now);
        settle();
        now += 2000;
        m.tick(now);
        settle();
    }
    PanelView::Motion frame(unsigned ms = 40) {
        m.tick(now += ms);
        while (!m.presetsReady()) m.work(100.0f);
        return view.draw(m, d);
    }
    unsigned settle() { // milliseconds until nothing moves any more
        unsigned ms = 0;
        while (frame() == PanelView::Motion::Smooth && ms < 5000) ms += 40;
        return ms;
    }
    Frame still() const { // the same moment without animations
        Ssd1306Display s;
        drawPanel(m, s);
        return frameOf(s);
    }
    std::uint64_t now = 1000;
    PanelModel m;
    PanelView view;
    Ssd1306Display d;
};

std::vector<std::string> stringsOf(Stage& s, unsigned ms) {
    std::vector<std::string> text;
    const gfx::TextProbe probe = [&](const gfx::TextMark& t) { text.emplace_back(t.text); };
    gfx::setTextProbe(&probe);
    s.frame(ms);
    gfx::setTextProbe(nullptr);
    return text;
}

} // namespace

ZERO_TEST(PanelMotion, EveryMoveEndsSoonOnTheSettledPicture) {
    Stage s;
    unsigned longest = 0, moves = 0;
    auto check = [&](const char* what) {
        const PanelView::Motion first = s.frame(20);
        if (first == PanelView::Motion::Smooth) ++moves;
        const unsigned ms = s.settle();
        longest = std::max(longest, ms);
        if (ms > 600 || frameOf(s.d) != s.still()) {
            std::printf("  %s: %u ms, %s\n", what, ms, frameOf(s.d) == s.still() ? "arrived" : "wrong picture at the end");
            ZERO_CHECK(false);
        }
    };
    for (int item = 0; item < kHomeItemCount; ++item) {
        while (s.m.menuIndex() != item) { s.now += 300; s.m.handleAction(PanelAction::Next); check("home menu"); }
        s.now += 300;
        s.m.handleAction(PanelAction::Select);
        check(homeItemName(item));
        for (int k = 0; k < 6; ++k) {
            s.now += 300;
            s.m.handleAction(k < 4 ? PanelAction::Next : PanelAction::Prev);
            check("a turn");
        }
        if (s.m.screen() == PanelScreen::Sound || s.m.screen() == PanelScreen::Macros || s.m.screen() == PanelScreen::Settings)
            for (PanelAction a : {PanelAction::Select, PanelAction::Next, PanelAction::Next, PanelAction::Back}) {
                s.now += 400;
                s.m.handleAction(a);
                check("an edit");
            }
        while (s.m.screen() != PanelScreen::Home) { s.now += 300; s.m.handleAction(PanelAction::Back); check("the way back"); }
    }
    std::printf("  %u animated moves, the longest took %u ms\n", moves, longest);
    ZERO_CHECK(moves > 30);
}

ZERO_TEST(PanelMotion, TheNewestInputIsOnScreenInTheNextFrame) {
    Stage s;
    openMenu(s.m, HomeItem::Sound);
    s.settle();
    // Turning page after page while the slides run: each frame's texts are those of the newest page.
    for (int i = 0; i < 9; ++i) {
        s.m.handleAction(PanelAction::Next);
        const auto text = stringsOf(s, 25);
        const std::string& title = s.m.pages()[static_cast<std::size_t>(s.m.soundPage())].title;
        ZERO_CHECK(std::find(text.begin(), text.end(), title) != text.end());
    }
    s.settle();
    ZERO_CHECK(frameOf(s.d) == s.still());
    // A value on its way: the number is the real one at once, only the drawing follows.
    while (s.m.soundPage() != 0) s.m.handleAction(PanelAction::Next);
    s.m.handleAction(PanelAction::Select);
    s.settle();
    s.m.tick(s.now += 1000); // a push right after the first one would roll the page
    auto selected = [&] {
        return s.m.pages()[static_cast<std::size_t>(s.m.soundPage())].slots[static_cast<std::size_t>(s.m.soundSlot())].index;
    };
    while (s.m.descriptors()[selected()].type != ParameterType::Continuous) s.m.handleAction(PanelAction::Next);
    s.m.handleAction(PanelAction::Select);
    s.settle();
    ZERO_CHECK(s.m.editing());
    const unsigned index = selected();
    for (int i = 0; i < 12; ++i) {
        s.m.tick(s.now += 10);
        s.m.handleAction(s.m.editValue() > 0.5f ? PanelAction::Prev : PanelAction::Next);
        const std::string number = formatValue(s.m.descriptors()[index], s.m.editValue()).number;
        const auto text = stringsOf(s, 10);
        const bool shown = std::find(text.begin(), text.end(), number) != text.end();
        if (!shown) for (const std::string& t : text) std::printf("  '%s' instead of '%s'\n", t.c_str(), number.c_str());
        ZERO_CHECK(shown);
    }
}

ZERO_TEST(PanelMotion, WithoutTransitionsEveryFrameIsTheSettledOne) {
    Stage s;
    s.view.setTransitions(false); // what the worker does on a slow bus
    for (PanelAction a : {PanelAction::Next, PanelAction::Select, PanelAction::Next, PanelAction::Next, PanelAction::Back,
                          PanelAction::Next, PanelAction::Next, PanelAction::Select, PanelAction::Next, PanelAction::Select}) {
        s.m.handleAction(a);
        ZERO_CHECK(s.frame(20) != PanelView::Motion::Smooth);
        ZERO_CHECK(frameOf(s.d) == s.still());
    }
}

ZERO_TEST(PanelMotion, TheEngineCardIsShortAndAnyInputEndsIt) {
    Stage s;
    openMenu(s.m, HomeItem::Engine);
    s.settle();
    s.m.handleAction(PanelAction::Next);
    s.settle();
    s.m.tick(s.now += 500);
    const std::string wanted = s.m.engineCards()[static_cast<std::size_t>(s.m.cursor())].id;
    s.m.handleAction(PanelAction::Select);
    s.frame(20);
    ZERO_CHECK(s.m.engineCardActive() && s.m.engineCardId() == wanted);
    s.frame(200);
    ZERO_CHECK(s.m.engineCardActive());
    const unsigned rest = s.settle();
    ZERO_CHECK(rest <= PanelModel::kCardMs);
    ZERO_CHECK(!s.m.engineCardActive() && s.m.screen() == PanelScreen::Home && s.m.currentEngineId() == wanted);
    ZERO_CHECK(frameOf(s.d) == s.still());
    // Again, and this time nobody wants to wait: the turn counts and the card is gone.
    s.m.selectEngine("fm6");
    openMenu(s.m, HomeItem::Engine);
    s.settle();
    s.m.handleAction(PanelAction::Next);
    s.settle();
    s.m.handleAction(PanelAction::Select);
    s.frame(60);
    ZERO_CHECK(s.m.engineCardActive());
    const int menu = s.m.menuIndex();
    s.m.handleAction(PanelAction::Next);
    ZERO_CHECK(!s.m.engineCardActive() && s.m.menuIndex() == (menu + 1) % kHomeItemCount);
}

ZERO_TEST(PanelMotion, TheScreensaverNeverStandsStillNotEvenInSilence) {
    for (SaverMode mode : {SaverMode::Terrain, SaverMode::Stars}) {
        Stage s;
        PanelSettings set = s.m.settings();
        set.saver = mode;
        s.m.setSettings(set);
        s.m.setScreenState(ScreenState::Dimmed);
        ZERO_CHECK(s.m.saverActive());
        std::vector<unsigned> on(128 * 64, 0);
        Frame last{};
        unsigned same = 0, most = 0;
        constexpr unsigned kFrames = 3000; // five minutes
        for (unsigned i = 0; i < kFrames; ++i) {
            ZERO_CHECK(s.frame(100) == PanelView::Motion::Live);
            const Frame f = frameOf(s.d);
            same += f == last ? 1u : 0u;
            last = f;
            most = std::max(most, litIn(f));
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 128; ++x) on[static_cast<std::size_t>(y * 128 + x)] += s.d.pixel(x, y);
        }
        const unsigned busiest = *std::max_element(on.begin(), on.end());
        std::printf("  %s: at most %u pixels lit, the busiest one %u %% of the time\n", saverModeName(mode), most,
                    busiest * 100 / kFrames);
        ZERO_CHECK(same < kFrames / 20);
        ZERO_CHECK(busiest < kFrames * 6 / 10); // no pixel burns in
        ZERO_CHECK(most < 128 * 64 / 4);
        // The first touch brings the screen back.
        s.m.setScreenState(ScreenState::Awake);
        s.settle();
        ZERO_CHECK(frameOf(s.d) == s.still());
    }
    // PERFORMANCE is there to be watched.
    Stage s;
    openMenu(s.m, HomeItem::Performance);
    s.m.setScreenState(ScreenState::Dimmed);
    ZERO_CHECK(!s.m.saverActive());
}

ZERO_TEST(PanelMotion, AFrameAllocatesNothing) {
    Stage s;
    std::array<float, ScopeView::kSamples> l{}, r{};
    for (unsigned i = 0; i < l.size(); ++i) {
        l[i] = 0.4f * std::sin(static_cast<float>(i) * 0.1f);
        r[i] = 0.4f * std::sin(static_cast<float>(i) * 0.1f + 0.8f);
    }
    ScopeView scope;
    unsigned long before = allocations;
    ::operator delete(::operator new(1)); // a new-expression could be optimised away
    ZERO_CHECK(allocations == before + ZERO_COUNTS_ALLOCATIONS); // the counter counts
    const ScopeMode modes[] = {ScopeMode::Line, ScopeMode::Fill, ScopeMode::Mirror, ScopeMode::Spectrum, ScopeMode::XY};
    auto frames = [&](const char* what, int n = 12) {
        s.frame(20); // the first frame of a screen may still settle strings
        const unsigned long mark = allocations;
        for (int i = 0; i < n; ++i) {
            s.m.setScope(scope.update(modes[i % kScopeModeCount], l.data(), r.data(), 60.0f));
            s.m.feedOutput(0.4f);
            s.m.tick(s.now += 40);
            s.view.draw(s.m, s.d);
        }
        if (allocations != mark) std::printf("  %s: %lu allocations in %d frames\n", what, allocations - mark, n);
        ZERO_CHECK(allocations == mark);
    };
    frames("home");
    for (int item = 0; item < kHomeItemCount; ++item) {
        openMenu(s.m, static_cast<HomeItem>(item));
        frames(homeItemName(item));
        s.m.handleAction(PanelAction::Next);
        frames("after a turn");
        if (item == static_cast<int>(HomeItem::Sound))
            for (std::size_t p = 0; p < s.m.pages().size(); ++p) { s.m.handleAction(PanelAction::Next); frames("a sound page", 4); }
    }
    s.m.handleAction(PanelAction::Back);
    s.m.selectEngine("fm6");
    frames("engine card", 20);
    openMenu(s.m, HomeItem::Sound);
    frames("algorithm");
    s.m.setScreenState(ScreenState::Dimmed);
    frames("screensaver", 60);
}

ZERO_TEST(PanelMotion, EveryScopeViewShowsTheSoundAndRestsInSilence) {
    std::array<float, ScopeView::kSamples> l{}, r{}, quiet{};
    for (unsigned i = 0; i < l.size(); ++i) {
        const float t = static_cast<float>(i) / 11025.0f;
        l[i] = 0.3f * std::sin(6.2831853f * 440.0f * t);
        r[i] = 0.3f * std::sin(6.2831853f * 440.0f * t);
    }
    for (ScopeMode mode : {ScopeMode::Line, ScopeMode::Fill, ScopeMode::Mirror, ScopeMode::Spectrum, ScopeMode::XY}) {
        ScopeView v;
        for (int i = 0; i < 80; ++i) v.update(mode, l.data(), r.data(), 60.0f);
        const ScopeTrace& t = v.trace();
        ZERO_CHECK(t.live);
        if (mode == ScopeMode::Line || mode == ScopeMode::Fill)
            ZERO_CHECK(*std::max_element(t.y.begin(), t.y.end()) > 85 && *std::min_element(t.y.begin(), t.y.end()) < -85);
        if (mode == ScopeMode::Mirror) ZERO_CHECK(*std::min_element(t.level.begin(), t.level.end()) > 80);
        if (mode == ScopeMode::Spectrum) { // one tone, one peak, in the right place: 43 Hz * 2^(7 b / 31)
            const auto top = std::max_element(t.band.begin(), t.band.end());
            const float hz = 43.0f * std::exp2(7.0f * (static_cast<float>(top - t.band.begin()) + 0.5f) / static_cast<float>(ScopeTrace::kBands));
            ZERO_CHECK(hz > 380.0f && hz < 510.0f);
            ZERO_CHECK(*top > 70);
            ZERO_CHECK(t.band[2] < 30 && t.band[28] < 30);
            // The caps stay up for a moment when the sound stops being that loud.
            const std::uint8_t high = *top;
            const std::size_t at = static_cast<std::size_t>(top - t.band.begin());
            auto half = l;
            for (float& s : half) s *= 0.05f;
            v.update(mode, half.data(), half.data(), 200.0f);
            ZERO_CHECK(v.trace().hold[at] >= high && v.trace().band[at] < high);
        }
        if (mode == ScopeMode::XY) // a mono sine opens up to an ellipse that fills the figure
            ZERO_CHECK(*std::max_element(t.x.begin(), t.x.end()) > 90 && *std::max_element(t.y.begin(), t.y.end()) > 90 &&
                       std::abs(static_cast<int>(*std::min_element(t.x.begin(), t.x.end()))) > 90);
        // A waveform rests at once; the history rolls out and the bars fall, so
        // that a drum pattern does not blink between its hits. Then all is still.
        const bool runsOut = mode == ScopeMode::Mirror || mode == ScopeMode::Spectrum;
        ZERO_CHECK(v.update(mode, quiet.data(), quiet.data(), 60.0f).live == runsOut);
        if (mode == ScopeMode::Mirror) {
            for (int i = 0; i < 4; ++i) v.update(mode, quiet.data(), quiet.data(), 60.0f);
            ZERO_CHECK(v.trace().level.front() > 80 && v.trace().level.back() == 0);
        }
        int frames = 0;
        while (v.trace().live && frames < 100) { v.update(mode, quiet.data(), quiet.data(), 60.0f); ++frames; }
        ZERO_CHECK(!v.trace().live && frames <= 45); // 2.7 s
        // Out of phase there is no mono sum, but there is still a figure.
        for (unsigned i = 0; i < r.size(); ++i) r[i] = -l[i];
        ZERO_CHECK(v.update(mode, l.data(), r.data(), 60.0f).live == (mode == ScopeMode::XY));
        r = l;
    }
}
