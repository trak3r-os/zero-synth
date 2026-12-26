// ZERO-OS — what the OLED panel costs: CPU time per frame of every kind of
// screen, bytes on the bus, and the slow jobs of the panel thread (reading the
// preset list, building the scratch engine of the randomizer, rolling).
//
// Measures thread CPU time, so other load on the machine hardly matters, and
// flushes into a transport that only counts: the time on the real I2C bus is
// estimated from the bytes. Numbers from a PC say nothing about the Pi Zero.
//
// Usage: zero-ui-bench [--engine ID] [--roll ENGINE]...
#include "core/engine_registry.h"
#include "presets/preset.h"
#include "ui/engine_catalog.h"
#include "ui/panel_model.h"
#include "ui/panel_view.h"
#include "ui/preset_list.h"
#include "ui/scope_view.h"
#include "ui/ssd1306.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vector>

using namespace zero;
using namespace zero::ui;

namespace {

double cpuMs() {
    timespec t{};
    ::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) * 1000.0 + static_cast<double>(t.tv_nsec) * 1.0e-6;
}

struct Rig {
    explicit Rig(const std::string& engine, const std::string& presets = "presets") : model(EngineRegistry::instance(), presets) {
        model.selectEngine(engine);
        model.setTelemetry(scriptedTelemetry(2));
        display.openTransport([](const std::uint8_t*, unsigned) { return true; });
        for (unsigned i = 0; i < ScopeView::kSamples; ++i) { // three detuned saws, slightly apart in stereo
            const float t = static_cast<float>(i) / 11025.0f;
            auto saw = [&](float hz, float at) { const float p = hz * t + at; return p - std::floor(p) - 0.5f; };
            left[i] = 0.3f * (saw(110.0f, 0.0f) + saw(110.7f, 0.3f) + saw(220.4f, 0.1f));
            right[i] = 0.3f * (saw(110.2f, 0.2f) + saw(110.9f, 0.5f) + saw(220.1f, 0.6f));
        }
        step(1000);
        display.flush();
    }
    void step(unsigned ms) { model.tick(now += ms); while (!model.presetsReady()) model.work(100.0f); }
    void act(PanelAction a) { model.handleAction(a); }
    void open(HomeItem item) {
        for (int i = 0; i < 4 && model.screen() != PanelScreen::Home; ++i) act(PanelAction::Back);
        while (model.menuIndex() != static_cast<int>(item)) act(PanelAction::Next);
        act(PanelAction::Select);
        for (int i = 0; i < 20; ++i) { step(40); view.draw(model, display); }
        display.flush();
    }
    // One frame as the worker makes it; returns its CPU time.
    double frame(unsigned ms, bool live) {
        const double t0 = cpuMs();
        if (live) {
            model.feedOutput(0.4f);
            model.setScope(scope.update(model.saverActive() ? ScopeMode::Line : model.settings().scope, left.data(), right.data(),
                                        static_cast<float>(ms)));
        }
        step(ms);
        view.draw(model, display);
        display.flush();
        return cpuMs() - t0;
    }
    std::uint64_t now = 1000;
    PanelModel model;
    PanelView view;
    Ssd1306Display display;
    ScopeView scope;
    std::array<float, ScopeView::kSamples> left{}, right{};
};

void report(const char* what, double total, double worst, unsigned frames, std::uint64_t bytes, double perSecond) {
    const double ms = total / frames, size = static_cast<double>(bytes) / frames;
    std::printf("%-26s %7.2f ms %7.2f ms   %4.0f fps %6.2f %%   %5.0f bytes %6.1f ms\n", what, ms, worst, perSecond,
                ms * perSecond / 10.0, size, size * 9.0 / 400.0);
}

