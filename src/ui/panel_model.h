// ZERO-OS — local panel model (hardware-independent).
// The same model drives the OLED on the Pi (SSD1306 128x64 via I2C) and the
// keyboard-driven simulator (tools/panel_sim). Two physical layouts map to
// the same actions: EC11 encoder + push, or five buttons. See docs/PANEL.md.
//
// Screens: Home is a menu (rotate to highlight, press to enter) leading to
// Engine / Preset / Macros / Performance / Settings. Standalone (the simulator,
// tests) the model owns its engine. In the daemon it only points at the
// engine the audio thread renders: an ENGINE choice is sent to the daemon as a
// SelectEngine command, and the model switches to the new engine when the
// daemon posts it back (postEngine / applyPostedEngine), so descriptors,
// presets and values always belong to the engine that is playing.
#pragma once

#include "core/engine.h"
#include "core/engine_registry.h"
#include "ui/panel_settings.h"
#include "ui/panel_telemetry.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace zero::ui {

enum class PanelScreen : std::uint8_t { Home, Engine, Preset, Macros, Performance, Settings };

// Up/Down/Left/Right come from the five-button layout. Next/Prev are the
// encoder rotation (clockwise = Next): "next item" in lists and menus,
// "increase" while a value is being edited. Select = push, Back = long push.
enum class PanelAction : std::uint8_t { Up, Down, Left, Right, Select, Back, Next, Prev };

// Home menu entries, in display order.
enum class HomeItem : std::uint8_t { Engine, Preset, Macros, Performance, Settings };
constexpr int kHomeItemCount = 5;
const char* homeItemName(int index);

// Rows of the Settings screen, in display order.
enum class SettingsRow : std::uint8_t { Brightness, AutoDim, DimLevel, Sleep, Flip, Encoder, Period, UsbMode, Back };
constexpr int kSettingsRowCount = 9;

// A panel-originated engine write. Hosts that render audio on a dedicated
// worker install a command sink so these are applied on the same command
// path as MIDI (at block boundaries), never by direct engine calls from the
// UI thread.
struct PanelCommand {
    enum class Type : std::uint8_t { SetParam, LoadPreset, SelectEngine };
    Type type = Type::SetParam;
    ParameterId param = 0;
    float value = 0.0f;
    std::string presetText; // LoadPreset: full preset JSON, already validated
    std::string engineId;   // SelectEngine: registry id of the engine to switch to
};

class PanelModel {
public:
    PanelModel(EngineRegistry& registry, const std::string& presetsRoot,
               double sampleRate = 44100.0, unsigned int maxBlockSize = 256);

    // Creates and owns an engine (no host). With a command sink installed the
    // ENGINE screen does not call this: it sends a SelectEngine command and
    // waits for the host to post the engine it switched to.
    bool selectEngine(const std::string& id);
    // Adopt an engine owned by the host (e.g. the daemon's live engine), so
    // panel edits apply to the engine that is actually rendering audio.
    void adoptExternalEngine(SynthEngine* e);
    // Engine swap while the panel thread runs: the host thread posts the new
    // engine, the panel thread (PanelWorker::run) adopts it between two
    // iterations, and adoptedEngine() tells the host when nothing in the panel
    // can still reach the previous one, so it may be deleted.
    void postEngine(SynthEngine* e) { postedEngine_.store(e, std::memory_order_release); }
    bool applyPostedEngine();
    SynthEngine* adoptedEngine() const { return adopted_.load(std::memory_order_acquire); }
    // A SelectEngine command the host could not carry out: any thread. The
    // panel thread drops the pending request in applyPostedEngine().
    void postEngineRequestFailed() { engineRequestFailed_.store(true, std::memory_order_release); }
    // Engine id sent with SelectEngine and not switched to yet ("" = none).
    const std::string& pendingEngineId() const { return pendingEngineId_; }
    // When set, parameter and preset writes are delivered through this sink
    // instead of calling the engine directly (audio-thread command path).
    void setCommandSink(std::function<void(const PanelCommand&)> sink) {
        commandSink_ = std::move(sink);
    }
    SynthEngine* engine() { return engine_; }
    const SynthEngine* engine() const { return engine_; }
    std::string currentEngineId() const;

    // Preset discovery: <presetsRoot>/<engineId>/*.json
    void refreshPresetList();
    const std::vector<std::string>& presetNames() const { return presetNames_; }
    const std::vector<std::string>& presetPaths() const { return presetPaths_; }
    bool loadPreset(unsigned int index);
    const std::string& currentPresetName() const { return presetName_; }
    // Preset screen: turning the encoder moves the cursor and previews that preset on the engine.
    // The load waits until the knob has been still for kPreviewSettlePolls worker polls (~100 ms), so
    // a fast spin loads one preset, not every one it passes (the daemon hands presets to the audio
    // thread through a two-slot buffer that must not be rewritten faster than it is consumed). Push
    // keeps the preview and goes Home; long push returns to the preset that was loaded on entry.
    void pollPreview();   // worker loop: counts the polls and loads when settled
    void settlePreview(); // load a pending preview now (hosts without a worker loop)
    static constexpr unsigned kPreviewSettlePolls = 5;

