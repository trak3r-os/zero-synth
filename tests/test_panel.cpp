// ZERO-OS — tests for the hardware-independent local panel model.
#include "core/engine_registry.h"
#include "core/midi_event_queue.h"
#include "engines/westcoast_engine.h"
#include "presets/preset.h"
#include "ui/panel_model.h"
#include "test_framework.h"

#include <cmath>
#include <string>
#include <vector>

using namespace zero;
using namespace zero::ui;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

// Home is a menu: rotate (Down) until the entry is highlighted, then push.
static void openMenu(PanelModel& p, HomeItem item) {
    for (int i = 0; i < kHomeItemCount && p.menuIndex() != static_cast<int>(item); ++i)
        p.handleAction(PanelAction::Down);
    p.handleAction(PanelAction::Select);
}

ZERO_TEST(Panel, StartsOnHomeWithFirstEngine) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.currentEngineId() == "sine");
    ZERO_CHECK(p.engine() != nullptr);
    auto lines = p.renderLines();
    ZERO_CHECK(lines.size() == 8);
    ZERO_CHECK(lines[0].find("ZERO-OS") == 0);
}

ZERO_TEST(Panel, EngineSwitchPublishesDescriptorsAndMacros) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    ZERO_CHECK(p.selectEngine("westcoast"));
    ZERO_CHECK(p.currentEngineId() == "westcoast");
    ZERO_CHECK(p.macroCount() == 4); // FOLD/RATIO/STRIKE/DECAY
    ZERO_CHECK(p.macroName(0) == "FOLD");
    ZERO_CHECK(p.macroName(1) == "RATIO");
    ZERO_CHECK(p.macroName(2) == "STRIKE");
    ZERO_CHECK(p.macroName(3) == "DECAY");
    // Engine switch must reset to factory values, not leak the old engine's edits.
    p.selectEngine("fm");
    ZERO_CHECK(p.macroName(0) == "RATIO");
    ZERO_CHECK(p.macroName(1) == "INDEX");
}

ZERO_TEST(Panel, PresetListAndLoadAppliesValues) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.selectEngine("westcoast");
    ZERO_CHECK(p.presetNames().size() >= 4); // bongo, pluck, bajo, drone + later additions
    float before = p.engine()->getParameter(wc_param::kMacroDecay);
    bool found = false;
    for (unsigned int i = 0; i < p.presetNames().size(); ++i) {
        if (p.presetNames()[i] == "bongo") {
            ZERO_CHECK(p.loadPreset(i));
            found = true;
        }
    }
    ZERO_CHECK(found);
    ZERO_CHECK(p.currentPresetName() == "Bongo Sync");
    float after = p.engine()->getParameter(wc_param::kMacroDecay);
    ZERO_CHECK(std::fabs(after - before) > 1e-3); // preset really changed the param
}

ZERO_TEST(Panel, MacroEditSelectAndBackRestores) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.selectEngine("westcoast");
    // Home -> Up -> Macros screen.
    openMenu(p, HomeItem::Macros);
    ZERO_CHECK(p.screen() == PanelScreen::Macros);
    float entry = p.macroValue(0);
    p.handleAction(PanelAction::Select); // enter edit
    ZERO_CHECK(p.editing());
    p.handleAction(PanelAction::Up);
    p.handleAction(PanelAction::Up);
    p.handleAction(PanelAction::Back); // cancel: restore entry value
    ZERO_CHECK(!p.editing());
    ZERO_CHECK_NEAR(p.macroValue(0), entry, 1e-6f);
    // Now edit and confirm with Select.
    p.handleAction(PanelAction::Select);
    for (int i = 0; i < 10; ++i) p.handleAction(PanelAction::Up);
    p.handleAction(PanelAction::Select);
    ZERO_CHECK(!p.editing());
    ZERO_CHECK(p.macroValue(0) > entry);
    // The edit must be visible on the engine (same value the Tracker CC would set).
    ZERO_CHECK_NEAR(p.engine()->getParameter(wc_param::kMacroFold), p.macroValue(0), 1e-6f);
}

ZERO_TEST(Panel, NavigationRoundTrip) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.handleAction(PanelAction::Select); // Home -> Engine
    ZERO_CHECK(p.screen() == PanelScreen::Engine);
    ZERO_CHECK(p.engineIds()[p.cursor()] == p.currentEngineId()); // the cursor starts on the live engine
    p.handleAction(PanelAction::Down);
    p.handleAction(PanelAction::Down);
    const std::string wanted = p.engineIds()[p.cursor()];
    ZERO_CHECK(wanted != "sine");
    p.handleAction(PanelAction::Select); // pick the engine two entries further
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.currentEngineId() == wanted);
    openMenu(p, HomeItem::Preset);
    ZERO_CHECK(p.screen() == PanelScreen::Preset);
    p.handleAction(PanelAction::Back);
    ZERO_CHECK(p.screen() == PanelScreen::Home);
}

