#include "audio/offline_backend.h"

#include "core/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace zero {

bool OfflineAudioBackend::open(SynthEngine* engine, double sampleRate, unsigned int bufferFrames) {
    engine_ = engine;
    sampleRate_ = sampleRate;
    bufferFrames_ = bufferFrames > 0 ? bufferFrames : 256;
    left_.assign(bufferFrames_, 0.0f);
    right_.assign(bufferFrames_, 0.0f);
    stats_ = AudioBackendStats{};
    meter_.configure(sampleRate_, bufferFrames_);
    telemetry_.reset();
    return engine_ != nullptr;
}

void OfflineAudioBackend::close() { engine_ = nullptr; }

void OfflineAudioBackend::renderFrames(unsigned long frames) {
    if (!engine_) return;
    unsigned long done = 0;
    while (done < frames) {
        unsigned int block = static_cast<unsigned int>(
            std::min<unsigned long>(bufferFrames_, frames - done));
        std::fill(left_.begin(), left_.end(), 0.0f);
        std::fill(right_.begin(), right_.end(), 0.0f);

        auto t0 = std::chrono::steady_clock::now();
        engine_->process(left_.data(), right_.data(), block);
        auto t1 = std::chrono::steady_clock::now();
        double secs = std::chrono::duration<double>(t1 - t0).count();
        if (secs > stats_.maxBlockSeconds) stats_.maxBlockSeconds = secs;

        // Safety limiter + clip counter (also exercised offline).
        float blockPeak = 0.0f;
        for (unsigned int i = 0; i < block; ++i) {
            for (float* p : {&left_[i], &right_[i]}) {
                blockPeak = std::max(blockPeak, std::fabs(*p));
                stats_.peakLevel = std::max(stats_.peakLevel, std::fabs(*p));
                if (*p > 1.0f) { *p = 1.0f; ++stats_.clipCount; }
                else if (*p < -1.0f) { *p = -1.0f; ++stats_.clipCount; }
                if (std::isnan(*p) || std::isinf(*p)) { *p = 0.0f; ++stats_.clipCount; }
            }
        }

        if (meter_.addBlock(secs, blockPeak)) {
            telemetry_.publish(makeTelemetrySnapshot(
                meter_, engine_->activeVoiceCount(), engine_->info().maxVoices, stats_.clipCount,
                static_cast<std::uint32_t>(stats_.xruns), static_cast<std::uint32_t>(sampleRate_),
                bufferFrames_));
        }

        stats_.framesRendered += block;
        done += block;
    }
}

bool OfflineAudioBackend::renderToFile(SynthEngine* engine, double sampleRate, unsigned int bufferFrames,
                                       double seconds, const std::string& wavPath) {
    return renderToFile(engine, sampleRate, bufferFrames, seconds, wavPath, {});
}

bool OfflineAudioBackend::renderToFile(SynthEngine* engine, double sampleRate, unsigned int bufferFrames,
                                       double seconds, const std::string& wavPath,
                                       const std::vector<std::pair<unsigned long, MidiEvent>>& events) {
    if (!engine) return false;
    // Engine setup happens BEFORE any scheduled event fires, so a note-on at
    // frame 0 survives initialization (the old silent-smoke bug).
    if (!engine->initialize(sampleRate, bufferFrames)) return false;
    if (!open(engine, sampleRate, bufferFrames)) return false;

    unsigned long total = static_cast<unsigned long>(seconds * sampleRate);
    WavWriter wav;
    if (!wav.open(wavPath, static_cast<unsigned int>(sampleRate), 2, 16)) {
        close();
        return false;
    }

    std::vector<float> interleaved(bufferFrames * 2);
    unsigned long done = 0;
    std::size_t nextEvent = 0;
    while (done < total) {
        // Dispatch every event due at or before the current frame.
        while (nextEvent < events.size() && events[nextEvent].first <= done)
            engine->handleEvent(events[nextEvent++].second);

        unsigned int block = static_cast<unsigned int>(std::min<unsigned long>(bufferFrames, total - done));
        std::fill(left_.begin(), left_.end(), 0.0f);
        std::fill(right_.begin(), right_.end(), 0.0f);
        engine->process(left_.data(), right_.data(), block);
        for (unsigned int i = 0; i < block; ++i) {
            float l = std::clamp(left_[i], -1.0f, 1.0f);
            float r = std::clamp(right_[i], -1.0f, 1.0f);
            stats_.peakLevel = std::max(stats_.peakLevel, std::max(std::fabs(l), std::fabs(r)));
            interleaved[2 * i] = l;
            interleaved[2 * i + 1] = r;
        }
        wav.write(interleaved.data(), block);
        stats_.framesRendered += block;
        done += block;
    }
    wav.close();
    close();
    return true;
}

void OfflineAudioBackend::run() {}
void OfflineAudioBackend::stop() {}

} // namespace zero
