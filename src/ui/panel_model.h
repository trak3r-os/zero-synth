// ZERO-OS — local panel model (hardware-independent).
// The same model drives the OLED on the Pi (SSD1306 128x64 via I2C) and the
// keyboard-driven simulator (tools/panel_sim). Two physical layouts map to
// the same actions: EC11 encoder + push, or five buttons. See docs/PANEL.md.
//
// Screens: Home is a menu (rotate to highlight, press to enter) leading to
// Engine / Preset / Random / Sound / Macros / Save / Performance / Settings. Standalone
// (the simulator, tests) the model owns its engine. In the daemon it only
// points at the engine the audio thread renders: an ENGINE choice is sent to
// the daemon as a SelectEngine command, and the model switches to the new
// engine when the daemon posts it back (postEngine / applyPostedEngine), so
// descriptors, presets and values always belong to the engine that is playing.
//
// Threading: everything here runs on the panel thread except postEngine(),
// adoptedEngine() and postEngineRequestFailed(). With a command sink and a
// ParamMirror installed the model never calls into the live engine: edits go
// out through the sink, values come back through the mirror.
#pragma once

#include "core/engine.h"
#include "core/engine_registry.h"
#include "core/param_mirror.h"
#include "core/patch_values.h"
#include "presets/preset.h"
#include "ui/browse.h"
#include "ui/engine_catalog.h"
#include "ui/panel_settings.h"
#include "ui/panel_telemetry.h"
#include "ui/param_pages.h"
#include "ui/preset_list.h"
#include "ui/scope_view.h"
#include "ui/sound_roller.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace zero::ui {

enum class PanelScreen : std::uint8_t { Home, Engine, Preset, Macros, Performance, Settings, Sound, Save, Random };

// Up/Down/Left/Right come from the five-button layout. Next/Prev are the
// encoder rotation (clockwise = Next): "next item" in lists and menus,
// "increase" while a value is being edited. Select = push, Back = long push.
enum class PanelAction : std::uint8_t { Up, Down, Left, Right, Select, Back, Next, Prev };

// Home menu entries, in display order.
enum class HomeItem : std::uint8_t { Engine, Preset, Random, Sound, Macros, Save, Performance, Settings };
constexpr int kHomeItemCount = 8;
const char* homeItemName(int index);

// Rows of the Settings screen, in display order.
enum class SettingsRow : std::uint8_t { Brightness, AutoDim, DimLevel, Sleep, Flip, Encoder, Period, UsbMode, Scope, Saver, Back };
constexpr int kSettingsRowCount = 11;

// Rows of the Save screen. Replace and Delete are offered while a user preset is loaded.
enum class SaveRow : std::uint8_t { New, Replace, Delete };
struct SaveRows {
    std::array<SaveRow, 3> row{SaveRow::New, SaveRow::Replace, SaveRow::Delete};
    int count = 1;
    std::size_t size() const { return static_cast<std::size_t>(count); }
    SaveRow operator[](int i) const { return row[static_cast<std::size_t>(i < 0 ? 0 : i >= count ? count - 1 : i)]; }
};

// What a push does on the Random screen. The engine's sections, each rolled on
// its own, stand between Wild and Undo.
enum class RandomChoice : std::uint8_t { New, Mutate, Wild, Section, Undo, Save };

// A panel-originated engine write. Hosts that render audio on a dedicated
// worker install a command sink so these are applied on the audio thread (at
// block boundaries), never by direct engine calls from the UI thread.
struct PanelCommand {
    enum class Type : std::uint8_t { SetParam, LoadPreset, SelectEngine };
    Type type = Type::SetParam;
    ParameterId param = 0;
    float value = 0.0f;     // SetParam: normalized, full float resolution
    std::string presetText; // LoadPreset: full preset JSON, already validated
    std::string engineId;   // SelectEngine: registry id of the engine to switch to
    // LoadPreset: the same preset resolved to a fixed-size list of writes,
    // ready for the audio thread (no parsing, no allocation there).
    std::shared_ptr<const PatchValues> patch = {};
};

class PanelModel {
public:
    PanelModel(EngineRegistry& registry, const std::string& presetsRoot,
               double sampleRate = 44100.0, unsigned int maxBlockSize = 256);

