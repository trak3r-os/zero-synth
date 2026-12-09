// ZERO-OS — panel settings (display brightness, auto-dim, sleep (minimum brightness), flip,
// encoder direction, USB mode) plus the idle timer that drives auto-dim. Pure logic:
// no hardware, no clock of its own, unit-tested on the host. Persistence is a
// tiny key=value text file written atomically by the UI thread only (never
// the audio thread).
#pragma once

#include <cstdint>
#include <string>

namespace zero::ui {

// USB role of the OTG port when the Pi Zero is a USB device (audioface profile):
//   Ethernet - USB Ethernet only (SSH/bench link, the board's default `g_ether`).
//   Audio    - USB MIDI + UAC2 audio for the Audioface / a computer; NO Ethernet.
// The panel only records the choice (`usb_mode=` in the settings file); a separate
// root-owned systemd unit applies it (scripts/usb-mode.sh). The UI and the audio
// daemon have no privileges to touch the USB gadget themselves.
enum class UsbMode : std::uint8_t { Ethernet, Audio };

struct PanelSettings {
    std::uint8_t brightness = 80;   // percent, 10..100
    std::uint8_t dimAfterMin = 2;   // 0 = never dim
    std::uint8_t dimLevel = 10;     // percent while dimmed, 5..50
    std::uint8_t sleepAfterMin = 10;  // 0 = never drop to minimum brightness
    bool flip = false;              // rotate the picture 180 degrees
    bool reverseEncoder = false;    // swap rotation direction
    UsbMode usbMode = UsbMode::Ethernet; // requested USB gadget mode (applied by usb-mode.sh)

    bool operator==(const PanelSettings& o) const {
        return brightness == o.brightness && dimAfterMin == o.dimAfterMin &&
               dimLevel == o.dimLevel && sleepAfterMin == o.sleepAfterMin && flip == o.flip &&
               reverseEncoder == o.reverseEncoder && usbMode == o.usbMode;
    }
    bool operator!=(const PanelSettings& o) const { return !(*this == o); }
};

// Allowed values for the stepped settings (rotation moves between entries).
struct SettingChoices {
    static constexpr std::uint8_t kBrightness[] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
    static constexpr std::uint8_t kDimAfter[] = {0, 1, 2, 5, 10, 15, 30};
    static constexpr std::uint8_t kDimLevel[] = {5, 10, 20, 30, 50};
    static constexpr std::uint8_t kSleepAfter[] = {0, 5, 10, 30, 60, 120};
};

// Moves `value` one entry along `table` (nearest entry first), clamped at the
// ends. `delta` is +1 or -1.
std::uint8_t stepChoice(const std::uint8_t* table, unsigned count, std::uint8_t value, int delta);

// SSD1306 contrast register value for a brightness percentage.
std::uint8_t contrastForPercent(unsigned percent);

// Clamps every field into its valid range (used after loading a file).
PanelSettings sanitize(PanelSettings s);

bool loadPanelSettings(const std::string& path, PanelSettings& out);
// Writes via a temporary file + rename. Returns false on any I/O failure.
bool savePanelSettings(const std::string& path, const PanelSettings& s);

// Sleep = lowest brightness (contrast 0). The panel is never switched off: it
// stays faintly readable.
enum class ScreenState : std::uint8_t { Awake, Dimmed, Sleep };

// Idle tracker. The caller supplies monotonic milliseconds; any user
// activity resets the timer and wakes the screen.
class IdleTimer {
public:
    // Records activity at `nowMs`. Returns the state the screen was in before.
    ScreenState activity(std::uint64_t nowMs);
    // Evaluates the state for `nowMs` under `s` and remembers it.
    ScreenState update(std::uint64_t nowMs, const PanelSettings& s);
    ScreenState state() const { return state_; }

private:
    std::uint64_t last_ = 0;
    ScreenState state_ = ScreenState::Awake;
};

} // namespace zero::ui
