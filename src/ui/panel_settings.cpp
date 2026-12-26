#include "ui/panel_settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace zero::ui {

namespace {
// Lower case, as the file stores them.
constexpr const char* kScopeWords[kScopeModeCount] = {"line", "fill", "mirror", "spectrum", "xy"};
constexpr const char* kSaverWords[kSaverModeCount] = {"off", "terrain", "stars"};

template <typename Mode, int N>
void readWord(const std::string& word, const char* const (&words)[N], Mode& mode) {
    for (int i = 0; i < N; ++i)
        if (word == words[i]) mode = static_cast<Mode>(i);
}
} // namespace

const char* saverModeName(SaverMode mode) {
    switch (mode) {
    case SaverMode::Off: return "OFF";
    case SaverMode::Terrain: return "TERRAIN";
    case SaverMode::Stars: return "STARS";
    }
    return "";
}

std::uint8_t stepChoice(const std::uint8_t* table, unsigned count, std::uint8_t value, int delta) {
    if (count == 0) return value;
    // Index of the entry nearest to the current value.
    unsigned best = 0;
    int bestDist = 1 << 30;
    for (unsigned i = 0; i < count; ++i) {
        int dist = std::abs(static_cast<int>(table[i]) - static_cast<int>(value));
        if (dist < bestDist) { bestDist = dist; best = i; }
    }
    // A value that sits between entries moves to the neighbour in the
    // requested direction instead of snapping back to where it was.
    if (table[best] != value) {
        if (delta > 0 && table[best] < value && best + 1 < count) return table[best + 1];
        if (delta < 0 && table[best] > value && best > 0) return table[best - 1];
        return table[best];
    }
    int next = static_cast<int>(best) + (delta > 0 ? 1 : -1);
    next = std::clamp(next, 0, static_cast<int>(count) - 1);
    return table[next];
}

std::uint16_t stepChoice16(const std::uint16_t* table, unsigned count, std::uint16_t value, int delta) {
    if (count == 0) return value;
    unsigned best = 0;
    unsigned bestDist = 0xFFFFFFFFu;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned dist = table[i] > value ? table[i] - value : value - table[i];
        if (dist < bestDist) { bestDist = dist; best = i; }
    }
    if (table[best] != value) {
        if (delta > 0 && table[best] < value && best + 1 < count) return table[best + 1];
        if (delta < 0 && table[best] > value && best > 0) return table[best - 1];
        return table[best];
    }
    int next = static_cast<int>(best) + (delta > 0 ? 1 : -1);
    next = std::clamp(next, 0, static_cast<int>(count) - 1);
    return table[next];
}

bool isValidBlock(unsigned frames) {
    for (std::uint16_t b : SettingChoices::kBlock)
        if (b == frames) return true;
    return false;
}

std::uint8_t contrastForPercent(unsigned percent) {
    percent = std::min(percent, 100u);
    return static_cast<std::uint8_t>((percent * 255u + 50u) / 100u);
}

PanelSettings sanitize(PanelSettings s) {
    s.brightness = std::clamp<std::uint8_t>(s.brightness, 10, 100);
    s.dimAfterMin = std::min<std::uint8_t>(s.dimAfterMin, 240);
    s.dimLevel = std::clamp<std::uint8_t>(s.dimLevel, 1, 100);
    s.sleepAfterMin = std::min<std::uint8_t>(s.sleepAfterMin, 240);
    if (!isValidBlock(s.blockFrames)) s.blockFrames = 0; // only the offered periods are accepted
    if (static_cast<int>(s.scope) >= kScopeModeCount) s.scope = ScopeMode::Fill;
    if (static_cast<int>(s.saver) >= kSaverModeCount) s.saver = SaverMode::Terrain;
    return s;
}

