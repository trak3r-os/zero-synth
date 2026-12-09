// ZERO-OS — offline audio backend: renders the engine block by block into a
// WAV file. No real-time constraints; used for tests, demos and regression
// WAV generation. This is the "audio offline para pruebas" path.
#pragma once

#include "audio/audio_backend.h"
#include "audio/wav_writer.h"
#include "core/midi_event.h"

#include <string>
#include <utility>
#include <vector>

namespace zero {

class OfflineAudioBackend final : public AudioBackend {
public:
    // Renders `engine` for `seconds` at sampleRate into `wavPath`.
    bool renderToFile(SynthEngine* engine, double sampleRate, unsigned int bufferFrames, double seconds,
                      const std::string& wavPath);

    // Same, but dispatches MIDI events at absolute frame positions. Events
    // fire AFTER initialize()/open(), so a note scheduled at frame 0 is not
    // wiped by engine setup. Events must be sorted by frame.
    bool renderToFile(SynthEngine* engine, double sampleRate, unsigned int bufferFrames, double seconds,
                      const std::string& wavPath,
                      const std::vector<std::pair<unsigned long, MidiEvent>>& events);

    bool open(SynthEngine* engine, double sampleRate, unsigned int bufferFrames) override;
    void close() override;
    bool isOpen() const override { return engine_ != nullptr; }
    void run() override;  // renders remaining queued frames (offline)
    void stop() override;

    // Render exactly `frames` frames in blocks of bufferFrames_.
    void renderFrames(unsigned long frames);

    const AudioBackendStats& stats() const override { return stats_; }
    bool readTelemetry(AudioTelemetrySnapshot& out) const override {
        out = telemetry_.read();
        return true;
    }
    std::string name() const override { return "offline"; }

private:
    SynthEngine* engine_ = nullptr;
    double sampleRate_ = 48000.0;
    unsigned int bufferFrames_ = 256;
    LoadMeter meter_;
    AudioTelemetryChannel telemetry_;
    std::vector<float> left_, right_;
    AudioBackendStats stats_;
};

} // namespace zero