    // ---- engine ------------------------------------------------------------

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
    void setCommandSink(std::function<void(const PanelCommand&)> sink) { commandSink_ = std::move(sink); }
    // Where the live engine's values are read from when another thread renders
    // it. Without a mirror (simulator, tests) the engine is asked directly.
    void setParamMirror(const ParamMirror* mirror);
    SynthEngine* engine() { return engine_; }
    const SynthEngine* engine() const { return engine_; }
    const std::string& currentEngineId() const { return engine_ ? engineInfo_.id : kNothing; }
    const EngineInfo& engineInfo() const { return engineInfo_; } // copy taken when the engine was adopted

    // Engine browser: every registered engine, grouped by family.
    const std::vector<EngineCard>& engineCards() const { return cards_; }
    const std::vector<std::string>& engineIds() const { return engineIds_; } // same order
    const EngineCard* cardFor(const std::string& id) const;
    // The full-screen greeting of an engine: from the moment it is chosen (or
    // arrives from elsewhere) for kCardMs, or until the next input.
    bool engineCardActive() const { return clocked_ && !cardId_.empty() && now_ - cardStart_ < kCardMs; }
    const std::string& engineCardId() const { return cardId_; }
    std::uint64_t engineCardMs() const { return now_ - cardStart_; }
    static constexpr std::uint64_t kCardMs = 600;

    // ---- presets -------------------------------------------------------------

    // Preset discovery: <presetsRoot>/<engineId>/*.json by category and name, then the user presets
    // in <userRoot>/<engineId>/. Files that are broken (reported on stderr) or made for another engine
    // are left out: they could not be loaded anyway. A worker reads the list in slices (work()); every
    // accessor below except presetList() and presetsReady() finishes it first.
    void refreshPresetList();
    bool presetsReady() const { return presetList_.ready(); }
    const PresetList& presetList() const { return presetList_; }
    const std::vector<PresetEntry>& presets() const;
    std::vector<std::string> presetNames() const;   // file names without .json
    std::vector<std::string> presetPaths() const;
    const std::string& presetTitle(unsigned index) const { return presets()[index].title; } // name inside the file
    bool presetIsUser(unsigned index) const { return index < presets().size() && presets()[index].group == PresetList::kUser; }
    bool loadPreset(unsigned int index);
    const std::string& currentPresetName() const { return presetName_; }
    const std::string& currentPresetPath() const { return presetPath_; }
    bool currentPresetIsUser() const;
    // A parameter was changed (panel, CC macro) since the preset was loaded.
    bool edited() const { return edited_; }
    // The sound came out of the dice and has no file yet.
    bool rolled() const { return rolled_; }
    // Preset screen: turning the encoder moves the cursor and previews that preset on the engine.
    // The load waits until the knob has been still for kPreviewSettlePolls worker polls (~100 ms), so
    // a fast spin loads one preset, not every one it passes. Push keeps the preview and goes Home;
    // long push brings back the sound that was playing on entry, unsaved edits included.
    void pollPreview();   // worker loop: counts the polls and loads when settled
    void settlePreview(); // load a pending preview now (hosts without a worker loop)
    bool previewWaiting() const { return previewDirty_; }
    static constexpr unsigned kPreviewSettlePolls = 5;

    // Directory for presets saved on this unit; "" disables saving.
    void setUserPresetRoot(const std::string& root);
    SaveRows saveRows() const;
    const std::string& saveRowTarget(SaveRow row) const { return row == SaveRow::New ? saveTarget_ : presetName_; }
    bool saveConfirming() const { return confirming_; }
    bool saveConfirmYes() const { return confirmYes_; }

    // ---- random --------------------------------------------------------------------

    int randomChoiceCount() const { return 5 + static_cast<int>(roller_.sections().size()); }
    RandomChoice randomChoice(int index) const;
    const char* randomChoiceName(int index) const;
    // A roll is being worked out. The old sound plays on until it is there.
    bool rolling() const { return roller_.busy(); }
    std::uint64_t rollMs() const { return now_ - rollStart_; }
    // Since the last roll was finished; kNever before the first one.
    std::uint64_t landedMs() const { return landed_ ? now_ - landedAt_ : kNever; }
    static constexpr std::uint64_t kNever = ~0ull;
    int dieFace() const { return dieFace_; } // 1..6, changes with every roll
    unsigned undoDepth() const { return history_.size(); }
    // Slow jobs of the panel thread, cut into slices: reading the preset list and rolling. True when
    // something on screen changed. A host without a worker loop calls it until working() is false.
    bool work(float budgetMs);
    bool working() const { return !presetList_.ready() || roller_.busy() || wantsSections(); }