ZERO_TEST(Panel, EngineListViewportFollowsCursor) {
    // 11 engines registered: the 6-row viewport must scroll so the selected
    // row stays visible (the cursor moves through the whole catalog).
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    const auto& ids = p.engineIds(); // browser order: grouped by family
    ZERO_CHECK(ids.size() == EngineRegistry::instance().engineIds().size());
    ZERO_CHECK(ids.size() > 9);
    ZERO_CHECK(p.selectEngine(ids.front())); // the cursor starts on the live engine
    p.handleAction(PanelAction::Select); // Home -> Engine
    for (int i = 0; i < 8; ++i) p.handleAction(PanelAction::Down); // cursor = 8
    auto lines = p.renderLines();
    ZERO_CHECK(lines[0].find("ENGINE^") != std::string::npos); // scrolled down
    bool cursorVisible = false;
    for (int r = 1; r <= 6; ++r)
        if (lines[r].size() > 1 && lines[r][0] == '>' && lines[r].substr(1, ids[8].size()) == ids[8])
            cursorVisible = true;
    ZERO_CHECK(cursorVisible);
    // Jump to the last row: the window shows the tail of the catalog.
    for (int i = 8; i < static_cast<int>(ids.size()) - 1; ++i) p.handleAction(PanelAction::Down);
    ZERO_CHECK(p.cursor() == static_cast<int>(ids.size()) - 1);
    lines = p.renderLines();
    ZERO_CHECK(lines[0].find('^') != std::string::npos);
    ZERO_CHECK(lines[6].substr(1, ids.back().size()) == ids.back());
    // First page again: no scroll indicator, first row visible.
    PanelModel p2(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    ZERO_CHECK(p2.selectEngine(ids.front()));
    p2.handleAction(PanelAction::Select);
    auto l2 = p2.renderLines();
    ZERO_CHECK(l2[0].find("ENGINE") == 0 && l2[0].find('^') == std::string::npos);
    ZERO_CHECK(l2[1].substr(1, ids[0].size()) == ids[0]);
}

ZERO_TEST(Panel, MacroScreenRenderShowsNamesAndBars) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.selectEngine("digital");
    openMenu(p, HomeItem::Macros);
    auto lines = p.renderLines();
    ZERO_CHECK(lines[1].find("VOWEL") != std::string::npos);
    ZERO_CHECK(lines[1].find('[') != std::string::npos);
}

ZERO_TEST(Panel, CommandSinkRoutesWritesThroughHostPath) {
    // Host integration test for the daemon's command path: with a sink
    // installed, panel edits must NOT touch the engine directly — they are
    // delivered as commands (CC events / preset text) that the engine-owning
    // thread applies, exactly like the daemon's block hook.
    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create("analog");
    ZERO_CHECK(engine != nullptr);
    engine->initialize(44100.0, 256);
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.adoptExternalEngine(engine.get());

    MidiEventQueue queue(64);
    std::string pendingPreset;
    p.setCommandSink([&](const PanelCommand& cmd) {
        if (cmd.type == PanelCommand::Type::SetParam)
            queue.push(MidiEvent{MidiEventType::ControlChange, 0,
                                 static_cast<std::uint8_t>(cmd.param),
                                 static_cast<std::uint8_t>(cmd.value * 127.0f), 0, 0, {}});
        else
            pendingPreset = cmd.presetText;
    });

    // Macro edit: Home -> Up (Macros) -> Select (edit) -> 10x Up -> Select.
    float entry = p.macroValue(0);
    openMenu(p, HomeItem::Macros);
    p.handleAction(PanelAction::Select);
    for (int i = 0; i < 10; ++i) p.handleAction(PanelAction::Up);
    p.handleAction(PanelAction::Select);
    // Nothing applied yet: the sink must not have called the engine directly.
    ZERO_CHECK_NEAR(engine->getParameter(21), entry, 1e-6f);
    // Drain and apply like the daemon block hook does on the audio thread.
    std::vector<MidiEvent> events;
    queue.drain(events, 64);
    ZERO_CHECK(events.size() == 10); // live editing: every step is sent, the last one is the value kept
    for (auto& ev : events) engine->handleEvent(ev);
    float applied = engine->getParameter(21);
    ZERO_CHECK(applied > entry + 0.1f || applied == 1.0f);
    ZERO_CHECK_NEAR(applied, p.macroValue(0), 0.01f); // what the panel shows, CC-quantized
    ZERO_CHECK_NEAR(engine->getParameter(5), applied, 1e-6f); // ANALOG macro 21 aliases E4 (id 5)

    // Preset load through the sink: applied via the validated loader only.
    unsigned int idx = p.presetNames().size();
    for (unsigned int i = 0; i < p.presetNames().size(); ++i)
        if (p.presetNames()[i] == "warm_stab") idx = i;
    ZERO_CHECK(idx < p.presetNames().size());
    float cutBefore = engine->getParameter(5);
    ZERO_CHECK(p.loadPreset(idx));
    ZERO_CHECK(!pendingPreset.empty());
    ZERO_CHECK_NEAR(engine->getParameter(5), cutBefore, 1e-6f); // not applied yet
    std::string err;
    ZERO_CHECK(loadPresetIntoEngine(pendingPreset, *engine, err));
    ZERO_CHECK_NEAR(engine->getParameter(14), 0.85f, 1e-6f); // Warm Stab volume
    ZERO_CHECK_NEAR(engine->getParameter(21), engine->getParameter(5), 1e-6f);
    ZERO_CHECK(p.currentPresetName() == "Warm Stab");
}

