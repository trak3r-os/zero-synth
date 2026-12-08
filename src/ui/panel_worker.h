// ZERO-OS — panel worker: ties PanelModel + PanelInputSource + Ssd1306Display
// on one dedicated UI thread. Never touches the audio thread: input events
// and parameter changes are consumed here and forwarded to the engine at
// the host's block boundary (the model applies them between blocks).
#pragma once

#include "ui/panel_input.h"
#include "ui/panel_model.h"
#include "ui/ssd1306.h"

#include <atomic>
#include <thread>

namespace zero::ui {

class PanelWorker {
public:
    PanelWorker(PanelModel& model, PanelInputSource& input, Ssd1306Display& display)
        : model_(model), input_(input), display_(display) {}

    // Returns false when no input source is live (headless host).
    bool start();
    void stop();
    bool running() const { return running_; }

private:
    void run();
    void redraw();

    PanelModel& model_;
    PanelInputSource& input_;
    Ssd1306Display& display_;
    std::atomic<bool> running_{false};
    std::thread thread_;
    bool dirty_ = true;
};

} // namespace zero::ui
