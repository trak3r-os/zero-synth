// ZERO-OS — tests for the panel engine switch (EngineSwitcher) and the
// daemon's three-thread handoff: panel thread requests, control thread
// prepares and collects, audio thread switches at a block boundary.
#include "core/engine_registry.h"
#include "core/engine_switcher.h"
#include "presets/preset.h"
#include "ui/panel_model.h"
#include "test_framework.h"

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace zero;
using namespace zero::ui;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

ZERO_TEST(EngineSwitch, PreparedOffTheAudioThreadTakenOnceCollectedOnce) {
    EngineRegistry::instance().registerBuiltinEngines();
    EngineSwitcher sw(EngineRegistry::instance());
    sw.setFormat(44100.0, 128);
    ZERO_CHECK(sw.take() == nullptr);                                  // nothing requested
    ZERO_CHECK(sw.prepare() == EngineSwitcher::Prepared::Nothing);
    sw.request("fm");
    ZERO_CHECK(sw.take() == nullptr);                                  // requested, not prepared yet
    ZERO_CHECK(sw.prepare() == EngineSwitcher::Prepared::Staged);
    ZERO_CHECK(sw.prepare() == EngineSwitcher::Prepared::Nothing);     // the request was consumed
    SynthEngine* e = sw.take();
    ZERO_CHECK(e != nullptr);
    ZERO_CHECK(e->info().id == "fm");
    ZERO_CHECK(sw.uncollected());
    ZERO_CHECK(sw.take() == nullptr);                                  // one switch per staging
    // The prepared engine renders a block of the format it was given.
    std::vector<float> l(128, 0.0f), r(128, 0.0f);
    e->process(l.data(), r.data(), 128);
    auto owned = sw.collect();
    ZERO_CHECK(owned.get() == e);
    ZERO_CHECK(!sw.uncollected());
    ZERO_CHECK(sw.collect() == nullptr);
}

ZERO_TEST(EngineSwitch, LatestRequestWinsAndAnUntakenEngineIsReplaced) {
    EngineRegistry::instance().registerBuiltinEngines();
    EngineSwitcher sw(EngineRegistry::instance());
    sw.request("fm");
    sw.request("westcoast"); // replaces the unprepared request
    ZERO_CHECK(sw.prepare() == EngineSwitcher::Prepared::Staged);
    sw.request("analog");
    ZERO_CHECK(sw.prepare() == EngineSwitcher::Prepared::Staged); // frees the untaken westcoast
    SynthEngine* e = sw.take();
    ZERO_CHECK(e != nullptr && e->info().id == "analog");
    auto owned = sw.collect();
    ZERO_CHECK(owned.get() == e);
}

ZERO_TEST(EngineSwitch, UnknownEngineFailsAndStagesNothing) {
    EngineRegistry::instance().registerBuiltinEngines();
    EngineSwitcher sw(EngineRegistry::instance());
    sw.request("no_such_engine");
    std::string failed;
    ZERO_CHECK(sw.prepare(&failed) == EngineSwitcher::Prepared::Failed);
    ZERO_CHECK(failed == "no_such_engine");
    ZERO_CHECK(sw.failures() == 1);
    ZERO_CHECK(sw.take() == nullptr);
}

ZERO_TEST(EngineSwitch, NextSwitchWaitsUntilThePreviousIsCollected) {
    // The control thread must always know which engine is live, so the audio
    // thread does not switch twice before the control thread caught up.
    EngineRegistry::instance().registerBuiltinEngines();
    EngineSwitcher sw(EngineRegistry::instance());
    sw.request("fm");
    sw.prepare();
    SynthEngine* first = sw.take();
    ZERO_CHECK(first != nullptr);
    sw.request("phase");
    ZERO_CHECK(sw.prepare() == EngineSwitcher::Prepared::Staged);
    ZERO_CHECK(sw.take() == nullptr); // held: "fm" not collected
    auto a = sw.collect();
    ZERO_CHECK(a.get() == first);
    SynthEngine* second = sw.take();
    ZERO_CHECK(second != nullptr && second->info().id == "phase");
    auto b = sw.collect();
    ZERO_CHECK(b.get() == second);
}