ZERO_TEST(Panel, PresetTurnPreviewsAfterTheKnobRestsPushKeepsAndGoesHome) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.selectEngine("westcoast");
    ZERO_CHECK(p.presetNames().size() >= 3); // any factory set with a few presets
    openMenu(p, HomeItem::Preset);
    ZERO_CHECK(p.screen() == PanelScreen::Preset);
    ZERO_CHECK(p.currentPresetName() == "(factory)");
    // A fast spin through the list loads nothing until the knob rests, then only the last one.
    p.handleAction(PanelAction::Next);
    p.handleAction(PanelAction::Next);
    p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.currentPresetName() == "(factory)");
    for (unsigned i = 0; i + 1 < PanelModel::kPreviewSettlePolls; ++i) p.pollPreview();
    ZERO_CHECK(p.currentPresetName() == "(factory)"); // not settled yet
    p.pollPreview();
    ZERO_CHECK(p.currentPresetName() != "(factory)"); // loaded by turning alone
    ZERO_CHECK(p.screen() == PanelScreen::Preset);
    const std::string previewed = p.currentPresetName();
    const float fold = p.engine()->getParameter(21);
    p.handleAction(PanelAction::Select); // accept and go back
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.currentPresetName() == previewed);
    ZERO_CHECK_NEAR(p.engine()->getParameter(21), fold, 1e-6f);
    // Turn and push at once, without waiting: the highlighted preset is the one that gets loaded.
    openMenu(p, HomeItem::Preset);
    p.handleAction(PanelAction::Next);
    const int target = p.cursor();
    p.handleAction(PanelAction::Select);
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.currentPresetName() != previewed);
    // Long push cancels: the preset loaded on entry comes back.
    const std::string kept = p.currentPresetName();
    openMenu(p, HomeItem::Preset);
    ZERO_CHECK(p.cursor() == target); // the cursor starts on the loaded preset
    p.handleAction(PanelAction::Next);
    p.settlePreview();
    ZERO_CHECK(p.currentPresetName() != kept);
    p.handleAction(PanelAction::Back);
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.currentPresetName() == kept);
}

ZERO_TEST(Panel, ConfirmedMacroValueSurvivesTheAsyncCommandPath) {
    // Regression: with the daemon's sink the engine only changes a block after the push, so the
    // screen used to snap back to the old value right after confirming (and stayed there until
    // something else forced a redraw). The confirmed value must be shown until the engine has it.
    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create("analog");
    engine->initialize(44100.0, 256);
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.adoptExternalEngine(engine.get());
    MidiEventQueue queue(64);
    p.setCommandSink([&](const PanelCommand& cmd) {
        if (cmd.type == PanelCommand::Type::SetParam)
            queue.push(MidiEvent{MidiEventType::ControlChange, 0, static_cast<std::uint8_t>(cmd.param),
                                 static_cast<std::uint8_t>(std::lround(cmd.value * 127.0f)), 0, 0, {}});
    });
    openMenu(p, HomeItem::Macros);
    const float entry = p.macroValue(0);
    p.handleAction(PanelAction::Select);
    for (int i = 0; i < 10; ++i) p.handleAction(PanelAction::Up);
    const float chosen = p.editValue();
    p.handleAction(PanelAction::Select);
    ZERO_CHECK(!p.editing());
    ZERO_CHECK_NEAR(engine->getParameter(21), entry, 1e-6f); // audio thread has not run yet
    ZERO_CHECK_NEAR(p.macroValue(0), chosen, 1e-6f);         // ...but the panel keeps the new value
    ZERO_CHECK(!p.pollPending());                            // still waiting: nothing dropped
    ZERO_CHECK_NEAR(p.macroValue(0), chosen, 1e-6f);
    // The audio thread applies the CC at its next block boundary.
    std::vector<MidiEvent> events;
    queue.drain(events, 64);
    for (auto& ev : events) engine->handleEvent(ev);
    ZERO_CHECK(p.pollPending()); // engine caught up: pending dropped, panel redraws
    ZERO_CHECK_NEAR(p.macroValue(0), chosen, 1.0f / 127.0f);
    ZERO_CHECK_NEAR(p.macroValue(0), engine->getParameter(21), 1e-6f);

    // If the engine never takes the value (audio not running), the panel stops claiming it.
    p.handleAction(PanelAction::Select);
    for (int i = 0; i < 10; ++i) p.handleAction(PanelAction::Up);
    p.handleAction(PanelAction::Select);
    const float stale = engine->getParameter(21);
    bool dropped = false;
    for (unsigned i = 0; i < PanelModel::kPendingMaxPolls + 1 && !dropped; ++i) dropped = p.pollPending();
    ZERO_CHECK(dropped);
    ZERO_CHECK_NEAR(p.macroValue(0), stale, 1e-6f);
}

