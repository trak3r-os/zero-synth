// ZERO-OS — everything that crosses between the panel thread and the threads
// that own the live engine, in one place:
//
//   panel -> engine : parameter edits and whole patches (EngineCommandQueue)
//   engine -> panel : parameter values (ParamMirror), scope samples and output
//                     peak (ScopeTap, owned by the audio backend), MIDI activity
//
// Nothing here locks, and nothing allocates after construction, on any side.
#pragma once

#include "audio/scope_tap.h"
#include "core/engine_command_queue.h"
#include "core/param_mirror.h"
#include "ui/panel_live.h"
#include "ui/panel_model.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace zero {

class PanelChannel final : public ui::PanelLiveSource {
public:
    // Before the panel thread starts: `panel` sends its edits and presets here
    // and reads the engine's values from here. `selectEngine` gets the ENGINE
    // choices, which take another way (an engine must be built first).
    void attach(ui::PanelModel& panel, std::function<void(const std::string& engineId)> selectEngine) {
        panel_ = &panel;
        panel.setParamMirror(&mirror_);
        panel.setCommandSink([this, choose = std::move(selectEngine)](const ui::PanelCommand& cmd) {
            switch (cmd.type) {
            case ui::PanelCommand::Type::SetParam: commands_.setParameter(panel_->engine(), cmd.param, cmd.value); break;
            case ui::PanelCommand::Type::LoadPreset: if (cmd.patch) commands_.loadPatch(panel_->engine(), *cmd.patch); break;
            case ui::PanelCommand::Type::SelectEngine: choose(cmd.engineId); break;
            }
        });
    }

    // --- panel thread ------------------------------------------------------------

    void service() override {
        if (!panel_) return;
        commands_.retarget(panel_->engine()); // edits still waiting for a previous engine are void
        commands_.flush();
    }
    std::uint32_t midiEvents() override { return midi_.load(std::memory_order_relaxed); }
    float takePeak() override {
        ScopeTap* tap = tap_.load(std::memory_order_acquire);
        return tap ? tap->takePeak() : 0.0f;
    }
    void setScopeActive(bool active) override {
        ScopeTap* tap = tap_.load(std::memory_order_acquire);
        if (!tap) return;
        if (active && !tap->enabled()) { seen_ = tap->written(); fresh_ = false; }
        tap->enable(active);
    }
    bool readScope(float* left, float* right, unsigned n) override {
        ScopeTap* tap = tap_.load(std::memory_order_acquire);
        if (!tap) return false;
        const std::uint32_t written = tap->written();
        // After a pause the ring still ends in old samples: wait until the whole window is new.
        if (written - seen_ < (fresh_ ? 1u : n)) return false;
        if (!tap->read(left, right, n)) return false;
        seen_ = written;
        fresh_ = true;
        return true;
    }
    void resetCounters() override { resetCounters_.store(true, std::memory_order_release); }

    // --- control thread ------------------------------------------------------------

    void setScopeTap(ScopeTap* tap) { tap_.store(tap, std::memory_order_release); }
    void noteMidi() { midi_.fetch_add(1, std::memory_order_relaxed); }
    // While no audio thread runs the control thread stands in for it.
    void serviceStopped(SynthEngine& engine) {
        while (commands_.apply(engine) > 0) {}
        mirror_.publishAll(engine);
    }

    // --- audio thread --------------------------------------------------------------

    // At a block boundary, before MIDI events and process().
    void serviceBlock(SynthEngine& active, unsigned frames) {
        commands_.apply(active);
        mirror_.service(active, frames);
    }
    bool consumeCounterReset() {
        return resetCounters_.load(std::memory_order_relaxed) &&
               resetCounters_.exchange(false, std::memory_order_acquire);
    }

    // --- any thread ----------------------------------------------------------------

    std::uint32_t staleCommands() const { return commands_.staleCommands(); }

private:
    EngineCommandQueue commands_;
    ParamMirror mirror_;
    ui::PanelModel* panel_ = nullptr;
    std::atomic<ScopeTap*> tap_{nullptr};
    std::atomic<std::uint32_t> midi_{0};
    std::atomic<bool> resetCounters_{false};
    std::uint32_t seen_ = 0; // panel thread
    bool fresh_ = false;     // panel thread
};

} // namespace zero
