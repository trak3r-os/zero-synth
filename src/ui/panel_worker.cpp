#include "ui/panel_worker.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace zero::ui {

namespace {
// Only the calling thread: on Linux "nice" is a per-thread value. Raising it needs no privileges.
void lowerThreadPriority() {
#ifdef __linux__
    if (::setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), 10) != 0)
        std::perror("[zero-os] panel: setpriority");
#endif
}
} // namespace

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

std::uint64_t PanelWorker::frameInterval(ScreenState state) const {
    const std::uint64_t wanted = motion_ == PanelView::Motion::Smooth ? kSmoothFrameMs
                                 : model_.saverActive()               ? kSaverFrameMs
                                 : state == ScreenState::Dimmed       ? kDimmedFrameMs
                                                                      : kFrameMs;
    // A lasting animation gets a third of the thread's time on the bus, a short one two thirds.
    return std::max(wanted, motion_ == PanelView::Motion::Smooth ? flushMs_ * 3 / 2 : flushMs_ * 3);
}

void PanelWorker::redraw(std::uint64_t now) {
    motion_ = view_.draw(model_, display_);
    dirty_ = false;
    frames_.fetch_add(1, std::memory_order_relaxed);
    flushDisplay(now);
    nextFrameMs_ = now + frameInterval(model_.screenState());
}