ZERO_TEST(Panel, PerformanceScreenMatchesHandoffFrame) {
    // The sustained-chord scripted scenario is the handoff's reference frame.
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.setTelemetry(scriptedTelemetry(2));
    openMenu(p, HomeItem::Performance);
    ZERO_CHECK(p.screen() == PanelScreen::Performance);
    auto lines = p.renderLines();
    ZERO_CHECK(lines.size() == 8);
    for (const auto& l : lines) ZERO_CHECK(l.size() <= 16); // fits 16x8
    ZERO_CHECK(lines[0].find("PERFORMANCE") == 0);
    ZERO_CHECK(lines[1].substr(0, 15) == "VOICES      4/6");
    ZERO_CHECK(lines[2].substr(0, 15) == "RENDER     28 %");
    ZERO_CHECK(lines[3].substr(0, 15) == "WORST     1.8ms");
    ZERO_CHECK(lines[4].substr(0, 15) == "PEAK     -9dBFS");
    ZERO_CHECK(lines[5].substr(0, 15) == "XRUNS         0");
    ZERO_CHECK(lines[6].substr(0, 15) == "LATE          0");
    ZERO_CHECK(lines[7].find("SELECT DETAILS") == 0);
}

ZERO_TEST(Panel, ScriptedTelemetryScenariosFitGridAndShowCues) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    for (unsigned int step = 0; step < kScriptedTelemetryCount; ++step) {
        p.setTelemetry(scriptedTelemetry(step));
        // Home frame fits 16x8 and carries the audio status cue.
        auto home = p.renderLines();
        ZERO_CHECK(home.size() == 8);
        for (const auto& l : home) ZERO_CHECK(l.size() <= 16);
        // Performance overview and details pages both fit 16x8.
        openMenu(p, HomeItem::Performance);
        ZERO_CHECK(p.screen() == PanelScreen::Performance);
        auto overview = p.renderLines();
        ZERO_CHECK(overview.size() == 8);
        for (const auto& l : overview) ZERO_CHECK(l.size() <= 16);
        p.handleAction(PanelAction::Down); // turn to the details page
        ZERO_CHECK(p.performancePage() == 1);
        auto details = p.renderLines();
        ZERO_CHECK(details.size() == 8);
        for (const auto& l : details) ZERO_CHECK(l.size() <= 16);
        p.handleAction(PanelAction::Down); // back to overview
        overview = p.renderLines();
        ZERO_CHECK(p.performancePage() == 0);
        switch (step) {
        case 0: // offline
            ZERO_CHECK(home[5].find("OFFLINE") == 0);
            ZERO_CHECK(overview[1].find("WAIT HOST") == 0);
            break;
        case 1: // idle: silent marker on the peak row
            ZERO_CHECK(overview[4].find("--") != std::string::npos);
            break;
        case 3: // voice cap
            ZERO_CHECK(overview[1].substr(0, 15) == "VOICES      6/6");
            break;
        case 4: // clip: peak at 0 dBFS, clip counter on the details page
            ZERO_CHECK(overview[4].find("0dBFS") != std::string::npos);
            ZERO_CHECK(details[3].find("128") != std::string::npos);
            break;
        case 5: // xrun: monochrome cue in the header, counters on their rows
            ZERO_CHECK(overview[0].find('!') != std::string::npos);
            ZERO_CHECK(overview[5].find('3') != std::string::npos);
            ZERO_CHECK(overview[6].find('5') != std::string::npos);
            ZERO_CHECK(home[5].find("XRUN") == 0);
            break;
        case 6: // stale snapshot keeps a stale indication
            ZERO_CHECK(overview[0].find('*') != std::string::npos);
            ZERO_CHECK(details[0].find('*') != std::string::npos);
            break;
        case 7: // reset: counters back to zero
            ZERO_CHECK(overview[5].find("0") != std::string::npos);
            ZERO_CHECK(details[3].find("0") != std::string::npos);
            break;
        default:
            break;
        }
        p.handleAction(PanelAction::Back); // Performance -> Home
        ZERO_CHECK(p.screen() == PanelScreen::Home);
    }
}