    // ---- parameters ------------------------------------------------------------

    const std::vector<ParameterDescriptor>& descriptors() const { return descriptors_; }
    float paramValue(unsigned index) const; // normalized; what the engine has or is about to have
    const std::vector<ParamPage>& pages() const { return pages_; }
    // The three or four letter name the SOUND page uses for descriptors()[index].
    std::string shortNameOf(unsigned index) const;
    int soundPage() const { return soundPage_; }
    int soundSlot() const { return soundSlot_; } // -1 = choosing a page

    // Macros: the active engine's descriptors with IDs 21..24.
    unsigned int macroCount() const { return static_cast<unsigned>(macroIndex_.size()); }
    unsigned macroIndex(unsigned i) const { return macroIndex_[i]; } // position in descriptors()
    ParameterId macroId(unsigned int i) const { return descriptors_[macroIndex_[i]].id; }
    std::string macroName(unsigned int i) const;
    float macroValue(unsigned int i) const;      // normalized 0..1
    std::string macroRealText(unsigned int i) const;

    // An edit reaches the engine a block later, on the audio thread, and comes back through the
    // mirror later still. Until then (or until ~1 s of polls pass without it) the value set here is
    // what the panel shows, so the screen never snaps back. The panel worker calls this once per
    // loop; it returns true when a waiting value was dropped (redraw needed).
    bool pollPending();
    static constexpr unsigned kPendingMaxPolls = 50; // 50 polls x 20 ms worker period
    // Worker loop: picks up value changes made elsewhere (CC, LINK restore) from the mirror.
    // Returns true when something on screen changed.
    bool pollMirror();

    // ---- input and time -----------------------------------------------------------

    void handleAction(PanelAction action);
    // Panel clock in milliseconds, once per worker loop before the actions of
    // that loop. Drives knob acceleration, overlays and the output meter.
    // Returns true when something on screen changed. Hosts that never call it
    // get a fixed edit step and messages that stay until the next action.
    bool tick(std::uint64_t nowMs);

    PanelScreen screen() const { return screen_; }
    int cursor() const { return cursor_; }
    bool editing() const { return editing_; }
    float editValue() const { return editValue_; } // value being edited (0..1)
    int menuIndex() const { return menuCursor_; }  // highlighted Home entry
    std::uint64_t restMs() const { return clocked_ ? now_ - lastActionMs_ : 0; } // since the last action
    std::uint64_t nowMs() const { return now_; }
    bool clocked() const { return clocked_; } // false = no clock, so nothing moves
    int turn() const { return turn_; }        // direction of the last move, +1 or -1

    // ---- live status ----------------------------------------------------------------

    // MIDI activity lamp (set by the host on events; tick() turns it off again).
    void noteMidiActivity();
    bool midiActivity() const { return midiActivity_; }
    void clearMidiActivity() { midiActivity_ = false; }

    // Telemetry snapshot published by the audio owner. The panel reads
    // performance data only from this copy, never through a live engine
    // pointer. Returns the generation of the latest accepted snapshot.
    void setTelemetry(const PanelTelemetry& t);
    const PanelTelemetry& telemetry() const { return telemetry_; }
    std::uint32_t telemetryGeneration() const { return telemetry_.generation; }
    // Load over the last sampleLoad() calls (oldest first), for the graph on
    // PERF. The host calls it at a steady pace, whether or not the load moved.
    void sampleLoad();
    static constexpr unsigned kLoadHistory = 84;
    const std::array<std::uint8_t, kLoadHistory>& loadHistory() const { return loadHistory_; }
    // CPU figure for the display: follows the telemetry, but ignores a one
    // percent flicker so the number (and the I2C bus) stays quiet.
    unsigned shownLoad() const { return shownLoad_; }
    // An xrun happened within the last kAlertMs: the only time Home talks about them.
    bool xrunAlert() const { return xrunAlert_; }
    static constexpr std::uint64_t kAlertMs = 8000;

    // Output meter: feed the linear peak since the last call. Scale 0..1 = -60..0 dBFS.
    void feedOutput(float linearPeak);
    float outputLevel() const { return outLevel_; }
    float outputHold() const { return outHold_; }
    void setScope(const ScopeTrace& trace) { scope_ = trace; }
    const ScopeTrace& scope() const { return scope_; }

