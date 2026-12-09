// ZERO-OS — turns the audio thread's published telemetry (audio layer) into the panel's snapshot
// (UI layer). Lives in the app layer so neither side depends on the other. Used from the panel
// thread only, a few times a second; it allocates nothing and never touches the audio thread.
#pragma once

#include "audio/audio_telemetry.h"
#include "ui/panel_telemetry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace zero {

class TelemetryBridge {
public:
    // No new publication for this long -> the snapshot is flagged stale (audio loop stuck/stopped).
    static constexpr std::uint64_t kStaleMs = 1000;

    // `eventOverflow`: the MIDI queue's overflow latch (the queue keeps no count, so DROPS shows
    // 1 = "at least one"). The returned generation only changes when something shown changed, so
    // the panel is not redrawn (I2C traffic) for identical values.
    ui::PanelTelemetry convert(const AudioTelemetrySnapshot& s, std::uint64_t nowMs, bool eventOverflow) {
        ui::PanelTelemetry t;
        t.eventDrops = eventOverflow ? 1u : 0u;
        if (s.publishCount == 0) { // nothing measured yet (backend closed or just opened)
            t.state = ui::PanelAudioState::Waiting;
            t.valid = false;
            lastCount_ = 0;
        } else {
            if (s.publishCount != lastCount_) {
                lastCount_ = s.publishCount;
                lastChangeMs_ = nowMs;
            }
            t.state = ui::PanelAudioState::Active;
            t.valid = true;
            t.stale = nowMs >= lastChangeMs_ && nowMs - lastChangeMs_ > kStaleMs;
            t.voicesActive = s.voicesActive;
            t.voicesCap = s.voicesCap;
            t.renderLoadPercent = static_cast<unsigned int>(
                std::clamp(std::lround(s.loadPercent), 0L, 999L));
            t.worstBlockMs = s.worstBlockMs;
            t.peakDbfs = s.peakDbfs;
            t.hasSignal = s.hasSignal;
            t.clips = s.clips;
            t.xruns = s.xruns;
            t.lateBlocks = s.lateBlocks;
            t.sampleRate = s.sampleRate;
            t.periodFrames = s.periodFrames;
        }
        if (!haveLast_ || differs(t, last_)) ++generation_;
        t.generation = generation_;
        last_ = t;
        haveLast_ = true;
        return t;
    }

private:
    static bool differs(const ui::PanelTelemetry& a, const ui::PanelTelemetry& b) {
        return a.valid != b.valid || a.stale != b.stale || a.state != b.state ||
               a.voicesActive != b.voicesActive || a.voicesCap != b.voicesCap ||
               a.renderLoadPercent != b.renderLoadPercent ||
               std::lround(a.worstBlockMs * 10.0f) != std::lround(b.worstBlockMs * 10.0f) ||
               std::lround(a.peakDbfs) != std::lround(b.peakDbfs) || a.hasSignal != b.hasSignal ||
               a.clips != b.clips || a.xruns != b.xruns || a.lateBlocks != b.lateBlocks ||
               a.sampleRate != b.sampleRate || a.periodFrames != b.periodFrames ||
               a.eventDrops != b.eventDrops;
    }

    ui::PanelTelemetry last_;
    bool haveLast_ = false;
    std::uint32_t generation_ = 0;
    std::uint32_t lastCount_ = 0;
    std::uint64_t lastChangeMs_ = 0;
};

} // namespace zero