ZERO_TEST(Panel, HomeShowsAudioStatusAndTelemetryVoices) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    ZERO_CHECK(p.renderLines()[5].find("WAIT HOST") == 0); // no measurement yet
    p.setTelemetry(scriptedTelemetry(0));
    ZERO_CHECK(p.renderLines()[5].find("OFFLINE") == 0);
    p.setTelemetry(scriptedTelemetry(2));
    ZERO_CHECK(p.renderLines()[5].find("AUDIO OK") == 0);
    ZERO_CHECK(p.renderLines()[3].find("voices 4/6") == 0); // used/available
    p.setTelemetry(scriptedTelemetry(5));
    ZERO_CHECK(p.renderLines()[5].find("XRUN") == 0);
}

ZERO_TEST(Panel, PerformanceResetNeedsConfirmation) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.setTelemetry(scriptedTelemetry(5)); // xrun scenario: counters set
    openMenu(p, HomeItem::Performance);
    p.handleAction(PanelAction::Select);   // SELECT DETAILS -> details page
    ZERO_CHECK(p.performancePage() == 1);
    auto details = p.renderLines();
    ZERO_CHECK(details[7].find("RESET COUNTERS") == 0);
    p.handleAction(PanelAction::Select);   // arm the confirmation prompt
    ZERO_CHECK(p.resetConfirming());
    ZERO_CHECK(!p.consumeResetRequest());
    ZERO_CHECK(p.renderLines()[7].find("RESET?") == 0);
    p.handleAction(PanelAction::Back);     // cancel the prompt
    ZERO_CHECK(!p.resetConfirming());
    p.handleAction(PanelAction::Select);   // arm again
    p.handleAction(PanelAction::Select);   // confirm
    ZERO_CHECK(p.consumeResetRequest());
    ZERO_CHECK(!p.consumeResetRequest());  // request is consumed once
    // The audio owner acknowledges by publishing zeroed counters (reset scenario).
    p.setTelemetry(scriptedTelemetry(7));
    p.handleAction(PanelAction::Up);       // turn back to the overview
    auto overview = p.renderLines();
    ZERO_CHECK(overview[5].find("0") != std::string::npos); // XRUNS 0
    ZERO_CHECK(overview[6].find("0") != std::string::npos); // LATE 0
}

ZERO_TEST(Panel, EncoderRotationMovesHomeHighlightAndPushEnters) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    ZERO_CHECK(p.menuIndex() == 0);
    p.handleAction(PanelAction::Next); // clockwise: highlight moves, screen stays
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.menuIndex() == 1);
    p.handleAction(PanelAction::Prev);
    p.handleAction(PanelAction::Prev); // wraps around
    ZERO_CHECK(p.menuIndex() == kHomeItemCount - 1);
    p.handleAction(PanelAction::Select);
    ZERO_CHECK(p.screen() == PanelScreen::Settings);
    p.handleAction(PanelAction::Back); // long push returns
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.menuIndex() == kHomeItemCount - 1); // highlight is remembered
    auto lines = p.renderLines();
    ZERO_CHECK(lines[6].find("SETTINGS") != std::string::npos);
}

ZERO_TEST(Panel, RotationChangesValueWhileEditingNotTheCursor) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.selectEngine("westcoast");
    openMenu(p, HomeItem::Macros);
    const float entry = p.macroValue(0);
    p.handleAction(PanelAction::Select); // edit
    for (int i = 0; i < 5; ++i) p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.editValue() > entry + 0.05f); // clockwise increases
    ZERO_CHECK(p.cursor() == 0);
    for (int i = 0; i < 5; ++i) p.handleAction(PanelAction::Prev);
    ZERO_CHECK_NEAR(p.editValue(), entry, 1e-5f);
}