    // Short message over the current screen ("" = none).
    const std::string& toast() const { return toast_; }
    bool toastIsError() const { return toastError_; }
    // Macro moved by an incoming CC, shown over Home for a moment (-1 = none).
    int macroOverlay() const { return macroOverlay_; }
    // Boot splash; ends after `durationMs` of tick() or with the first action.
    void startSplash(const std::string& version, std::uint64_t durationMs);
    bool splashActive() const { return splash_; }
    const std::string& splashVersion() const { return splashVersion_; }
    std::uint64_t splashElapsedMs() const { return clocked_ ? now_ - splashStart_ : 0; }
    std::uint64_t splashLengthMs() const { return splashMs_; }
    // Brightness stage, set by the worker. In Sleep the view draws a sparse,
    // slowly wandering picture instead of the current screen.
    // Falling asleep cancels an open "are you sure" question: nothing may be
    // confirmed blindly on a screen that no longer shows it.
    void setScreenState(ScreenState s);
    ScreenState screenState() const { return screenState_; }
    unsigned saverStep() const { return static_cast<unsigned>(now_ / 30000u); }
    // Dimmed and showing the screensaver instead of the current screen. PERFORMANCE is there to be
    // watched and stays; so does a roll until it is finished.
    bool saverActive() const {
        return screenState_ == ScreenState::Dimmed && settings_.saver != SaverMode::Off &&
               screen_ != PanelScreen::Performance && !rolling() && !splash_;
    }

    // Reset-counters request from the Performance screen; the host forwards
    // it to the audio owner, which acknowledges by publishing zeroed counters.
    bool consumeResetRequest() {
        bool r = resetPending_;
        resetPending_ = false;
        return r;
    }
    bool resetConfirming() const { return confirmingReset_; }
    int performancePage() const { return perfPage_; }

    // ---- settings ----------------------------------------------------------------------

    // Changes apply live (revision bumps); the host persists them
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

    // Text frame for a 16x8 character grid (terminal simulator, tests).
    std::vector<std::string> renderLines() const;

private:
    struct Pending {
        bool active = false;
        float value = 0.0f;
        unsigned polls = 0;
    };

    void adopt(SynthEngine* e);
    void enterHomeItem(int item);
    void goHome();
    void handleSettings(PanelAction action);
    void handleSound(PanelAction action);
    void handleSave(PanelAction action);
    void handleRandom(PanelAction action);
    void browse(int direction, int count, const std::function<int(int, int)>& jump);
    void showCard(const std::string& id);
    bool startRoll(SoundRoller::Mode mode, const std::string& section);
    void finishRoll(bool ok);
    void rollPage();
    void undoRoll();
    bool wantsSections() const { return screen_ == PanelScreen::Random && !sectionsTried_; }
    const std::string& pageSection() const;
    void handleEdit(PanelAction action);
    void stepSetting(int row, int delta);
    void moveCursor(int delta, int count);
    void beginEdit(unsigned index);
    void writeParam(unsigned index, float value);
    void clearPending();
    bool readMirror(std::vector<float>& out) const;
    bool sendPreset(const Preset& preset, const std::string& text);
    bool captureSound(const std::string& name, Preset& out) const;
    bool restoreEntrySound();
    bool saveTo(const std::string& path, const std::string& name);
    void findSaveTarget();
    void deleteCurrent();
    void showToast(const std::string& text, bool error = false);

    EngineRegistry& registry_;
    std::string presetsRoot_;
    double sampleRate_;
    unsigned int maxBlockSize_;

    SynthEngine* engine_ = nullptr; // live engine (owned or external)
    EngineInfo engineInfo_;         // copies: another thread may be running the engine
    std::vector<ParameterDescriptor> descriptors_;
    std::vector<ParamPage> pages_;
    std::vector<unsigned> macroIndex_;
    std::atomic<SynthEngine*> postedEngine_{nullptr};
    std::atomic<SynthEngine*> adopted_{nullptr}; // mirror of engine_ for other threads
    std::atomic<bool> engineRequestFailed_{false};
    std::string pendingEngineId_;
    std::unique_ptr<SynthEngine> ownedEngine_;
    std::vector<EngineCard> cards_;
    std::vector<std::string> engineIds_;

