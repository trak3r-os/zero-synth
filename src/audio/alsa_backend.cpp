// Compiled only when ZERO_HAS_ALSA is defined (libasound present).
#include "audio/alsa_backend.h"

#ifdef ZERO_HAS_ALSA

#include "core/engine.h"
#include "core/fp_mode.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <pthread.h>
#include <sched.h>
#include <thread>

namespace zero {

std::vector<std::string> AlsaAudioBackend::enumerateDevices() {
    std::vector<std::string> out;
    void** hints = nullptr;
    if (snd_device_name_hint(-1, "pcm", &hints) < 0) return out;
    for (void** h = hints; *h; ++h) {
        char* name = snd_device_name_get_hint(*h, "NAME");
        char* desc = snd_device_name_get_hint(*h, "DESC");
        if (name) {
            out.push_back(std::string(name) + (desc ? std::string(" — ") + desc : ""));
            free(name);
        }
        if (desc) free(desc);
    }
    snd_device_name_free_hint(hints);
    return out;
}

AlsaAudioBackend::~AlsaAudioBackend() { close(); }

bool AlsaAudioBackend::open(SynthEngine* engine, double sampleRate, unsigned int bufferFrames) {
    return openDevice(engine, "default", sampleRate, bufferFrames);
}

bool AlsaAudioBackend::openDevice(SynthEngine* engine, const std::string& device, double sampleRate,
                                  unsigned int bufferFrames) {
    close();
    if (!engine) return false;

    int err = snd_pcm_open(&pcm_, device.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) return false;

    snd_pcm_hw_params_t* hw = nullptr;
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(pcm_, hw);
    // Require interleaved stereo S16_LE — the UAC2 gadget profile is stereo
    // 16-bit; anything else is a setup failure, not a silent fallback.
    if (snd_pcm_hw_params_set_access(pcm_, hw, SND_PCM_ACCESS_RW_INTERLEAVED) < 0 ||
        snd_pcm_hw_params_set_format(pcm_, hw, SND_PCM_FORMAT_S16_LE) < 0 ||
        snd_pcm_hw_params_set_channels(pcm_, hw, 2) < 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }
    unsigned int rate = static_cast<unsigned int>(sampleRate);
    if (snd_pcm_hw_params_set_rate_near(pcm_, hw, &rate, nullptr) < 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }
    snd_pcm_uframes_t period = bufferFrames;
    // Bound the device buffer to a few periods. Without this some drivers
    // (ALSA Loopback: 262144 frames, ~6 s) pick their maximum, and a
    // blocking writer then runs seconds ahead of the audio — MIDI would
    // sound that much later.
    snd_pcm_uframes_t buffer = period * 4;
    if (snd_pcm_hw_params_set_period_size_near(pcm_, hw, &period, nullptr) < 0 ||
        snd_pcm_hw_params_set_buffer_size_near(pcm_, hw, &buffer) < 0 ||
        snd_pcm_hw_params(pcm_, hw) < 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }
    {
        // Same scheme as the rpi-audio host bridge: a bounded buffer, a stream
        // that an underrun never stops (stop_threshold = boundary) and that
        // plays silence while dry (silence fill), so a late block is a counted
        // glitch, not an EPIPE storm. Start once two periods are queued.
        snd_pcm_sw_params_t* sw = nullptr;
        snd_pcm_sw_params_alloca(&sw);
        snd_pcm_uframes_t boundary = 0;
        if (snd_pcm_sw_params_current(pcm_, sw) < 0 ||
            snd_pcm_sw_params_get_boundary(sw, &boundary) < 0 ||
            snd_pcm_sw_params_set_start_threshold(pcm_, sw, period * 2) < 0 ||
            snd_pcm_sw_params_set_stop_threshold(pcm_, sw, boundary) < 0 ||
            snd_pcm_sw_params_set_avail_min(pcm_, sw, period) < 0 ||
            snd_pcm_sw_params_set_silence_threshold(pcm_, sw, 0) < 0 ||
            snd_pcm_sw_params_set_silence_size(pcm_, sw, boundary) < 0 ||
            snd_pcm_sw_params(pcm_, sw) < 0) {
            snd_pcm_close(pcm_);
            pcm_ = nullptr;
            return false;
        }
    }
    // Read back the *accepted* values; the DSP engine must initialize with
    // the negotiated rate, not the requested one.
    snd_pcm_uframes_t acceptedPeriod = 0;
    unsigned int acceptedRate = 0;
    unsigned int acceptedChannels = 0;
    snd_pcm_uframes_t acceptedBuffer = 0;
    snd_pcm_hw_params_get_buffer_size(hw, &acceptedBuffer);
    snd_pcm_hw_params_get_period_size(hw, &acceptedPeriod, nullptr);
    snd_pcm_hw_params_get_rate(hw, &acceptedRate, nullptr);
    snd_pcm_hw_params_get_channels(hw, &acceptedChannels);
    if (acceptedChannels != 2 || acceptedPeriod == 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }
    if (snd_pcm_prepare(pcm_) < 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }

    // Initialize the engine only after successful negotiation.
    if (!engine->initialize(acceptedRate, static_cast<unsigned int>(acceptedPeriod))) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }

    engine_ = engine;
    sampleRate_ = acceptedRate;
    bufferFrames_ = static_cast<unsigned int>(acceptedPeriod);
    deviceBuffer_ = static_cast<unsigned long>(acceptedBuffer);
    consecutiveErrors_ = 0;
    left_.assign(bufferFrames_, 0.0f);
    right_.assign(bufferFrames_, 0.0f);
    pcmBuf_.assign(static_cast<std::size_t>(bufferFrames_) * 2, 0);
    stats_ = AudioBackendStats{};
    meter_.configure(sampleRate_, bufferFrames_);
    telemetry_.reset();
    scope_.configure(acceptedRate);
    return true;
}

void AlsaAudioBackend::close() {
    running_ = false;
    if (pcm_) {
        snd_pcm_drain(pcm_);
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
    }
    engine_ = nullptr;
}

bool AlsaAudioBackend::recover(int err) {
    if (err != -EPIPE && err != -ESTRPIPE) return false;
    ++stats_.xruns;
    // Persistent failure (no reader, dead clock): give up instead of spinning.
    if (++consecutiveErrors_ > kMaxConsecutiveErrors) return false;
    // Brief pause so a failing device cannot turn this into a busy loop.
    std::this_thread::sleep_for(std::chrono::duration<double>(bufferFrames_ / sampleRate_));
    return snd_pcm_prepare(pcm_) >= 0;
}

void AlsaAudioBackend::run() {
    if (!pcm_ || !engine_) return;
    // Best effort: a small device buffer needs the audio thread to preempt
    // ordinary work. Needs LimitRTPRIO in the service (see zero-os.service);
    // without it the thread stays SCHED_OTHER and late blocks are counted.
    sched_param sp{};
    sp.sched_priority = 20;
    enableFlushToZero(); // this thread only; avoids VFP denormal traps on the Pi Zero
    realtime_ = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;
    running_ = true;
    while (running_) {
        // Block boundary: the audio worker owns the engine here.
        if (blockHook_) blockHook_();
        if (resetRequested_.load(std::memory_order_relaxed) &&
            resetRequested_.exchange(false, std::memory_order_acquire)) {
            stats_.xruns = 0;
            stats_.clipCount = 0;
            meter_.clearCounters();
        }

        std::fill(left_.begin(), left_.end(), 0.0f);
        std::fill(right_.begin(), right_.end(), 0.0f);

        auto t0 = std::chrono::steady_clock::now();
        engine_->process(left_.data(), right_.data(), bufferFrames_);
        auto t1 = std::chrono::steady_clock::now();
        double secs = std::chrono::duration<double>(t1 - t0).count();
        if (secs > stats_.maxBlockSeconds) stats_.maxBlockSeconds = secs;
        double budget = bufferFrames_ / sampleRate_;
        stats_.cpuLoadPercent = budget > 0.0 ? (secs / budget) * 100.0 : 0.0;

        float blockPeak = 0.0f;
        for (unsigned int i = 0; i < bufferFrames_; ++i) {
            float l = left_[i], r = right_[i];
            blockPeak = std::max(blockPeak, std::max(std::fabs(l), std::fabs(r)));
            stats_.peakLevel = std::max(stats_.peakLevel, std::max(std::fabs(l), std::fabs(r)));
            if (l > 1.0f) { l = 1.0f; ++stats_.clipCount; } else if (l < -1.0f) { l = -1.0f; ++stats_.clipCount; }
            if (r > 1.0f) { r = 1.0f; ++stats_.clipCount; } else if (r < -1.0f) { r = -1.0f; ++stats_.clipCount; }
            if (std::isnan(l) || std::isinf(l)) l = 0.0f;
            if (std::isnan(r) || std::isinf(r)) r = 0.0f;
            pcmBuf_[2 * i] = static_cast<short>(l * 32767.0f);
            pcmBuf_[2 * i + 1] = static_cast<short>(r * 32767.0f);
        }

        scope_.push(pcmBuf_.data(), bufferFrames_, blockPeak); // panel scope and output meter

        // Rolling load + panel telemetry: a few atomic stores every ~250 ms, no allocation.
        if (meter_.addBlock(secs, blockPeak)) {
            telemetry_.publish(makeTelemetrySnapshot(
                meter_, engine_->activeVoiceCount(), engine_->info().maxVoices,
                stats_.clipCount, static_cast<std::uint32_t>(stats_.xruns),
                static_cast<std::uint32_t>(sampleRate_), bufferFrames_));
        }

        // Stream ran completely dry since the last write: the device played
        // silence (see sw params). Count it; never hidden.
        if (deviceBuffer_ && snd_pcm_state(pcm_) == SND_PCM_STATE_RUNNING) {
            snd_pcm_sframes_t avail = snd_pcm_avail(pcm_);
            if (avail >= 0 && static_cast<unsigned long>(avail) >= deviceBuffer_) ++stats_.xruns;
        }

        // Single write per rendered period. Short writes are counted as
        // xruns (the tail is dropped; the next block is rendered fresh, so
        // retrying stale frames would duplicate audio).
        snd_pcm_sframes_t written = snd_pcm_writei(pcm_, pcmBuf_.data(), bufferFrames_);
        if (written < 0) {
            if (!recover(static_cast<int>(written))) {
                // Unrecoverable device error (disconnect): panic the engine
                // so no sustained note keeps sounding into the void.
                if (engine_) engine_->reset();
                break;
            }
        } else {
            consecutiveErrors_ = 0;
            stats_.framesRendered += static_cast<unsigned long>(written);
            if (static_cast<snd_pcm_uframes_t>(written) < bufferFrames_) ++stats_.xruns;
        }
    }
}

void AlsaAudioBackend::stop() { running_ = false; }

} // namespace zero

#endif // ZERO_HAS_ALSA
