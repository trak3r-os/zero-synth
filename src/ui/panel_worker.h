// ZERO-OS — panel worker: ties PanelModel + PanelInputSource + Ssd1306Display
// on one dedicated UI thread. Never touches the audio thread: input events
// and parameter changes are consumed here and forwarded to the engine at
// the host's block boundary (the model applies them between blocks).
//
// The worker also owns the display's brightness policy: settings changes are
// pushed to the controller (contrast, orientation), and the idle timer dims
// the panel and then drops it to minimum brightness. It is never switched off;
// any input restores the full brightness and is handled normally.
#pragma once

#include "ui/panel_input.h"
#include "ui/panel_model.h"
#include "ui/panel_settings.h"
#include "ui/ssd1306.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace zero::ui {

class PanelWorker {
public:
    PanelWorker(PanelModel& model, PanelInputSource& input, Ssd1306Display& display)
        : model_(model), input_(input), display_(display) {}

    // Optional persistence: loads the file now (call before start()) and
    // saves whenever the user confirms a setting. Empty path = no persistence.
    void setSettingsPath(const std::string& path);
    // Test hook: replaces the monotonic millisecond clock.
    void setClock(std::function<std::uint64_t()> clock) { clock_ = std::move(clock); }

    // Live telemetry for the Home/Performance screens. The worker polls `source` from its own
    // thread about 5 times a second (never the audio thread) and hands the result to the model;
    // the source returns false when it has nothing new. Safe to set while the worker runs.
    using TelemetrySource = std::function<bool(PanelTelemetry&, std::uint64_t nowMs)>;
    void setTelemetrySource(TelemetrySource source);

    // Called from the panel thread each time the user confirms a setting (after the file was written, or
    // without a file when no path is set). The daemon uses it to apply the audio period; it must not block
    // and runs on the panel thread, never the audio thread. Set before start().
    using SettingsListener = std::function<void(const PanelSettings&)>;
    void setSettingsListener(SettingsListener listener) { settingsListener_ = std::move(listener); }

    // Returns false when no input source is live (headless host).
    bool start();
    void stop();
    bool running() const { return running_; }

private:
    void run();
    void redraw();
    void applyDisplay(ScreenState state);
    std::uint64_t nowMs() const;

    PanelModel& model_;
    PanelInputSource& input_;
    Ssd1306Display& display_;
    std::atomic<bool> running_{false};
    std::thread thread_;
    bool dirty_ = true;
    std::string settingsPath_;
    std::function<std::uint64_t()> clock_;
    std::mutex telemetryMutex_;
    TelemetrySource telemetrySource_;
    SettingsListener settingsListener_;
    std::uint64_t nextTelemetryMs_ = 0;
    IdleTimer idle_;
    ScreenState applied_ = ScreenState::Awake;
};

} // namespace zero::ui
