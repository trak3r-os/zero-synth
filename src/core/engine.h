// ZERO-OS — Engine SDK interface.
// Every synthesis engine implements SynthEngine. Engines are hardware-agnostic:
// they only see sample rate, block size, normalized parameters and MIDI events.
//
// External plugins use a versioned C ABI (see sdk/); this C++ interface is for
// engines compiled together with the core (static engines, first generation).
#pragma once

#include "core/midi_event.h"
#include "core/parameter.h"

#include <cstdint>
#include <string>
#include <vector>

namespace zero {

enum class EngineCategory : std::uint8_t {
    Oscillator,
    VirtualAnalog,
    FM,
    Wavetable,
    Chiptune,
    Drums,
    Physical,
    Sampler,
    Other,
    Simulation // machines, creatures, weather... things that are not instruments
};

struct EngineInfo {
    std::string id;        // stable id, e.g. "sine", "virtual_analog"
    std::string name;      // display name
    std::string version;
    std::string author;
    std::string license;
    EngineCategory category = EngineCategory::Other;
    unsigned int maxVoices = 1;
    double minSampleRate = 8000.0;
    double maxSampleRate = 96000.0;
    std::string tagline = {}; // one line for the engine browser, at most 21 characters
};

class SynthEngine {
public:
    virtual ~SynthEngine() = default;

    // Called once before any audio. Must not allocate per-block afterwards.
    virtual bool initialize(double sampleRate, unsigned int maxBlockSize) = 0;

    // Stop all sound immediately (panic).
    virtual void reset() = 0;

    // Timed note events. sampleOffset is relative to the next process() block.
    virtual void noteOn(int note, float velocity, std::uint32_t sampleOffset = 0) = 0;
    virtual void noteOff(int note, std::uint32_t sampleOffset = 0) = 0;

    // Full MIDI event stream (CC, pitch bend, clock...). sampleOffset relative
    // to the next process() block.
    virtual void handleEvent(const MidiEvent& event) = 0;

    // Normalized parameter change, applied at the next block boundary.
    virtual void setParameter(ParameterId id, float normalizedValue) = 0;
    virtual float getParameter(ParameterId id) const = 0;

    // Parameter descriptors define the dynamic UI, MIDI map and presets.
    virtual const std::vector<ParameterDescriptor>& parameterDescriptors() const = 0;

    virtual const EngineInfo& info() const = 0;

    // Render one block. left/right are preallocated, non-null, frames long.
    // Must be real-time safe: no allocation, no I/O, no blocking.
    virtual void process(float* left, float* right, unsigned int frames) = 0;

    // Voices currently sounding (for UI / CPU load policy).
    virtual unsigned int activeVoiceCount() const = 0;
};

} // namespace zero