ZERO_TEST(EngineSwitch, DaemonHandoffSwitchesThePlayingEngineAndItsPresetsLoad) {
    // The daemon's arrangement with real threads: the audio thread renders
    // `active` and switches only at block boundaries, the control thread
    // prepares, collects and retires engines, and the panel (this thread)
    // only ever talks through its command sink. Regression for the panel's
    // ENGINE choice never reaching the sound, and the presets of the chosen
    // engine then being rejected as an engine mismatch.
    EngineRegistry::instance().registerBuiltinEngines();
    const double rate = 44100.0;
    const unsigned block = 128;
    std::unique_ptr<SynthEngine> engine = EngineRegistry::instance().create("chorus_poly");
    ZERO_CHECK(engine && engine->initialize(rate, block));

    EngineSwitcher sw(EngineRegistry::instance());
    sw.setFormat(rate, block);
    std::array<std::string, 2> presetSlots;
    std::atomic<unsigned> presetHead{0};
    std::atomic<unsigned> presetErrors{0}, presetsApplied{0};

    PanelModel panel(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    panel.adoptExternalEngine(engine.get());
    panel.setCommandSink([&](const PanelCommand& cmd) {
        if (cmd.type == PanelCommand::Type::SelectEngine) {
            sw.request(cmd.engineId);
        } else if (cmd.type == PanelCommand::Type::LoadPreset) {
            unsigned h = presetHead.load(std::memory_order_acquire);
            presetSlots[1 - h] = cmd.presetText;
            presetHead.store(1 - h, std::memory_order_release);
        }
    });

    std::atomic<SynthEngine*> playing{engine.get()}; // what the audio thread renders (for the checks)
    std::atomic<bool> stop{false};
    std::thread audio([&] {
        SynthEngine* active = engine.get();
        unsigned lastHead = presetHead.load(std::memory_order_acquire);
        std::vector<float> l(block), r(block);
        while (!stop.load(std::memory_order_acquire)) {
            // Block hook, in the daemon's order: panel preset, then a switch.
            unsigned h = presetHead.load(std::memory_order_acquire);
            if (h != lastHead) {
                std::string err;
                if (loadPresetIntoEngine(presetSlots[h], *active, err)) ++presetsApplied;
                else ++presetErrors;
                lastHead = h;
            }
            if (SynthEngine* next = sw.take()) {
                active = next;
                playing.store(active, std::memory_order_release);
            }
            active->process(l.data(), r.data(), block);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });
    std::vector<std::unique_ptr<SynthEngine>> zombies;
    std::atomic<unsigned> switchesCollected{0};
    std::thread control([&] {
        while (!stop.load(std::memory_order_acquire)) {
            if (auto next = sw.collect()) {
                zombies.push_back(std::move(engine));
                engine = std::move(next);
                panel.postEngine(engine.get());
                ++switchesCollected;
            }
            sw.prepare();
            if (!zombies.empty() && panel.adoptedEngine() == engine.get()) zombies.clear();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    // Panel thread: ENGINE screen, highlight "westcoast", push.
    for (int i = 0; i < kHomeItemCount && panel.menuIndex() != static_cast<int>(HomeItem::Engine); ++i)
        panel.handleAction(PanelAction::Down);
    panel.handleAction(PanelAction::Select);
    ZERO_CHECK(panel.screen() == PanelScreen::Engine);
    for (size_t i = 0; i < panel.engineIds().size() && panel.engineIds()[panel.cursor()] != "westcoast"; ++i)
        panel.handleAction(PanelAction::Down);
    panel.handleAction(PanelAction::Select);
    ZERO_CHECK(panel.pendingEngineId() == "westcoast");

    // Like PanelWorker::run: adopt the engine the daemon posts back.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (panel.currentEngineId() != "westcoast" && std::chrono::steady_clock::now() < deadline) {
        panel.applyPostedEngine();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ZERO_CHECK(panel.currentEngineId() == "westcoast");
    ZERO_CHECK(panel.pendingEngineId().empty());
    ZERO_CHECK(playing.load()->info().id == "westcoast"); // the sound changed, not only the screen
    ZERO_CHECK(panel.engine() == playing.load());         // the panel points at the playing engine

    // A westcoast preset chosen on the panel now loads on the audio thread.
    ZERO_CHECK(!panel.presetNames().empty());
    for (int i = 0; i < kHomeItemCount && panel.menuIndex() != static_cast<int>(HomeItem::Preset); ++i)
        panel.handleAction(PanelAction::Down);
    panel.handleAction(PanelAction::Select);
    ZERO_CHECK(panel.screen() == PanelScreen::Preset);
    panel.handleAction(PanelAction::Down);
    panel.handleAction(PanelAction::Select); // accept: loads the highlighted preset
    while (presetsApplied.load() + presetErrors.load() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    ZERO_CHECK(presetsApplied.load() == 1);
    ZERO_CHECK(presetErrors.load() == 0);

    stop.store(true, std::memory_order_release);
    audio.join();
    control.join();
    ZERO_CHECK(switchesCollected.load() == 1);
    ZERO_CHECK(zombies.empty()); // the old engine was retired once the panel let go of it
    ZERO_CHECK(engine->info().id == "westcoast");
}
