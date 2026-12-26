// ZERO-OS — panel worker: ties PanelModel + PanelInputSource + Ssd1306Display
// on one dedicated UI thread. Never touches the audio thread: input events
// and parameter changes are consumed here and forwarded to the engine at
// the host's block boundary (the model applies them between blocks).
//
// The Pi Zero has one core, so the panel is built to stay out of the way:
//   - the thread runs at nice +10 (audio is SCHED_FIFO, MIDI is normal), so a
//     redraw never delays anything that can be heard;
//   - it draws only when the picture changed: at up to 16 frames per second
//     while the scope shows sound, 25 while something is on its way across the
//     screen (a page slide lasts 0.14 s), 10 for the screensaver. In silence, on
//     a still screen, nothing is drawn or sent at all;
//   - only the changed parts of a frame go over I2C (Ssd1306Display::flush). On
//     a bus too slow for moving pages (the Pi's default 100 kHz) they change
//     without an animation;
//   - slow jobs (reading a preset bank, rolling a random sound) run in slices
//     between two frames, after the input of that round was handled.
//
// The worker also owns the display's brightness policy: settings changes are
// pushed to the controller (contrast, orientation), and the idle timer dims
// the panel and then drops it to minimum brightness. It is never switched off;
// any input restores the full brightness and is handled normally.
#pragma once

#include "ui/panel_input.h"
#include "ui/panel_live.h"
#include "ui/panel_model.h"
#include "ui/panel_settings.h"
#include "ui/panel_view.h"
#include "ui/scope_view.h"
#include "ui/ssd1306.h"

#include <array>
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

    // Scope, output meter, MIDI lamp and counter reset. Optional; set before start().
    void setLiveSource(PanelLiveSource* live) { live_ = live; }

    // Called from the panel thread each time the user confirms a setting (after the file was written, or
    // without a file when no path is set). The daemon uses it to apply the audio period; it must not block
    // and runs on the panel thread, never the audio thread. Set before start().
    using SettingsListener = std::function<void(const PanelSettings&)>;
    void setSettingsListener(SettingsListener listener) { settingsListener_ = std::move(listener); }

    // Returns false when no input source is live (headless host).
    bool start();
    void stop();
    bool running() const { return running_; }

    // One iteration of the loop without the sleep. The thread calls it every
    // kLoopMs; tests call it directly with their own clock.
    void step();
    static constexpr unsigned kLoopMs = 20;
    static constexpr unsigned kFrameMs = 60;        // scope and scrolling text: about 16 fps
    static constexpr unsigned kSmoothFrameMs = 40;  // movement: 25 fps
    static constexpr unsigned kSaverFrameMs = 100;
    static constexpr unsigned kDimmedFrameMs = 180;
    static constexpr float kSlowBusMs = 55.0f;      // a whole frame takes longer: no moving pages
    static constexpr float kSliceMs = 14.0f;        // of a slow job per round
    unsigned framesDrawn() const { return frames_.load(std::memory_order_relaxed); }

private:
    void run();
    void redraw(std::uint64_t now);
    void flushDisplay(std::uint64_t now);
    void animate(std::uint64_t now, ScreenState state);
    void applyDisplay(ScreenState state);
    std::uint64_t frameInterval(ScreenState state) const;
    std::uint64_t nowMs() const;

    PanelModel& model_;
    PanelInputSource& input_;
    Ssd1306Display& display_;
    PanelLiveSource* live_ = nullptr;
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

    // Loop state
    bool started_ = false;
    std::uint32_t lastTelemetryGen_ = 0xFFFFFFFFu;
    std::uint32_t lastSettingsRev_ = 0; // forces the first apply
    unsigned lastCmdErrors_ = 0;
    std::uint32_t lastMidi_ = 0;
    unsigned lastSaverStep_ = 0;
    std::uint64_t nextFrameMs_ = 0;   // animation
    std::uint64_t flushMs_ = 0;       // how long the last flush kept the bus busy
    std::uint64_t retryMs_ = 0;       // after a failed flush
    bool displayLost_ = false;
    std::uint64_t nextRefreshMs_ = 0; // slow rewrite, one page at a time
    unsigned refreshPage_ = 0;
    PanelView view_;
    PanelView::Motion motion_ = PanelView::Motion::Still; // what the last frame asked for
    float busMs_ = 0.0f, busBytes_ = 0.0f;                // recent traffic, for the speed of the bus
    ScopeMode scopeMode_ = ScopeMode::Line;
    std::uint64_t scopeMs_ = 0;
    unsigned scopeMisses_ = 0;
    ScopeView scope_;
    std::array<float, ScopeView::kSamples> left_{}, right_{};
    std::atomic<unsigned> frames_{0};
};

} // namespace zero::ui