// `frames` frames at `ms` each; `before` runs before every `every`th one, unmeasured.
template <typename Before>
void run(Rig& r, const char* what, unsigned frames, unsigned ms, bool live, unsigned every, Before before) {
    double total = 0.0, worst = 0.0;
    std::uint64_t bytes = 0;
    for (unsigned i = 0; i < frames; ++i) {
        if (every && i % every == 0) before();
        if (live && i % 3 == 0) std::rotate(r.left.begin(), r.left.begin() + 37, r.left.end()); // the sound goes on
        const std::uint64_t mark = r.display.bytesSent();
        const double t = r.frame(ms, live);
        bytes += r.display.bytesSent() - mark;
        total += t;
        worst = std::max(worst, t);
    }
    report(what, total, worst, frames, bytes, 1000.0 / ms);
}

// A full folder of presets for one engine, gone again at the end.
struct PresetDir {
    explicit PresetDir(const std::string& id) : engine(id) {
        char name[] = "/tmp/zero-ui-bench-XXXXXX";
        if (!::mkdtemp(name)) { std::perror("mkdtemp"); std::exit(1); }
        root = name;
        ::mkdir((root + "/" + engine).c_str(), 0755);
        Preset p;
        p.engineId = engine;
        for (unsigned n = 1; n <= 70; ++n) p.parameters[n] = static_cast<float>(n) * 0.01371f;
        for (int i = 0; i < 80; ++i) {
            p.name = "Bench Sound " + std::to_string(i);
            p.category = kPresetCategories[i % kPresetCategoryCount];
            files.push_back(root + "/" + engine + "/p" + std::to_string(i) + ".json");
            std::ofstream(files.back()) << presetToJson(p);
        }
    }
    ~PresetDir() {
        for (const std::string& file : files) ::unlink(file.c_str());
        ::rmdir((root + "/" + engine).c_str());
        ::rmdir(root.c_str());
    }
    PresetDir(const PresetDir&) = delete;
    PresetDir& operator=(const PresetDir&) = delete;
    std::string engine, root;
    std::vector<std::string> files;
};

void benchScreens(const std::string& engine, const PresetDir& dir) {
    std::printf("engine %s\n%-26s %10s %10s   %8s %8s   %11s %9s\n", engine.c_str(), "", "a frame", "worst", "rate", "CPU",
                "a frame", "at 400kHz");
    const auto nothing = [] {};
    for (int k = 0; k < kScopeModeCount; ++k) {
        Rig r(engine);
        PanelSettings s = r.model.settings();
        s.scope = static_cast<ScopeMode>(k);
        r.model.setSettings(s);
        run(r, (std::string("home, ") + scopeModeName(s.scope)).c_str(), 100, 60, true, 0, nothing);
    }
    Rig r(engine, dir.root);
    run(r, "home, turning the menu", 60, 40, true, 5, [&] { r.act(PanelAction::Next); });
    r.open(HomeItem::Engine);
    run(r, "engines, turning", 60, 40, false, 5, [&] { r.act(PanelAction::Next); });
    r.open(HomeItem::Preset);
    run(r, "presets, turning", 60, 40, false, 5, [&] { r.act(PanelAction::Next); });
    r.open(HomeItem::Sound);
    run(r, "sound, turning pages", 60, 40, false, 5, [&] { r.act(PanelAction::Next); });
    r.act(PanelAction::Select);
    r.step(1000);
    r.act(PanelAction::Select);
    run(r, "sound, editing", 60, 40, false, 1, [&] { r.act(r.model.editValue() > 0.9f ? PanelAction::Prev : PanelAction::Next); });
    r.open(HomeItem::Macros);
    r.act(PanelAction::Select);
    run(r, "macros, editing", 60, 40, false, 1, [&] { r.act(PanelAction::Next); });
    r.open(HomeItem::Performance);
    run(r, "performance", 30, 200, false, 1, [&] { r.model.sampleLoad(); });
    r.open(HomeItem::Random);
    r.act(PanelAction::Select); // nobody works on it here, so the die stays in the air
    run(r, "random, die in the air", 60, 40, false, 0, nothing);
    r.act(PanelAction::Back);
    for (SaverMode mode : {SaverMode::Terrain, SaverMode::Stars}) {
        PanelSettings s = r.model.settings();
        s.saver = mode;
        r.model.setSettings(s);
        r.model.setScreenState(ScreenState::Dimmed);
        run(r, (std::string("screensaver, ") + saverModeName(mode)).c_str(), 80, 100, true, 0, nothing);
    }
}