    // Macros: the active engine's descriptors with IDs 21..24.
    unsigned int macroCount() const { return macroIds_.size(); }
    ParameterId macroId(unsigned int i) const { return macroIds_[i]; }
    std::string macroName(unsigned int i) const;
    float macroValue(unsigned int i) const;      // normalized 0..1
    std::string macroRealText(unsigned int i) const;
    // With a command sink an edit reaches the engine a block later, on the audio thread. Until the
    // engine reports it (or ~1 s of polls pass without it), the confirmed value is what the panel
    // shows, so the screen never snaps back to the old value right after a push. The panel worker
    // calls this once per loop; it returns true when a pending value was dropped (redraw needed).
    bool pollPending();
    static constexpr unsigned kPendingMaxPolls = 50; // 50 polls x 20 ms worker period

    void handleAction(PanelAction action);

    // MIDI activity indicator for the home screen (set by the host on events).
    void noteMidiActivity() { midiActivity_ = true; }
    bool midiActivity() const { return midiActivity_; }
    void clearMidiActivity() { midiActivity_ = false; }

    // Telemetry snapshot published by the audio owner. The panel reads
    // performance data only from this copy, never through a live engine
    // pointer. Returns the generation of the latest accepted snapshot.
    void setTelemetry(const PanelTelemetry& t) { telemetry_ = t; }
    const PanelTelemetry& telemetry() const { return telemetry_; }
    std::uint32_t telemetryGeneration() const { return telemetry_.generation; }
    // Reset-counters request from the Performance screen; the host forwards
    // it to the audio owner, which acknowledges by publishing zeroed counters.
    bool consumeResetRequest() {
        bool r = resetPending_;
        resetPending_ = false;
        return r;
    }
    bool resetConfirming() const { return confirmingReset_; }
    int performancePage() const { return perfPage_; }

    const std::vector<std::string>& engineIds() const { return engineIds_; }
    float editValue() const { return editValue_; } // macro value while editing (0..1)

    PanelScreen screen() const { return screen_; }
    int cursor() const { return cursor_; }
    bool editing() const { return editing_; }
    int menuIndex() const { return menuCursor_; } // highlighted Home entry

    // Settings. Changes apply live (revision bumps); the host persists them
    // when a commit flag is raised (an edit confirmed with a press).
    const PanelSettings& settings() const { return settings_; }
    void setSettings(const PanelSettings& s) { settings_ = sanitize(s); ++settingsRevision_; }
    std::uint32_t settingsRevision() const { return settingsRevision_; }
    bool consumeSettingsSave() {
        bool r = settingsSavePending_;
        settingsSavePending_ = false;
        return r;
    }
    bool settingsEditing() const { return settingsEditing_; }
    // Audio period (frames) the daemon is running with. Shown by the PERIOD row until the user picks one;
    // the daemon sets it at start and again after it applied a change.
    void setActiveBlock(unsigned frames) { activeBlock_ = frames; }
    unsigned activeBlock() const { return activeBlock_; }
    // Period the PERIOD row shows: the user's choice, else the daemon's value.
    unsigned shownBlock() const { return settings_.blockFrames != 0 ? settings_.blockFrames : activeBlock_; }
    static std::string settingsRowName(int row);
    std::string settingsRowValue(int row) const;

    // Text frame for a 16x8 character grid (128x64 with an 8x8 font).
    std::vector<std::string> renderLines() const;

private:
    EngineRegistry& registry_;
    std::string presetsRoot_;
    double sampleRate_;
    unsigned int maxBlockSize_;

    SynthEngine* engine_ = nullptr; // live engine (owned or external)
    std::atomic<SynthEngine*> postedEngine_{nullptr};
    std::atomic<SynthEngine*> adopted_{nullptr}; // mirror of engine_ for other threads
    std::atomic<bool> engineRequestFailed_{false};
    std::string pendingEngineId_;
    std::unique_ptr<SynthEngine> ownedEngine_;
    std::vector<std::string> engineIds_;
    std::vector<std::string> presetNames_, presetPaths_;
    std::string presetName_ = "(factory)";
    std::string presetPath_;       // file of the preset last loaded ("" = factory sound)
    std::string entryPresetPath_;  // presetPath_ when the Preset screen was entered
    bool previewDirty_ = false;    // cursor moved, its preset not loaded yet
    unsigned previewIdlePolls_ = 0;

    PanelScreen screen_ = PanelScreen::Home;
    int cursor_ = 0;          // row cursor within the current screen
    int menuCursor_ = 0;      // highlighted Home menu entry (kept across visits)
    bool editing_ = false;    // editing a macro value
    float editEntryValue_ = 0.0f; // value at edit entry, restored on Back

    std::vector<ParameterId> macroIds_;
    struct PendingMacro {
        bool active = false;
        float value = 0.0f;
        unsigned polls = 0;
    };
    std::array<PendingMacro, 4> pending_{}; // indexed by macro id - 21
    float editValue_ = 0.0f;
    bool midiActivity_ = false;
    std::function<void(const PanelCommand&)> commandSink_;

    PanelTelemetry telemetry_;   // latest published snapshot (audio-owned data)
    int perfPage_ = 0;           // Performance: 0 overview, 1 details
    bool confirmingReset_ = false;
    bool resetPending_ = false;

    PanelSettings settings_;
    PanelSettings settingsEntry_;       // value at settings-edit entry (restored on Back)
    std::uint32_t settingsRevision_ = 1;
    bool settingsEditing_ = false;
    bool settingsSavePending_ = false;
    unsigned activeBlock_ = 256;

    void enterHomeItem(int item);
    void handleSettings(PanelAction action);
    void stepSetting(int row, int delta);
    void rebuildMacros();
    void moveCursor(int delta, int count);
    void applyEditValue();
};

} // namespace zero::ui
