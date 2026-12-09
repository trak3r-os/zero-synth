#include "ui/panel_worker.h"

#include "ui/panel_view.h"

#include <chrono>
#include <cstdio>

namespace zero::ui {

void PanelWorker::setSettingsPath(const std::string& path) {
    settingsPath_ = path;
    if (path.empty()) return;
    PanelSettings s = model_.settings();
    if (loadPanelSettings(path, s)) model_.setSettings(s);
}

std::uint64_t PanelWorker::nowMs() const {
    if (clock_) return clock_();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool PanelWorker::start() {
    if (running_) return true;
    running_ = true;
    thread_ = std::thread([this] { run(); });
    return true;
}

void PanelWorker::stop() {
    if (!running_) return;
    running_ = false;
    if (thread_.joinable()) thread_.join();
}

void PanelWorker::redraw() {
    drawPanel(model_, display_);
    display_.flush(); // no-op returning false when headless
    dirty_ = false;
}

// Pushes the settings and the current brightness stage to the controller.
// The panel is never switched off: the deepest stage is contrast 0, which is
// still faintly readable. The display remembers its values, so unchanged ones
// cost no I2C traffic.
void PanelWorker::applyDisplay(ScreenState state) {
    const PanelSettings& s = model_.settings();
    display_.setPower(true); // also recovers a controller left in display-off
    display_.setFlip(s.flip);
    switch (state) {
    case ScreenState::Awake:
        display_.setContrast(contrastForPercent(s.brightness));
        break;
    case ScreenState::Dimmed:
        display_.setContrast(contrastForPercent(s.dimLevel));
        break;
    case ScreenState::Sleep:
        display_.setContrast(0);
        break;
    }
    if (state != applied_) {
        static const char* const kNames[] = {"awake", "dimmed", "sleep (minimum brightness)"};
        std::fprintf(stderr, "[zero-os] panel: screen %s (contrast 0x%02X)\n",
                     kNames[static_cast<int>(state)], display_.contrast());
    }
    applied_ = state;
}

void PanelWorker::setTelemetrySource(TelemetrySource source) {
    std::lock_guard<std::mutex> lock(telemetryMutex_);
    telemetrySource_ = std::move(source);
}

void PanelWorker::run() {
    std::uint32_t lastTelemetryGen = 0xFFFFFFFFu;
    std::uint32_t lastSettingsRev = 0; // forces the first apply
    unsigned lastCmdErrors = 0;
    idle_.activity(nowMs());
    while (running_) {
        const std::uint64_t now = nowMs();
        if (model_.applyPostedEngine()) dirty_ = true; // the host swapped the live engine
        if (model_.pollPending()) dirty_ = true;       // a confirmed macro value settled or expired
        PanelAction a;
        bool got = false;
        while (input_.pollAction(a)) {
            idle_.activity(now); // any input wakes the screen and is handled normally
            model_.handleAction(a);
            got = true;
        }
        model_.pollPreview(); // Preset screen: load the highlighted preset once the knob rests
        if (model_.consumeSettingsSave()) {
            if (!settingsPath_.empty() && !savePanelSettings(settingsPath_, model_.settings()))
                std::fprintf(stderr, "[zero-os] panel: could not save settings to %s\n",
                             settingsPath_.c_str());
            if (settingsListener_) settingsListener_(model_.settings());
        }
        // Idle policy and settings -> controller.
        const ScreenState state = idle_.update(now, model_.settings());
        if (model_.settingsRevision() != lastSettingsRev || state != applied_) {
            lastSettingsRev = model_.settingsRevision();
            applyDisplay(state);
            dirty_ = true;
        }
        if (display_.commandErrors() != lastCmdErrors) { // I2C command writes failing
            lastCmdErrors = display_.commandErrors();
            std::fprintf(stderr, "[zero-os] panel: %u OLED command write(s) failed\n", lastCmdErrors);
        }
        // Poll the live telemetry (about 5 Hz); the model only changes generation when it differs.
        if (now >= nextTelemetryMs_) {
            nextTelemetryMs_ = now + 200;
            PanelTelemetry fresh;
            bool have = false;
            {
                std::lock_guard<std::mutex> lock(telemetryMutex_);
                if (telemetrySource_) have = telemetrySource_(fresh, now);
            }
            if (have) model_.setTelemetry(fresh);
        }
        // New telemetry invalidates the performance rows even without input.
        bool telemetryNew = model_.telemetryGeneration() != lastTelemetryGen;
        if (telemetryNew) lastTelemetryGen = model_.telemetryGeneration();
        if (got || dirty_ || telemetryNew) redraw();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

} // namespace zero::ui