void benchPresetList(const PresetDir& dir) {
    PresetList list;
    list.begin(dir.engine, dir.root, "");
    double total = 0.0, worst = 0.0;
    unsigned slices = 0;
    for (bool done = false; !done; ++slices) {
        const double t0 = cpuMs();
        done = list.step(4);
        const double t = cpuMs() - t0;
        total += t;
        worst = std::max(worst, t);
    }
    std::printf("\nlist of %zu presets with 70 parameters: %.1f ms CPU in %u slices, the longest %.1f ms\n", list.entries().size(), total,
                slices, worst);
    std::ifstream f(dir.files.at(0));
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string error;
    Preset p;
    double t0 = cpuMs();
    PresetHeader header;
    for (int i = 0; i < 20; ++i) scanPresetHeader(text, header, error);
    const double scan = (cpuMs() - t0) / 20.0;
    t0 = cpuMs();
    for (int i = 0; i < 20; ++i) presetFromJson(text, p, error);
    std::printf("one file of %zu bytes: %.2f ms to read its head, %.2f ms to load it completely\n", text.size(), scan, (cpuMs() - t0) / 20.0);
}

void benchEngines() {
    double t0 = cpuMs();
    const auto cards = buildEngineCatalog(EngineRegistry::instance());
    std::printf("\ncatalogue of %zu engines: %.1f ms\n", cards.size(), cpuMs() - t0);
    std::printf("create + initialize, on the panel thread before the first roll of an engine:\n");
    for (const EngineCard& c : cards) {
        t0 = cpuMs();
        auto e = EngineRegistry::instance().create(c.id);
        e->initialize(44100.0, 256);
        std::printf("  %-14s %7.1f ms\n", c.id.c_str(), cpuMs() - t0);
        std::fflush(stdout);
    }
}

void benchRoll(const std::string& engine) {
    Rig r(engine);
    r.open(HomeItem::Random);
    for (const char* what : {"first roll, engine and parents included", "second roll"}) {
        while (r.model.working()) r.model.work(14.0f); // sections
        r.act(PanelAction::Select);
        double total = 0.0, worst = 0.0;
        unsigned slices = 0, late = 0;
        while (r.model.rolling()) {
            const double t0 = cpuMs();
            r.model.work(14.0f);
            const double t = cpuMs() - t0;
            total += t;
            worst = std::max(worst, t);
            late += t > 25.0;
            ++slices;
        }
        std::printf("  %-14s %-40s %7.0f ms in %4u slices, the longest %.1f ms, %u over 25 ms\n", engine.c_str(), what, total, slices,
                    worst, late);
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string engine = "chorus_poly";
    std::vector<std::string> rolls;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i];
        if (a == "--engine") engine = argv[i + 1];
        else if (a == "--roll") rolls.push_back(argv[i + 1]);
    }
    EngineRegistry::instance().registerBuiltinEngines();
    if (!EngineRegistry::instance().has(engine)) { std::fprintf(stderr, "unknown engine %s\n", engine.c_str()); return 2; }
    {
        const PresetDir dir(engine);
        benchScreens(engine, dir);
        benchPresetList(dir);
    }
    benchEngines();
    if (rolls.empty()) rolls = {engine};
    std::printf("\nrandomizer, in slices of 14 ms as the panel thread calls it:\n");
    for (const std::string& id : rolls)
        if (EngineRegistry::instance().has(id)) benchRoll(id);
    return 0;
}
