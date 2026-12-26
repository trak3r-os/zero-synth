#include "ui/scope_view.h"

#include <algorithm>
#include <cmath>

namespace zero::ui {

namespace {
constexpr int kN = static_cast<int>(ScopeView::kSamples);
std::size_t at(int i) { return static_cast<std::size_t>(i); }
std::int8_t percent(float v) {
    v = std::clamp(v, -1.0f, 1.0f) * 100.0f;
    return static_cast<std::int8_t>(v + (v < 0.0f ? -0.5f : 0.5f));
}
float sampleAt(const float* s, float pos) {
    const int i = std::clamp(static_cast<int>(pos), 0, kN - 2);
    return s[i] + (s[i + 1] - s[i]) * std::clamp(pos - static_cast<float>(i), 0.0f, 1.0f);
}
} // namespace

const char* scopeModeName(ScopeMode mode) {
    switch (mode) {
    case ScopeMode::Line: return "LINE";
    case ScopeMode::Fill: return "FILL";
    case ScopeMode::Mirror: return "MIRROR";
    case ScopeMode::Spectrum: return "SPECTRUM";
    case ScopeMode::XY: return "XY";
    }
    return "";
}

void ScopeView::clear() {
    trace_ = ScopeTrace{};
    gain_ = 1.0f;
    column_ = columnMs_ = 0.0f;
    bandLevel_.fill(0.0f);
    holdLevel_.fill(0.0f);
}

// Silence has begun. A history still scrolls away and bars still fall, or a
// drum pattern would blink between its hits. False once nothing is left.
bool ScopeView::runOut(ScopeMode mode, float dtMs) {
    const auto lit = [](std::uint8_t v) { return v > 0; };
    if (mode == ScopeMode::Mirror) {
        history(dtMs, 0.0f);
        return column_ > 0.0f || std::any_of(trace_.level.begin(), trace_.level.end(), lit);
    }
    if (mode == ScopeMode::Spectrum) {
        mono_.fill(0.0f);
        spectrum(dtMs);
        return std::any_of(trace_.hold.begin(), trace_.hold.end(), lit);
    }
    return false;
}

const ScopeTrace& ScopeView::update(ScopeMode mode, const float* left, const float* right, float dtMs) {
    float mean = 0.0f;
    for (int i = 0; i < kN; ++i) mean += mono_[at(i)] = 0.5f * (left[i] + right[i]);
    mean /= static_cast<float>(kN);
    float peak = 0.0f;
    for (int i = 0; i < kN; ++i) {
        mono_[at(i)] -= mean;
        peak = std::max(peak, std::fabs(mono_[at(i)]));
    }
    if (mode == ScopeMode::XY) // out-of-phase sound has no mono sum, but it does have a figure
        for (int i = 0; i < kN; i += 2) peak = std::max({peak, std::fabs(left[i]), std::fabs(right[i])});
    if (peak < kSilence) {
        if (!trace_.live || !runOut(mode, dtMs)) clear();
        return trace_;
    }

    if (mode == ScopeMode::XY) {
        findPeriod();
        figure(left, right, dtMs);
        trace_.live = true;
        return trace_;
    }
    gain_ = follow(0.95f / peak, dtMs);

    switch (mode) {
    case ScopeMode::Line:
    case ScopeMode::Fill: findPeriod(); waveform(); break;
    case ScopeMode::XY: break;
    case ScopeMode::Spectrum: spectrum(dtMs); break;
    case ScopeMode::Mirror: history(dtMs, peak); break;
    }
    trace_.live = true;
    return trace_;
}

// Never clips; grows slowly, so a decaying note is seen to decay, but starts at the right size.
float ScopeView::follow(float target, float dtMs) const {
    target = std::min(12.0f, target);
    if (target < gain_ || !trace_.live) return target;
    return gain_ + (target - gain_) * std::min(1.0f, dtMs / (dtMs + 700.0f));
}

// Trigger and period detection run on a smoothed copy, the picture on the real one.
void ScopeView::findPeriod() {
    float lp = mono_[0];
    for (int i = 0; i < kN; ++i) {
        lp += (mono_[at(i)] - lp) * 0.35f;
        smooth_[at(i)] = lp;
    }
    // Smallest lag whose average difference is nearly the best one.
    constexpr int kMinLag = 8, kMaxLag = 256, kWindow = 320;
    float diff[kMaxLag / 2 + 1];
    float best = 1.0e9f, worst = 0.0f;
    const int base = kN - kWindow - kMaxLag;
    for (int lag = kMinLag; lag <= kMaxLag; lag += 2) {
        float sum = 0.0f;
        for (int i = 0; i < kWindow; i += 5) sum += std::fabs(smooth_[at(base + i)] - smooth_[at(base + i + lag)]);
        diff[lag / 2] = sum;
        best = std::min(best, sum);
        worst = std::max(worst, sum);
    }
    period_ = 0.0f;
    if (best < worst * 0.35f) {
        const float limit = best + (worst - best) * 0.12f;
        int lag = kMinLag;
        while (lag < kMaxLag && diff[lag / 2] < worst * 0.5f) lag += 2; // leave the zero-lag valley
        for (; lag <= kMaxLag; lag += 2)
            if (diff[lag / 2] <= limit) {
                while (lag + 2 <= kMaxLag && diff[(lag + 2) / 2] < diff[lag / 2]) lag += 2;
                period_ = static_cast<float>(lag);
                break;
            }
    }
    // Chords and noise have no period: a fixed 23 ms window. The time base only moves for a clear
    // reason, so vibrato and glides do not make the picture breathe.
    const float wanted = period_ > 0.0f ? std::clamp(period_ * 2.5f, 48.0f, 384.0f) : 256.0f;
    if (wanted < span_ * 0.75f || wanted > span_ * 1.33f) span_ = wanted;
}

// The rising zero crossing followed by the strongest swing, looked for in the newest part.
float ScopeView::trigger() const {
    const int last = kN - static_cast<int>(std::ceil(span_)) - 2;
    const int look = static_cast<int>(period_ > 0.0f ? period_ * 1.6f : 240.0f);
    const int first = std::max(1, last - look);
    const int swing = std::max(4, static_cast<int>(span_ / 12.0f));
    float bestScore = -1.0f, start = static_cast<float>(last);
    for (int i = first; i <= last; ++i) {
        const float a = smooth_[at(i - 1)], b = smooth_[at(i)];
        if (!(a < 0.0f && b >= 0.0f)) continue;
        float score = 0.0f;
        for (int k = 0; k < swing; ++k) score += smooth_[at(i + k)];
        if (score > bestScore * 1.02f) {
            bestScore = score;
            start = static_cast<float>(i - 1) + a / (a - b);
        }
    }
    return start;
}

void ScopeView::waveform() {
    const float start = trigger(), step = span_ / static_cast<float>(ScopeTrace::kPoints - 1);
    for (int i = 0; i < ScopeTrace::kPoints; ++i)
        trace_.y[at(i)] = percent(sampleAt(mono_.data(), start + step * static_cast<float>(i)) * gain_);
}

// Centred on its own middle and stretched on both axes, or most chords would be a small blot.
// One axis is never stretched more than twice the other, so a one-sided sound still leans.
void ScopeView::figure(const float* left, const float* right, float dtMs) {
    const bool pitched = period_ > 0.0f;
    const float length = pitched ? std::min(period_, 300.0f) : 160.0f, delay = pitched ? length * 0.25f : 14.0f;
    const float start = std::min(trigger(), static_cast<float>(kN) - length - 2.0f);
    const float step = length / static_cast<float>(ScopeTrace::kPoints - 1);
    float xs[ScopeTrace::kPoints], ys[ScopeTrace::kPoints];
    float x0 = 1.0e9f, x1 = -1.0e9f, y0 = 1.0e9f, y1 = -1.0e9f;
    for (int i = 0; i < ScopeTrace::kPoints; ++i) {
        const float pos = start + step * static_cast<float>(i);
        xs[i] = sampleAt(left, pos);
        ys[i] = sampleAt(right, std::max(0.0f, pos - delay));
        x0 = std::min(x0, xs[i]); x1 = std::max(x1, xs[i]);
        y0 = std::min(y0, ys[i]); y1 = std::max(y1, ys[i]);
    }
    const float wide = 0.5f * (x1 - x0), high = 0.5f * (y1 - y0), most = std::max({wide, high, 0.004f});
    gain_ = follow(0.98f / most, dtMs);
    const float gx = gain_ * most / std::max(wide, 0.5f * most), gy = gain_ * most / std::max(high, 0.5f * most);
    for (int i = 0; i < ScopeTrace::kPoints; ++i) {
        trace_.x[at(i)] = percent((xs[i] - 0.5f * (x0 + x1)) * gx);
        trace_.y[at(i)] = percent((ys[i] - 0.5f * (y0 + y1)) * gy);
    }
}

// Loudest moment of every 55 ms, on a scale of 40 dB below the automatic full level.
void ScopeView::history(float dtMs, float peak) {
    column_ = std::max(column_, peak * std::min(gain_, 4.0f));
    columnMs_ += dtMs;
    if (columnMs_ < 55.0f) return;
    columnMs_ = std::min(columnMs_ - 55.0f, 55.0f);
    std::copy(trace_.level.begin() + 1, trace_.level.end(), trace_.level.begin());
    const float db = 20.0f * std::log10(std::max(column_, 0.001f));
    trace_.level.back() = static_cast<std::uint8_t>(std::clamp(1.0f + db / 40.0f, 0.0f, 1.0f) * 100.0f);
    column_ = 0.0f;
}

void ScopeView::spectrum(float dtMs) {
    constexpr int n = static_cast<int>(kFft);
    struct Tables {
        std::array<float, kFft> window{};
        std::array<float, kFft / 2> cosine{}, sine{};
        std::array<std::uint16_t, kFft> swap{};
        std::array<float, ScopeTrace::kBands + 1> edge{}; // band borders in bins
    };
    static const Tables t = [] { // built once, on the panel thread
        Tables k;
        for (int i = 0; i < n; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
            k.window[at(i)] = 0.5f - 0.5f * std::cos(a);
            if (i < n / 2) { k.cosine[at(i)] = std::cos(a); k.sine[at(i)] = std::sin(a); }
            unsigned r = 0;
            for (unsigned b = 0, v = static_cast<unsigned>(i); b < 9; ++b, v >>= 1) r = (r << 1) | (v & 1u);
            k.swap[at(i)] = static_cast<std::uint16_t>(r);
        }
        // 43 Hz to the top of the tap (5.5 kHz): seven octaves in 31 steps.
        for (int b = 0; b <= ScopeTrace::kBands; ++b)
            k.edge[at(b)] = 2.0f * std::exp2(7.0f * static_cast<float>(b) / static_cast<float>(ScopeTrace::kBands));
        return k;
    }();

    const float* in = mono_.data() + (kN - n);
    for (int i = 0; i < n; ++i) {
        const std::size_t to = 2u * t.swap[at(i)];
        bins_[to] = in[i] * t.window[at(i)];
        bins_[to + 1] = 0.0f;
    }
    for (int half = 1, stride = n / 2; half < n; half *= 2, stride /= 2)
        for (int k = 0; k < half; ++k) {
            const float c = t.cosine[at(k * stride)], s = t.sine[at(k * stride)];
            for (int i = k; i < n; i += 2 * half) {
                float* a = &bins_[at(2 * i)];
                float* b = a + 2 * half;
                const float re = b[0] * c + b[1] * s, im = b[1] * c - b[0] * s;
                b[0] = a[0] - re;
                b[1] = a[1] - im;
                a[0] += re;
                a[1] += im;
            }
        }
    auto power = [&](int bin) {
        const float re = bins_[at(2 * bin)], im = bins_[at(2 * bin + 1)];
        return re * re + im * im;
    };

    const float fall = dtMs / 450.0f;
    const float scale = gain_ * 4.0f / static_cast<float>(n); // a full-scale sine reads 0 dB
    for (int b = 0; b < ScopeTrace::kBands; ++b) {
        const float lo = t.edge[at(b)], hi = t.edge[at(b + 1)];
        float p = 0.0f;
        if (hi - lo < 1.0f) { // narrower than a bin: read between two of them
            const float pos = 0.5f * (lo + hi);
            const int i = static_cast<int>(pos);
            const float f = pos - static_cast<float>(i);
            p = power(i) * (1.0f - f) + power(i + 1) * f;
        } else {
            for (int i = static_cast<int>(lo); i < static_cast<int>(std::ceil(hi)) && i < n / 2; ++i) p = std::max(p, power(i));
        }
        // 3 dB per octave up, so that a bright sound fills the picture evenly.
        const float db = 10.0f * std::log10(std::max(p * scale * scale, 1.0e-9f)) +
                         3.0f * 7.0f * static_cast<float>(b) / static_cast<float>(ScopeTrace::kBands) - 6.0f;
        const float level = std::clamp(1.0f + db / 54.0f, 0.0f, 1.0f);
        float& shown = bandLevel_[at(b)];
        shown = std::max(level, shown - fall);
        if (shown >= holdLevel_[at(b)]) {
            holdLevel_[at(b)] = shown;
            holdMs_[at(b)] = 600.0f;
        } else if ((holdMs_[at(b)] -= dtMs) < 0.0f) {
            holdLevel_[at(b)] = std::max(shown, holdLevel_[at(b)] - 0.6f * fall);
        }
        trace_.band[at(b)] = static_cast<std::uint8_t>(shown * 100.0f + 0.5f);
        trace_.hold[at(b)] = static_cast<std::uint8_t>(holdLevel_[at(b)] * 100.0f + 0.5f);
    }
}

} // namespace zero::ui
