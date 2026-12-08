// ZERO-OS — runtime configuration (/etc/zero-os/zero-os.conf).
// Plain `key=value` file, `#` comments. Hardware-independent and testable.
//
//   profile=audioface|standalone   USB role of the Pi Zero OTG port
//   tracker_pcm=auto|<alsa-name>   standalone: Tracker UAC2 playback PCM
//   tracker_midi=auto|<client:port> standalone: Tracker ALSA seq port override
//   tracker_vid=0x0000             optional USB VID cross-check (hex or dec)
//   tracker_pid=0x0000             optional USB PID cross-check
#pragma once

#include <string>

namespace zero {

struct AppConfig {
    std::string profile = "audioface"; // "audioface" (USB gadget) | "standalone" (USB host)
    std::string trackerPcm = "auto";  // ALSA PCM for the Tracker, "auto" = detect
    std::string trackerMidi = "auto"; // Tracker MIDI port "client:port", "auto" = detect
    int trackerVid = 0;               // 0 = name-based identity only
    int trackerPid = 0;

    static bool isValidProfile(const std::string& p) { return p == "audioface" || p == "standalone"; }

    // Loads key=value pairs from `path`. Returns false if the file cannot be
    // read (defaults are kept then). Unknown keys are ignored; invalid values
    // for known keys are rejected (returns false) so a typo cannot silently
    // select the wrong USB role.
    bool loadFile(const std::string& path);
};

} // namespace zero