ZERO_TEST(Panel, SettingsEditAppliesLiveCommitsAndCancelRestores) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    openMenu(p, HomeItem::Settings);
    ZERO_CHECK(p.screen() == PanelScreen::Settings);
    const auto rev0 = p.settingsRevision();
    ZERO_CHECK(p.settings().brightness == 80);
    p.handleAction(PanelAction::Select); // row 0 = BRIGHTNESS: enter edit
    ZERO_CHECK(p.settingsEditing());
    p.handleAction(PanelAction::Prev);
    p.handleAction(PanelAction::Prev);
    ZERO_CHECK(p.settings().brightness == 60);
    ZERO_CHECK(p.settingsRevision() > rev0);      // live
    ZERO_CHECK(!p.consumeSettingsSave());          // not persisted until confirmed
    p.handleAction(PanelAction::Back);             // cancel
    ZERO_CHECK(p.settings().brightness == 80);
    ZERO_CHECK(!p.settingsEditing());
    p.handleAction(PanelAction::Select);
    p.handleAction(PanelAction::Next);
    p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.settings().brightness == 100);   // clamped at the end
    p.handleAction(PanelAction::Select);           // confirm
    ZERO_CHECK(p.consumeSettingsSave());
    ZERO_CHECK(!p.consumeSettingsSave());          // one-shot
    // Move to FLIP (row 4) and toggle with a single push.
    for (int i = 0; i < 4; ++i) p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.cursor() == static_cast<int>(SettingsRow::Flip));
    p.handleAction(PanelAction::Select);
    ZERO_CHECK(p.settings().flip);
    ZERO_CHECK(p.consumeSettingsSave());
    // BACK, the last row, leaves the screen.
    for (int i = static_cast<int>(SettingsRow::Flip); i < static_cast<int>(SettingsRow::Back); ++i) p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.cursor() == static_cast<int>(SettingsRow::Back));
    p.handleAction(PanelAction::Select);
    ZERO_CHECK(p.screen() == PanelScreen::Home);
}

ZERO_TEST(Panel, UsbModeNeedsConfirmationAndCancelKeepsTheOldMode) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    openMenu(p, HomeItem::Settings);
    ZERO_CHECK(p.settings().usbMode == UsbMode::Ethernet); // safe default: SSH link stays
    for (int i = 0; i < static_cast<int>(SettingsRow::UsbMode); ++i) p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.cursor() == static_cast<int>(SettingsRow::UsbMode));
    ZERO_CHECK(PanelModel::settingsRowName(p.cursor()) == "USB MODE");
    ZERO_CHECK(p.settingsRowValue(p.cursor()) == "ETHERNET");
    p.handleAction(PanelAction::Select);                  // enter edit: nothing is requested yet
    ZERO_CHECK(p.settingsEditing());
    ZERO_CHECK(!p.consumeSettingsSave());
    p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.settings().usbMode == UsbMode::Audio);
    ZERO_CHECK(p.settingsRowValue(p.cursor()) == "AUDIO");
    ZERO_CHECK(!p.consumeSettingsSave());                  // still only previewed, not persisted
    p.handleAction(PanelAction::Back);                     // cancel
    ZERO_CHECK(p.settings().usbMode == UsbMode::Ethernet);
    ZERO_CHECK(!p.consumeSettingsSave());
    p.handleAction(PanelAction::Select);
    p.handleAction(PanelAction::Prev);                     // either direction flips a two-value row
    ZERO_CHECK(p.settings().usbMode == UsbMode::Audio);
    p.handleAction(PanelAction::Select);                   // confirm: now it is persisted
    ZERO_CHECK(!p.settingsEditing());
    ZERO_CHECK(p.consumeSettingsSave());
    ZERO_CHECK(p.settings().usbMode == UsbMode::Audio);
    // The row renders inside the 16-column text view and the 128x64 screen's value column.
    for (const auto& l : p.renderLines()) ZERO_CHECK(l.size() <= 16);
}

ZERO_TEST(Panel, PeriodRowStartsFromTheRunningBlockAndNeedsConfirmation) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.setActiveBlock(256);                                  // what the daemon runs with
    openMenu(p, HomeItem::Settings);
    ZERO_CHECK(p.settings().blockFrames == 0);              // nothing chosen yet
    for (int i = 0; i < static_cast<int>(SettingsRow::Period); ++i) p.handleAction(PanelAction::Next);
    ZERO_CHECK(PanelModel::settingsRowName(p.cursor()) == "PERIOD");
    ZERO_CHECK(p.settingsRowValue(p.cursor()) == "256/5.8"); // shows the running value, with its length
    p.handleAction(PanelAction::Select);                    // edit: nothing is requested yet
    ZERO_CHECK(p.settingsEditing() && !p.consumeSettingsSave());
    p.handleAction(PanelAction::Prev);                      // counter-clockwise: smaller period
    ZERO_CHECK(p.settings().blockFrames == 128);
    ZERO_CHECK(p.settingsRowValue(p.cursor()) == "128/2.9");
    p.handleAction(PanelAction::Prev);
    p.handleAction(PanelAction::Prev);                      // clamps at the end of the table
    ZERO_CHECK(p.settings().blockFrames == 64);
    ZERO_CHECK(p.settingsRowValue(p.cursor()) == "64/1.5");
    ZERO_CHECK(!p.consumeSettingsSave());                   // previewed, not persisted
    p.handleAction(PanelAction::Back);                      // cancel: back to "never chosen"
    ZERO_CHECK(p.settings().blockFrames == 0);
    ZERO_CHECK(p.settingsRowValue(p.cursor()) == "256/5.8");
    p.handleAction(PanelAction::Select);
    for (int i = 0; i < 3; ++i) p.handleAction(PanelAction::Next); // 256 -> 512, clamped
    ZERO_CHECK(p.settings().blockFrames == 512);
    ZERO_CHECK(p.settingsRowValue(p.cursor()) == "512/11.6");
    p.handleAction(PanelAction::Prev);
    p.handleAction(PanelAction::Select);                    // confirm 256: persisted
    ZERO_CHECK(p.consumeSettingsSave());
    ZERO_CHECK(p.settings().blockFrames == 256);
    // A running block that is not on the list (--block 192) steps to its neighbours.
    PanelModel q(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    q.setActiveBlock(192);
    openMenu(q, HomeItem::Settings);
    for (int i = 0; i < static_cast<int>(SettingsRow::Period); ++i) q.handleAction(PanelAction::Next);
    q.handleAction(PanelAction::Select);
    q.handleAction(PanelAction::Prev);
    ZERO_CHECK(q.settings().blockFrames == 128);
    for (const auto& l : p.renderLines()) ZERO_CHECK(l.size() <= 16);
}

