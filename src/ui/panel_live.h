// ZERO-OS — what the panel worker needs from whoever renders the audio, as an
// interface, so the UI layer knows nothing about backends or queues. The
// daemon implements it with app/panel_channel.h, tests with a fake. Every
// method is called from the panel thread and must not block.
#pragma once

#include <cstdint>

namespace zero::ui {

class PanelLiveSource {
public:
    virtual ~PanelLiveSource() = default;
    // Once per worker loop (20 ms): send on whatever could not be sent before.
    virtual void service() = 0;
    // Running count of received MIDI events; a change lights the MIDI lamp.
    virtual std::uint32_t midiEvents() = 0;
    // Linear output peak since the previous call, 0 while nothing plays.
    virtual float takePeak() = 0;
    // The scope is on screen (true) or not: nothing is recorded in between.
    virtual void setScopeActive(bool active) = 0;
    // The newest `n` output samples of both channels, oldest first. False when
    // there is nothing new since the previous call.
    virtual bool readScope(float* left, float* right, unsigned n) = 0;
    // Performance > RESET COUNTERS was confirmed.
    virtual void resetCounters() = 0;
};

} // namespace zero::ui
