#include "ui/panel_worker.h"

#include <chrono>

namespace zero::ui {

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
    display_.clear();
    auto lines = model_.renderLines();
    for (unsigned int row = 0; row < lines.size() && row < 8; ++row)
        display_.drawText(0, row * 8, lines[row]);
    display_.flush(); // no-op returning false when headless
    dirty_ = false;
}

void PanelWorker::run() {
    std::uint32_t lastTelemetryGen = 0xFFFFFFFFu;
    while (running_) {
        PanelAction a;
        bool got = false;
        while (input_.pollAction(a)) {
            model_.handleAction(a);
            got = true;
        }
        // New telemetry invalidates the performance rows even without input.
        bool telemetryNew = model_.telemetryGeneration() != lastTelemetryGen;
        if (telemetryNew) lastTelemetryGen = model_.telemetryGeneration();
        if (got || dirty_ || telemetryNew) redraw();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

} // namespace zero::ui