ZERO_TEST(Panel, HomeShowsTheCpuLoadFromTelemetry) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.setTelemetry(scriptedTelemetry(0));                     // offline: nothing measured
    ZERO_CHECK(p.renderLines()[4].find("CPU") == std::string::npos);
    p.setTelemetry(scriptedTelemetry(2));                     // sustained chord: 28 %
    auto lines = p.renderLines();
    ZERO_CHECK(lines[4].find("MIDI") == 0);
    ZERO_CHECK(lines[4].find("CPU 28%") != std::string::npos);
    ZERO_CHECK(lines[4].size() == 16);                        // right-aligned, fits the 16 columns
    p.setTelemetry(scriptedTelemetry(5));                     // 96 %
    ZERO_CHECK(p.renderLines()[4].find("CPU 96%") != std::string::npos);
    p.setTelemetry(scriptedTelemetry(6));                     // stale snapshot: never show an old number as live
    ZERO_CHECK(p.renderLines()[4].find("CPU --") != std::string::npos);
    PanelTelemetry t = scriptedTelemetry(2);
    t.renderLoadPercent = 999;                                // still fits
    p.setTelemetry(t);
    ZERO_CHECK(p.renderLines()[4].size() == 16);
}

ZERO_TEST(Panel, ReverseEncoderSettingSwapsRotationOnly) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    PanelSettings s = p.settings();
    s.reverseEncoder = true;
    p.setSettings(s);
    p.handleAction(PanelAction::Next);
    ZERO_CHECK(p.menuIndex() == kHomeItemCount - 1); // clockwise now moves backwards
    p.handleAction(PanelAction::Down);               // buttons are not affected
    ZERO_CHECK(p.menuIndex() == 0);
}

ZERO_TEST(Panel, SettingsScreenRendersAndWorksWithoutEngine) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    openMenu(p, HomeItem::Settings);
    auto lines = p.renderLines();
    ZERO_CHECK(lines.size() == 8);
    ZERO_CHECK(lines[0].find("SETTINGS") == 0);
    ZERO_CHECK(lines[1].find("BRIGHTNESS") != std::string::npos);
    ZERO_CHECK(lines[1].find("80%") != std::string::npos);
    for (const auto& l : lines) ZERO_CHECK(l.size() <= 16);
}

ZERO_TEST(Panel, PostedEngineIsAdoptedOnThePanelThreadAndReported) {
    // A LINK restore swaps the live engine: the host posts the new one and may
    // delete the old one only once adoptedEngine() says the panel moved over.
    EngineRegistry::instance().registerBuiltinEngines();
    auto a = EngineRegistry::instance().create("analog");
    auto b = EngineRegistry::instance().create("phase");
    a->initialize(44100.0, 256);
    b->initialize(44100.0, 256);
    PanelModel p(EngineRegistry::instance(), "presets");
    p.adoptExternalEngine(a.get());
    ZERO_CHECK(p.adoptedEngine() == a.get());
    p.postEngine(b.get());
    ZERO_CHECK(p.adoptedEngine() == a.get());   // not yet: nothing runs the panel thread
    ZERO_CHECK(p.engine() == a.get());
    ZERO_CHECK(p.applyPostedEngine());          // what PanelWorker::run does each iteration
    ZERO_CHECK(p.adoptedEngine() == b.get() && p.engine() == b.get());
    ZERO_CHECK(p.currentEngineId() == "phase");
    ZERO_CHECK(!p.applyPostedEngine());         // consumed
}

