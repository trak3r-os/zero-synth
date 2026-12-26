// ZERO-OS — turns raw output samples into steady pictures for the Home scope:
// automatic time base (about two and a half periods), trigger on the strongest
// rising zero crossing, automatic gain with a slow release, a log spectrum
// with peak hold, a rolling level history and an XY figure. Pure logic, panel
// thread only, no allocation.
#pragma once

#include <array>
#include <cstdint>

namespace zero::ui {

enum class ScopeMode : std::uint8_t {
    Line,     // the waveform
    Fill,     // the waveform with a shaded body
    Mirror,   // level history, mirrored around the middle, rolling to the left
    Spectrum, // 31 bands with peak hold
    XY        // left against right; right is delayed by a quarter period, so mono opens up too
};
constexpr int kScopeModeCount = 5;
const char* scopeModeName(ScopeMode mode);

// Only the fields of the mode that was asked for are kept up to date.
struct ScopeTrace {
    static constexpr int kPoints = 124, kBands = 31, kColumns = 41;
    bool live = false; // false: silence and nothing left to show, draw a flat line
    std::array<std::int8_t, kPoints> y{};        // -100..100: Line, Fill; vertical in XY
    std::array<std::int8_t, kPoints> x{};        // -100..100: horizontal in XY
    std::array<std::uint8_t, kBands> band{}, hold{};  // 0..100, low to high
    std::array<std::uint8_t, kColumns> level{};  // 0..100, newest last
};

class ScopeView {
public:
    static constexpr unsigned kSamples = 640;   // what update() wants to see (58 ms at 11 kHz)
    static constexpr float kSilence = 0.0015f;  // below about -56 dBFS the line rests

    // The newest kSamples output samples of both channels, oldest first, and
    // the time since the previous call.
    const ScopeTrace& update(ScopeMode mode, const float* left, const float* right, float dtMs);
    const ScopeTrace& trace() const { return trace_; }
    void clear();
    float span() const { return span_; }        // samples shown across the picture

private:
    static constexpr unsigned kFft = 512;
    void findPeriod();
    float trigger() const;
    void waveform();
    void figure(const float* left, const float* right, float dtMs);
    float follow(float target, float dtMs) const;
    void spectrum(float dtMs);
    void history(float dtMs, float peak);
    bool runOut(ScopeMode mode, float dtMs);

    ScopeTrace trace_;
    float span_ = 256.0f;
    float period_ = 0.0f; // samples, 0 = none found
    float gain_ = 1.0f;
    float column_ = 0.0f; // Mirror: loudest so far in the column that is filling up
    float columnMs_ = 0.0f;
    std::array<float, kSamples> mono_{}, smooth_{};
    std::array<float, 2 * kFft> bins_{};
    std::array<float, ScopeTrace::kBands> bandLevel_{}, holdLevel_{}, holdMs_{};
};

} // namespace zero::ui
