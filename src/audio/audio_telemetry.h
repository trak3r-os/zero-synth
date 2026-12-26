// ZERO-OS — audio-thread telemetry: a rolling render-load meter and a lock-free channel that
// publishes its result to other threads (the panel). Header-only, hardware-independent.
//
// Real-time rules: everything the audio thread calls here (LoadMeter::addBlock, the channel's
// publish) is allocation-free, lock-free and does no I/O. Readers on any other thread use
// AudioTelemetryChannel::read(), which only does relaxed atomic loads.
//
// "Load" is the DSP load of the audio thread: time spent rendering a block divided by the time
// the block lasts (period frames / sample rate). It is NOT whole-system CPU: it leaves out the
// kernel's audio work, the panel thread and everything else on the board.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace zero {

struct AudioTelemetrySnapshot {
    std::uint32_t publishCount = 0; // 0 = nothing published since the backend was opened
    float loadPercent = 0.0f;       // rolling: render time / block period, ~250 ms windows
    float worstBlockMs = 0.0f;      // worst block over the last ~2 s
    float peakDbfs = -120.0f;       // output peak in the last window
    bool hasSignal = false;         // false when the last window was (nearly) silent
    std::uint32_t voicesActive = 0;
    std::uint32_t voicesCap = 0;
    std::uint32_t clips = 0;        // samples that hit the safety clamp (cumulative)
    std::uint32_t xruns = 0;        // device underruns/overruns (cumulative)
    std::uint32_t lateBlocks = 0;   // blocks whose render took longer than the period (cumulative)
    std::uint32_t sampleRate = 0;
    std::uint32_t periodFrames = 0;
};

// Rolling load meter, audio thread only.
class LoadMeter {
public:
    static constexpr unsigned kHistory = 8; // windows kept for the "recent worst" (8 x 250 ms = 2 s)

    void configure(double sampleRate, unsigned int periodFrames) {
        periodSec_ = (sampleRate > 0.0 && periodFrames > 0) ? periodFrames / sampleRate : 0.0;
        windowBlocks_ = periodSec_ > 0.0
                            ? std::max(1u, static_cast<unsigned int>(0.25 / periodSec_ + 0.5))
                            : 1u;
        sum_ = winMax_ = 0.0;
        winPeak_ = 0.0f;
        n_ = 0;
        load_ = 0.0f;
        worst_ = 0.0f;
        peak_ = 0.0f;
        late_ = 0;
        for (double& h : hist_) h = 0.0;
        head_ = 0;
    }

    // Feeds one rendered block. Returns true when a window just completed, i.e. when the
    // accessors below hold fresh values and the caller should publish.
    bool addBlock(double renderSeconds, float blockPeak) {
        sum_ += renderSeconds;
        winMax_ = std::max(winMax_, renderSeconds);
        winPeak_ = std::max(winPeak_, blockPeak);
        if (periodSec_ > 0.0 && renderSeconds > periodSec_) ++late_;
        if (++n_ < windowBlocks_) return false;
        load_ = periodSec_ > 0.0 ? static_cast<float>(sum_ / (n_ * periodSec_) * 100.0) : 0.0f;
        hist_[head_] = winMax_;
        head_ = (head_ + 1) % kHistory;
        double worst = 0.0;
        for (double h : hist_) worst = std::max(worst, h);
        worst_ = static_cast<float>(worst * 1000.0);
        peak_ = winPeak_;
        sum_ = winMax_ = 0.0;
        winPeak_ = 0.0f;
        n_ = 0;
        return true;
    }

    // Forgets the counted late blocks and the worst-block history (panel: PERF > RESET).
    void clearCounters() {
        late_ = 0;
        worst_ = 0.0f;
        winMax_ = 0.0;
        for (double& h : hist_) h = 0.0;
    }

