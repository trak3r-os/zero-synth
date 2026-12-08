// ZERO-OS — AppConfig implementation. See app_config.h.
#include "core/app_config.h"

#include <fstream>
#include <sstream>

namespace zero {

namespace {
std::string trim(const std::string& s) {
    std::size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    std::size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

int parseInt(const std::string& s) {
    std::string t = trim(s);
    if (t.empty()) return 0;
    try {
        return std::stoi(t, nullptr, 0); // accepts 0x… and decimal
    } catch (...) {
        return -1;
    }
}
} // namespace

bool AppConfig::loadFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        std::size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(t.substr(0, eq));
        std::string value = trim(t.substr(eq + 1));
        if (key == "profile") {
            if (!isValidProfile(value)) return false;
            profile = value;
        } else if (key == "tracker_pcm") {
            trackerPcm = value.empty() ? "auto" : value;
        } else if (key == "tracker_midi") {
            trackerMidi = value.empty() ? "auto" : value;
        } else if (key == "tracker_vid") {
            int v = parseInt(value);
            if (v < 0) return false;
            trackerVid = v;
        } else if (key == "tracker_pid") {
            int v = parseInt(value);
            if (v < 0) return false;
            trackerPid = v;
        }
        // Unknown keys are ignored on purpose (forward compatibility).
    }
    return true;
}

} // namespace zero