// ENGINE screen helper: highlight `id` and push.
static void chooseEngine(PanelModel& p, const std::string& id) {
    openMenu(p, HomeItem::Engine);
    for (size_t i = 0; i < p.engineIds().size() && p.engineIds()[p.cursor()] != id; ++i)
        p.handleAction(PanelAction::Down);
    p.handleAction(PanelAction::Select);
}

ZERO_TEST(Panel, EngineChoiceWithSinkAsksTheHostAndKeepsTheLiveEngine) {
    // Regression: with the daemon's sink the panel used to create its own
    // engine, so the screen showed the new engine while the audio thread kept
    // rendering the old one, and every preset of the new engine was rejected.
    EngineRegistry::instance().registerBuiltinEngines();
    auto live = EngineRegistry::instance().create("chorus_poly");
    live->initialize(44100.0, 256);
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.adoptExternalEngine(live.get());
    std::vector<PanelCommand> sent;
    p.setCommandSink([&](const PanelCommand& cmd) { sent.push_back(cmd); });

    chooseEngine(p, "fm");
    ZERO_CHECK(sent.size() == 1);
    ZERO_CHECK(sent[0].type == PanelCommand::Type::SelectEngine);
    ZERO_CHECK(sent[0].engineId == "fm");
    ZERO_CHECK(p.engine() == live.get()); // no panel-owned engine
    ZERO_CHECK(p.currentEngineId() == "chorus_poly");
    ZERO_CHECK(p.pendingEngineId() == "fm");
    ZERO_CHECK(p.screen() == PanelScreen::Home);
    ZERO_CHECK(p.renderLines()[1].find("ENG >fm") == 0);

    // The host switched the audio thread to its fm engine and posts it back.
    auto fm = EngineRegistry::instance().create("fm");
    fm->initialize(44100.0, 256);
    p.postEngine(fm.get());
    ZERO_CHECK(p.applyPostedEngine());
    ZERO_CHECK(p.engine() == fm.get());
    ZERO_CHECK(p.pendingEngineId().empty());
    ZERO_CHECK(p.renderLines()[1].find("ENG >") == std::string::npos);
    ZERO_CHECK(!p.presetPaths().empty());
    for (const auto& path : p.presetPaths()) ZERO_CHECK(path.find("/fm/") != std::string::npos);

    // An fm preset now goes out through the sink and loads on the fm engine.
    sent.clear();
    ZERO_CHECK(p.loadPreset(0));
    ZERO_CHECK(sent.size() == 1 && sent[0].type == PanelCommand::Type::LoadPreset);
    std::string err;
    ZERO_CHECK(loadPresetIntoEngine(sent[0].presetText, *fm, err));
    ZERO_CHECK(!loadPresetIntoEngine(sent[0].presetText, *live, err)); // the old engine would reject it
}

ZERO_TEST(Panel, EngineChoiceOfTheLiveEngineSendsNothing) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto live = EngineRegistry::instance().create("analog");
    live->initialize(44100.0, 256);
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.adoptExternalEngine(live.get());
    std::vector<PanelCommand> sent;
    p.setCommandSink([&](const PanelCommand& cmd) { sent.push_back(cmd); });
    chooseEngine(p, "analog");
    ZERO_CHECK(sent.empty()); // re-choosing what plays must not reset the patch
    ZERO_CHECK(p.pendingEngineId().empty());
    // ...but it cancels a pending choice: the host is asked for the live one again.
    chooseEngine(p, "fm");
    chooseEngine(p, "analog");
    ZERO_CHECK(sent.size() == 2);
    ZERO_CHECK(sent[1].type == PanelCommand::Type::SelectEngine && sent[1].engineId == "analog");
    ZERO_CHECK(p.pendingEngineId().empty());
}

ZERO_TEST(Panel, FailedEngineSwitchDropsThePendingChoice) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto live = EngineRegistry::instance().create("analog");
    live->initialize(44100.0, 256);
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    p.adoptExternalEngine(live.get());
    p.setCommandSink([](const PanelCommand&) {});
    chooseEngine(p, "fm");
    ZERO_CHECK(p.pendingEngineId() == "fm");
    p.postEngineRequestFailed(); // host thread: the engine could not be created
    ZERO_CHECK(p.applyPostedEngine()); // panel thread: redraw needed
    ZERO_CHECK(p.pendingEngineId().empty());
    ZERO_CHECK(p.engine() == live.get());
    ZERO_CHECK(!p.applyPostedEngine());
}

ZERO_TEST(Panel, EngineChoiceWithoutSinkStillSwitchesLocally) {
    // Simulator / no daemon: the model owns its engine as before.
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel p(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    chooseEngine(p, "fm");
    ZERO_CHECK(p.currentEngineId() == "fm");
    ZERO_CHECK(p.pendingEngineId().empty());
}
