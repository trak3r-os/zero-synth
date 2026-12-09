// ZERO-OS — audio backend interface.
// Implementations: OfflineAudioBackend (render to WAV), AlsaAudioBackend
// (real-time, built only when libasound is available), DummyAudioBackend
// (no-op, for tests and hosts without audio).
#pragma once

#include "audio/audio_telemetry.h"

#include <string>

namespace zero {

class SynthEngine; // fwd

struct AudioBackendStats {
    unsigned long framesRendered = 0;
    unsigned long xruns = 0;        // underruns/overruns recovered
    unsigned int clipCount = 0;      // samples that hit the safety limiter
    float peakLevel = 0.0f;          // max |sample| seen at the output
    double cpuLoadPercent = 0.0;     // measured by the backend
    double maxBlockSeconds = 0.0;    // worst observed block processing time
};

class AudioBackend {
public:
    virtual ~AudioBackend() = default;

    // Configure with the engine to render. sampleRate in Hz, bufferFrames per block.
    virtual bool open(SynthEngine* engine, double sampleRate, unsigned int bufferFrames) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    // Run the audio loop. runForFrames() variants are for offline/testing;
    // run() blocks in real-time backends until stopped.
    virtual void run() = 0;
    virtual void stop() = 0;

    virtual const AudioBackendStats& stats() const = 0;
    // Latest telemetry published by the audio loop (see audio_telemetry.h). Safe to call from any
    // thread while the loop runs. False when the backend publishes none.
    virtual bool readTelemetry(AudioTelemetrySnapshot& out) const { (void)out; return false; }
    virtual std::string name() const = 0;
};

} // namespace zero