void PanelWorker::flushDisplay(std::uint64_t now) {
    const std::uint64_t before = nowMs(), sent = display_.bytesSent();
    const bool ok = display_.flush();
    flushMs_ = nowMs() - before;
    busMs_ += static_cast<float>(flushMs_);
    busBytes_ += static_cast<float>(display_.bytesSent() - sent);
    if (busBytes_ > 700.0f) { // enough traffic to know how long a whole frame (1.1 KB) takes
        view_.setTransitions(busMs_ * 1100.0f / busBytes_ <= kSlowBusMs);
        if (busBytes_ > 6000.0f) { busMs_ *= 0.5f; busBytes_ *= 0.5f; }
    }
    const bool failed = !ok && display_.connected(); // a loose wire; headless is not an error
    if (failed != displayLost_)
        std::fprintf(stderr, failed ? "[zero-os] panel: OLED does not answer, retrying\n"
                                    : "[zero-os] panel: OLED answers again\n");
    displayLost_ = failed;
    if (failed) { // do not hammer the bus; the next attempt initializes it and sends a whole frame
        retryMs_ = now + 500;
        dirty_ = true;
    }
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

// Everything that moves without being touched: scope, output meter, scrolling
// text, animations, screensaver. Marks the frame dirty when the next picture
// is due.
void PanelWorker::animate(std::uint64_t now, ScreenState state) {
    const bool saver = model_.saverActive();
    const bool scoped = saver || (model_.screen() == PanelScreen::Home && !model_.splashActive() && state != ScreenState::Sleep);
    if (live_) live_->setScopeActive(scoped);
    if (now < nextFrameMs_) return;
    nextFrameMs_ = now + frameInterval(state);
    if (state == ScreenState::Sleep) return;
    if (scoped && live_) {
        const bool wasMoving = model_.scope().live || model_.outputHold() > 0.0f;
        model_.feedOutput(live_->takePeak());
        const ScopeMode mode = saver ? ScopeMode::Line : model_.settings().scope;
        if (mode != scopeMode_) {
            scopeMode_ = mode;
            scope_.clear();
        }
        if (live_->readScope(left_.data(), right_.data(), ScopeView::kSamples)) {
            const float dt = static_cast<float>(std::min<std::uint64_t>(now - scopeMs_, 250));
            scopeMs_ = now;
            scopeMisses_ = 0;
            model_.setScope(scope_.update(mode, left_.data(), right_.data(), dt));
        } else if (++scopeMisses_ == 4) { // nothing is being played out any more
            scope_.clear();
            model_.setScope(scope_.trace());
        }
        // One more frame after the last movement draws the resting line.
        if (wasMoving || model_.scope().live || model_.outputHold() > 0.0f) dirty_ = true;
    }
    if (motion_ != PanelView::Motion::Still) dirty_ = true;
}

void PanelWorker::step() {
    const std::uint64_t now = nowMs();
    if (!started_) {
        started_ = true;
        idle_.activity(now);
        if (live_) lastMidi_ = live_->midiEvents();
    }
    if (live_) {
        live_->service();
        const std::uint32_t midi = live_->midiEvents();
        if (midi != lastMidi_) {
            lastMidi_ = midi;
            if (!model_.midiActivity()) dirty_ = true;
            model_.noteMidiActivity();
        }
    }
    if (model_.applyPostedEngine()) dirty_ = true; // the host swapped the live engine
    if (model_.tick(now)) dirty_ = true;           // a message, an overlay or the splash ran out
    if (model_.pollMirror()) dirty_ = true;        // values changed by CC or a LINK restore
    if (model_.pollPending()) dirty_ = true;       // an edit arrived or expired
    PanelAction a;
    while (input_.pollAction(a)) {
        idle_.activity(now); // any input wakes the screen and is handled normally
        model_.handleAction(a);
        dirty_ = true;
    }
    const bool waiting = model_.previewWaiting();
    model_.pollPreview(); // Preset screen: load the highlighted preset once the knob rests
    if (waiting && !model_.previewWaiting()) dirty_ = true;
    if (model_.consumeSettingsSave()) {
        if (!settingsPath_.empty() && !savePanelSettings(settingsPath_, model_.settings()))
            std::fprintf(stderr, "[zero-os] panel: could not save settings to %s\n", settingsPath_.c_str());
        if (settingsListener_) settingsListener_(model_.settings());
    }
    if (live_ && model_.consumeResetRequest()) live_->resetCounters();
    if (model_.working()) {
        const bool rolling = model_.rolling();
        if (model_.work(kSliceMs)) dirty_ = true;
        if (model_.rolling() && !rolling) dirty_ = true;
    }

    // Idle policy and settings -> controller.
    const ScreenState state = idle_.update(now, model_.settings());
    if (model_.settingsRevision() != lastSettingsRev_ || state != applied_) {
        lastSettingsRev_ = model_.settingsRevision();
        model_.setScreenState(state);
        applyDisplay(state);
        dirty_ = true;
    }
    if (state == ScreenState::Sleep && model_.saverStep() != lastSaverStep_) {
        lastSaverStep_ = model_.saverStep();
        dirty_ = true;
    }
    if (display_.commandErrors() != lastCmdErrors_) { // I2C command writes failing
        lastCmdErrors_ = display_.commandErrors();
        std::fprintf(stderr, "[zero-os] panel: %u OLED command write(s) failed\n", lastCmdErrors_);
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
        if (have) {
            model_.setTelemetry(fresh);
            model_.sampleLoad();
            if (model_.screen() == PanelScreen::Performance) dirty_ = true; // the load graph moves on
        }
    }
    if (model_.telemetryGeneration() != lastTelemetryGen_) {
        lastTelemetryGen_ = model_.telemetryGeneration();
        if (model_.screen() == PanelScreen::Home) dirty_ = true;
    }

    animate(now, state);
    if (now >= nextRefreshMs_) {
        nextRefreshMs_ = now + 2000;
        display_.refreshPage(refreshPage_++);
        if (!dirty_ && display_.connected()) flushDisplay(now);
    }
    if (dirty_ && now >= retryMs_) redraw(now);
}

void PanelWorker::run() {
    lowerThreadPriority();
    while (running_) {
        step();
        // Between the slices of a slow job only a short breath, so that input is still seen at once.
        const bool busy = model_.working(), smooth = motion_ == PanelView::Motion::Smooth;
        std::this_thread::sleep_for(std::chrono::milliseconds(busy ? 3u : smooth ? kLoopMs / 2 : kLoopMs));
    }
    if (live_) live_->setScopeActive(false);
}

} // namespace zero::ui