    static const std::string kNothing;
    std::string cardId_;
    std::uint64_t cardStart_ = 0;

    mutable PresetList presetList_; // completed on first use when no worker did it
    std::string userRoot_;
    std::string saveTarget_, savePath_; // what "save as new" would create, looked up on entering Save
    std::string presetName_ = "(factory)";
    std::string presetPath_;       // file of the preset last loaded ("" = factory sound)
    std::string category_;         // of the preset last loaded, kept when it is saved again
    bool edited_ = false;
    bool rolled_ = false;
    bool previewDirty_ = false;    // cursor moved, its preset not loaded yet
    bool previewed_ = false;       // a preview replaced the sound that was playing on entry
    unsigned previewIdlePolls_ = 0;
    bool cursorToCurrent_ = false; // the list was still being read when the Preset screen opened
    struct Entry : SoundMemory {   // the sound that was playing when the Preset screen opened
        bool captured = false;
    } entry_;

    SoundRoller roller_;
    SoundHistory history_;
    SoundMemory beforeRoll_;
    bool sectionsTried_ = false;   // the scratch engine was built (or could not be)
    bool landed_ = false;
    std::uint64_t rollStart_ = 0, landedAt_ = 0;
    int dieFace_ = 5;
    int randomCursor_ = 0;         // kept across visits
    bool pageRolled_ = false;      // the next long push on SOUND takes the roll back
    std::uint64_t pageOpenedMs_ = 0;
    static constexpr std::uint64_t kDoublePushMs = 300;

    // Values of the live engine as last read from the mirror, by descriptor index.
    const ParamMirror* mirror_ = nullptr;
    std::vector<float> values_;
    std::uint32_t mirrorPass_ = 0;
    unsigned mirrorHoldPolls_ = 0; // a patch is on its way: do not read back the old values
    unsigned quietPolls_ = 0;      // the panel itself just moved something: no CC overlay
    std::vector<Pending> pending_;

    PanelScreen screen_ = PanelScreen::Home;
    int cursor_ = 0;          // row cursor within the current screen
    int menuCursor_ = 0;      // highlighted Home menu entry (kept across visits)
    int soundPage_ = 0, soundSlot_ = -1;
    bool editing_ = false;    // editing a parameter (Macros or Sound)
    unsigned editIndex_ = 0;
    float editEntryValue_ = 0.0f; // value at edit entry, restored on Back
    float editValue_ = 0.0f;
    bool editEntryEdited_ = false;
    bool confirming_ = false, confirmYes_ = false; // Save: Replace / Delete

    std::function<void(const PanelCommand&)> commandSink_;

    bool clocked_ = false;
    std::uint64_t now_ = 0, lastActionMs_ = 0;
    KnobSpeed knob_;
    SpinJump spin_;
    int turn_ = 1;
    bool midiActivity_ = false;
    std::uint64_t midiOffMs_ = 0;
    std::string toast_;
    bool toastError_ = false;
    std::uint64_t toastOffMs_ = 0;
    int macroOverlay_ = -1;
    std::uint64_t overlayOffMs_ = 0;
    bool splash_ = false;
    std::string splashVersion_;
    std::uint64_t splashStart_ = 0, splashMs_ = 0;
    ScreenState screenState_ = ScreenState::Awake;

    float outLevel_ = 0.0f, outHold_ = 0.0f;
    std::uint64_t outMs_ = 0, outHoldMs_ = 0;
    ScopeTrace scope_;

    PanelTelemetry telemetry_;   // latest published snapshot (audio-owned data)
    std::array<std::uint8_t, kLoadHistory> loadHistory_{};
    unsigned shownLoad_ = 0;
    std::uint32_t xrunsSeen_ = 0;
    bool xrunAlert_ = false;
    std::uint64_t xrunOffMs_ = 0;
    int perfPage_ = 0;           // Performance: 0 overview, 1 details
    bool confirmingReset_ = false;
    bool resetPending_ = false;

    PanelSettings settings_;
    PanelSettings settingsEntry_;       // value at settings-edit entry (restored on Back)
    std::uint32_t settingsRevision_ = 1;
    bool settingsEditing_ = false;
    bool settingsSavePending_ = false;
    unsigned activeBlock_ = 256;
};

} // namespace zero::ui