    float loadPercent() const { return load_; }
    float worstBlockMs() const { return worst_; }
    float windowPeak() const { return peak_; }
    std::uint32_t lateBlocks() const { return late_; }
    unsigned int windowBlocks() const { return windowBlocks_; }

private:
    double periodSec_ = 0.0;
    unsigned int windowBlocks_ = 1;
    double sum_ = 0.0, winMax_ = 0.0;
    float winPeak_ = 0.0f;
    unsigned int n_ = 0;
    float load_ = 0.0f, worst_ = 0.0f, peak_ = 0.0f;
    std::uint32_t late_ = 0;
    double hist_[kHistory] = {};
    unsigned int head_ = 0;
};

// One writer (the audio thread), any number of readers. Every field is a relaxed 32-bit atomic
// (lock-free on ARMv6); a reader may see fields from two neighbouring publications, which is
// harmless for a display refreshed a few times a second. `publishCount` is stored last.
class AudioTelemetryChannel {
public:
    void reset() { count_.store(0, std::memory_order_release); }

    void publish(const AudioTelemetrySnapshot& s) {
        put(load_, s.loadPercent);
        put(worst_, s.worstBlockMs);
        put(peak_, s.peakDbfs);
        signal_.store(s.hasSignal ? 1u : 0u, std::memory_order_relaxed);
        voices_.store(s.voicesActive, std::memory_order_relaxed);
        cap_.store(s.voicesCap, std::memory_order_relaxed);
        clips_.store(s.clips, std::memory_order_relaxed);
        xruns_.store(s.xruns, std::memory_order_relaxed);
        late_.store(s.lateBlocks, std::memory_order_relaxed);
        rate_.store(s.sampleRate, std::memory_order_relaxed);
        period_.store(s.periodFrames, std::memory_order_relaxed);
        count_.store(count_.load(std::memory_order_relaxed) + 1u, std::memory_order_release);
    }

    AudioTelemetrySnapshot read() const {
        AudioTelemetrySnapshot s;
        s.publishCount = count_.load(std::memory_order_acquire);
        s.loadPercent = get(load_);
        s.worstBlockMs = get(worst_);
        s.peakDbfs = get(peak_);
        s.hasSignal = signal_.load(std::memory_order_relaxed) != 0;
        s.voicesActive = voices_.load(std::memory_order_relaxed);
        s.voicesCap = cap_.load(std::memory_order_relaxed);
        s.clips = clips_.load(std::memory_order_relaxed);
        s.xruns = xruns_.load(std::memory_order_relaxed);
        s.lateBlocks = late_.load(std::memory_order_relaxed);
        s.sampleRate = rate_.load(std::memory_order_relaxed);
        s.periodFrames = period_.load(std::memory_order_relaxed);
        return s;
    }

private:
    static void put(std::atomic<std::uint32_t>& a, float v) {
        std::uint32_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        a.store(bits, std::memory_order_relaxed);
    }
    static float get(const std::atomic<std::uint32_t>& a) {
        const std::uint32_t bits = a.load(std::memory_order_relaxed);
        float v;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    }

    std::atomic<std::uint32_t> count_{0}, load_{0}, worst_{0}, peak_{0}, signal_{0}, voices_{0},
        cap_{0}, clips_{0}, xruns_{0}, late_{0}, rate_{0}, period_{0};
};

// Builds the snapshot the audio thread publishes after a completed window.
inline AudioTelemetrySnapshot makeTelemetrySnapshot(const LoadMeter& meter, unsigned int voicesActive,
                                                    unsigned int voicesCap, std::uint32_t clips,
                                                    std::uint32_t xruns, std::uint32_t sampleRate,
                                                    std::uint32_t periodFrames) {
    AudioTelemetrySnapshot s;
    s.loadPercent = meter.loadPercent();
    s.worstBlockMs = meter.worstBlockMs();
    const float peak = meter.windowPeak();
    s.hasSignal = peak > 1.0e-4f; // above -80 dBFS
    s.peakDbfs = peak > 1.0e-6f ? 20.0f * std::log10(peak) : -120.0f;
    s.voicesActive = voicesActive;
    s.voicesCap = voicesCap;
    s.clips = clips;
    s.xruns = xruns;
    s.lateBlocks = meter.lateBlocks();
    s.sampleRate = sampleRate;
    s.periodFrames = periodFrames;
    return s;
}

} // namespace zero
