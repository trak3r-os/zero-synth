// ZERO-OS — ALSA real-time audio backend. Compiled only when libasound is
// available (ZERO_HAS_ALSA). Uses the simple `snd_pcm_*` API with mmap-free
// interleaved writes, 16-bit default, recoverable xruns, no allocations in
// the audio callback path (buffers preallocated in open()).
#pragma once

#include "audio/audio_backend.h"
#include "audio/scope_tap.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct _snd_pcm;

namespace zero {

class AlsaAudioBackend final : public AudioBackend {
public:
    AlsaAudioBackend() = default;
    ~AlsaAudioBackend() override;

    // device: ALSA PCM name, e.g. "default", "hw:0,0", "plughw:1,0".
    bool open(SynthEngine* engine, double sampleRate, unsigned int bufferFrames) override;
    bool openDevice(SynthEngine* engine, const std::string& device, double sampleRate,
                    unsigned int bufferFrames);
    void close() override;
    bool isOpen() const override { return pcm_ != nullptr; }

    void run() override;
    void stop() override;

    // True when run() obtained SCHED_FIFO for the audio thread.
    bool realtimeScheduling() const { return realtime_; }
    // Period (frames per block) the device actually accepted; 0 before open.
    unsigned int periodFrames() const { return bufferFrames_; }
    double sampleRate() const { return sampleRate_; } // negotiated rate of the open device
    const AudioBackendStats& stats() const override { return stats_; }
    bool readTelemetry(AudioTelemetrySnapshot& out) const override {
        out = telemetry_.read();
        return true;
    }
    std::string name() const override { return "alsa"; }

    // Decimated output and block peak for the panel (see scope_tap.h).
    ScopeTap& scope() { return scope_; }
    // Any thread: zero the xrun / late / clip counters at the next block.
    void requestCounterReset() { resetRequested_.store(true, std::memory_order_release); }

    static std::vector<std::string> enumerateDevices();

    // Called once per block at the top of the audio loop, on the audio
    // thread, before engine_->process(). The daemon uses it to drain the
    // bounded MIDI queue and apply events/preset changes at block boundaries.
    void setBlockHook(std::function<void()> hook) { blockHook_ = std::move(hook); }

    // Audio thread only, from the block hook: render this engine from the next
    // process() call on. The hook uses it after a LINK restore swapped the
    // engine; the host retires the old engine only after the swap is reported.
    void setEngine(SynthEngine* engine) { engine_ = engine; }

private:
    bool recover(int err);
    static constexpr unsigned int kMaxConsecutiveErrors = 50;
    bool realtime_ = false;
    unsigned long deviceBuffer_ = 0;
    unsigned int consecutiveErrors_ = 0;
    _snd_pcm* pcm_ = nullptr;
    SynthEngine* engine_ = nullptr;
    unsigned int bufferFrames_ = 256;
    double sampleRate_ = 48000.0;
    std::vector<float> left_, right_;
    std::vector<short> pcmBuf_;
    volatile bool running_ = false;
    AudioBackendStats stats_;
    LoadMeter meter_;                  // audio thread only
    AudioTelemetryChannel telemetry_;  // written by the audio thread, read by the panel
    ScopeTap scope_;                   // same
    std::atomic<bool> resetRequested_{false};
    std::function<void()> blockHook_;
};

} // namespace zero