bool loadPanelSettings(const std::string& path, PanelSettings& out) {
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    PanelSettings s = out; // unknown or missing keys keep their current value
    char line[96];
    while (std::fgets(line, sizeof(line), f)) {
        char* eq = std::strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char* key = line;
        const bool usb = !std::strcmp(key, "usb_mode"), scope = !std::strcmp(key, "scope");
        if (usb || scope || !std::strcmp(key, "saver")) { // words; unknown ones keep the current value
            // Exact words only, like scripts/usb-mode.sh: the panel must never show a mode the
            // privileged applier would read differently ("audioX" is neither).
            std::string word(eq + 1);
            while (!word.empty() && (word.back() == '\n' || word.back() == '\r')) word.pop_back();
            if (scope) readWord(word, kScopeWords, s.scope);
            else if (!usb) readWord(word, kSaverWords, s.saver);
            else if (word == "audio") s.usbMode = UsbMode::Audio;
            else if (word == "ethernet") s.usbMode = UsbMode::Ethernet;
            continue;
        }
        const long v = std::strtol(eq + 1, nullptr, 10);
        if (!std::strcmp(key, "block")) { // 16-bit value: only the offered periods, anything else is ignored
            if (v > 0 && isValidBlock(static_cast<unsigned>(v))) s.blockFrames = static_cast<std::uint16_t>(v);
            continue;
        }
        if (v < 0 || v > 255) continue;
        if (!std::strcmp(key, "brightness")) s.brightness = static_cast<std::uint8_t>(v);
        else if (!std::strcmp(key, "dim_after_min")) s.dimAfterMin = static_cast<std::uint8_t>(v);
        else if (!std::strcmp(key, "dim_level")) s.dimLevel = static_cast<std::uint8_t>(v);
        else if (!std::strcmp(key, "sleep_after_min")) s.sleepAfterMin = static_cast<std::uint8_t>(v);
        else if (!std::strcmp(key, "flip")) s.flip = v != 0;
        else if (!std::strcmp(key, "reverse_encoder")) s.reverseEncoder = v != 0;
    }
    std::fclose(f);
    out = sanitize(s);
    return true;
}

bool savePanelSettings(const std::string& path, const PanelSettings& s) {
    const std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    const int n = std::fprintf(f,
                               "brightness=%u\ndim_after_min=%u\ndim_level=%u\nsleep_after_min=%u\n"
                               "flip=%u\nreverse_encoder=%u\nusb_mode=%s\nscope=%s\nsaver=%s\n",
                               s.brightness, s.dimAfterMin, s.dimLevel, s.sleepAfterMin,
                               s.flip ? 1u : 0u, s.reverseEncoder ? 1u : 0u,
                               s.usbMode == UsbMode::Audio ? "audio" : "ethernet",
                               kScopeWords[static_cast<int>(s.scope)], kSaverWords[static_cast<int>(s.saver)]);
    // Only written once the user chose a period; an absent line leaves the daemon's own value.
    if (n > 0 && s.blockFrames != 0 && isValidBlock(s.blockFrames))
        std::fprintf(f, "block=%u\n", static_cast<unsigned>(s.blockFrames));
    const bool ok = n > 0 && std::fflush(f) == 0;
    const bool closed = std::fclose(f) == 0;
    if (!ok || !closed) { std::remove(tmp.c_str()); return false; }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) { std::remove(tmp.c_str()); return false; }
    return true;
}

ScreenState IdleTimer::activity(std::uint64_t nowMs) {
    const ScreenState before = state_;
    last_ = nowMs;
    state_ = ScreenState::Awake;
    return before;
}

ScreenState IdleTimer::update(std::uint64_t nowMs, const PanelSettings& s) {
    const std::uint64_t idle = nowMs >= last_ ? nowMs - last_ : 0;
    const std::uint64_t sleepMs = static_cast<std::uint64_t>(s.sleepAfterMin) * 60000u;
    const std::uint64_t dimMs = static_cast<std::uint64_t>(s.dimAfterMin) * 60000u;
    if (sleepMs > 0 && idle >= sleepMs) state_ = ScreenState::Sleep;
    else if (dimMs > 0 && idle >= dimMs) state_ = ScreenState::Dimmed;
    else state_ = ScreenState::Awake;
    return state_;
}

} // namespace zero::ui
