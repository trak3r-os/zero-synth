// ZERO-OS — panel telemetry snapshot (hardware-independent).
// The audio thread is the sole owner of the active synth and the mutable
// counters; it publishes this fixed-size record at a bounded cadence (5-10 Hz)
// through a preallocated slot. The control thread and the panel consume only
// this snapshot — never a live SynthEngine* — for the Home audio status and
// everything on the Performance screen. See docs/OLED_NAVIGATION_HANDOFF.md.
#pragma once

#include <cstdint>
#include <string>

namespace zero::ui {

enum class PanelAudioState : std::uint8_t {
    Offline, // no audio backend open / no USB host
    Waiting, // backend open, no valid measurement yet
    Active   // audio streaming and measuring
};

struct PanelTelemetry {
    std::uint32_t generation = 0; // bumped by the publisher on every snapshot
    bool valid = false;           // false until the first real measurement
    bool stale = false;           // retained past its validity window
    PanelAudioState state = PanelAudioState::Waiting;

    unsigned int voicesActive = 0;
    unsigned int voicesCap = 0;

    unsigned int renderLoadPercent = 0; // rolling average: block time / period
    float worstBlockMs = 0.0f;          // recent worst block
    float peakDbfs = 0.0f;              // output peak before the backend clamp
    bool hasSignal = false;             // false -> silent marker on the display

    std::uint32_t clips = 0;      // samples that hit the backend clamp
    std::uint32_t xruns = 0;      // ALSA underruns/overruns
    std::uint32_t lateBlocks = 0; // blocks whose render work exceeded the period

    std::uint32_t sampleRate = 0;
    std::uint32_t periodFrames = 0;
    std::uint32_t eventDrops = 0; // MIDI/panel ingress overflows
};

// Monochrome text cues for the audio status (docs/OLED_NAVIGATION_HANDOFF.md).
inline std::string audioStatusText(const PanelTelemetry& t) {
    if (t.state == PanelAudioState::Offline) return "OFFLINE";
    if (!t.valid) return "WAIT HOST";
    switch (t.state) {
    case PanelAudioState::Offline: return "OFFLINE";
    case PanelAudioState::Waiting: return "WAIT HOST";
    case PanelAudioState::Active: return t.xruns > 0 ? "XRUN" : "AUDIO OK";
    }
    return "WAIT HOST";
}

// Scripted telemetry sequence for zero-panel-sim and the panel tests: covers
// offline, idle, sustained chord, voice cap, clip, xrun, stale snapshot, reset.
inline constexpr unsigned int kScriptedTelemetryCount = 8;

inline const char* scriptedTelemetryName(unsigned int step) {
    switch (step % kScriptedTelemetryCount) {
    case 0: return "offline";
    case 1: return "idle";
    case 2: return "sustained chord";
    case 3: return "voice cap";
    case 4: return "clip";
    case 5: return "xrun";
    case 6: return "stale snapshot";
    default: return "reset";
    }
}

inline PanelTelemetry scriptedTelemetry(unsigned int step) {
    PanelTelemetry t;
    t.generation = step + 1;
    t.valid = true;
    t.state = PanelAudioState::Active;
    t.voicesCap = 6;
    t.sampleRate = 44100;
    t.periodFrames = 256;
    switch (step % kScriptedTelemetryCount) {
    case 0: // offline: no backend, no measurement yet
        t.state = PanelAudioState::Offline;
        t.valid = false;
        break;
    case 1: // idle: streaming, silence
        t.voicesActive = 0;
        t.renderLoadPercent = 4;
        t.worstBlockMs = 0.3f;
        t.hasSignal = false;
        break;
    case 2: // sustained chord: the handoff's reference frame
        t.voicesActive = 4;
        t.renderLoadPercent = 28;
        t.worstBlockMs = 1.8f;
        t.peakDbfs = -9.0f;
        t.hasSignal = true;
        break;
    case 3: // voice cap reached, render near the period budget
        t.voicesActive = 6;
        t.renderLoadPercent = 87;
        t.worstBlockMs = 4.9f;
        t.peakDbfs = -1.2f;
        t.hasSignal = true;
        break;
    case 4: // output clipping at the backend clamp
        t.voicesActive = 6;
        t.renderLoadPercent = 63;
        t.worstBlockMs = 3.1f;
        t.peakDbfs = 0.0f;
        t.hasSignal = true;
        t.clips = 128;
        break;
    case 5: // ALSA xruns plus late blocks
        t.voicesActive = 4;
        t.renderLoadPercent = 96;
        t.worstBlockMs = 5.6f;
        t.peakDbfs = -3.5f;
        t.hasSignal = true;
        t.xruns = 3;
        t.lateBlocks = 5;
        break;
    case 6: // stale snapshot, retained with a stale indication
        t.voicesActive = 4;
        t.renderLoadPercent = 28;
        t.worstBlockMs = 1.8f;
        t.peakDbfs = -9.0f;
        t.hasSignal = true;
        t.stale = true;
        break;
    default: // reset: counters zeroed after the audio owner acknowledged
        t.voicesActive = 4;
        t.renderLoadPercent = 28;
        t.worstBlockMs = 1.8f;
        t.peakDbfs = -9.0f;
        t.hasSignal = true;
        break;
    }
    return t;
}

} // namespace zero::ui
