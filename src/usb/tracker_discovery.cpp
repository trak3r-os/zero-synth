// ZERO-OS — Tracker discovery implementation. See tracker_discovery.h.
// Hardware-independent: everything is parsed from text or from a root-prefixed
// filesystem tree, so fixtures can stand in for /proc and /sys in tests.
#include "usb/tracker_discovery.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace zero::usb {

namespace {

std::string readTextFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trim(const std::string& s) {
    std::size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    std::size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Extract the first quoted string from a line, e.g. `Client 128 : "caps-probe" [...]`.
std::string extractQuoted(const std::string& line) {
    auto a = line.find('"');
    if (a == std::string::npos) return "";
    auto b = line.find('"', a + 1);
    if (b == std::string::npos) return "";
    return line.substr(a + 1, b - a - 1);
}

int parseHexOrDec(const std::string& s) {
    std::string t = trim(s);
    if (t.empty()) return 0;
    try {
        return std::stoi(t, nullptr, 16); // sysfs idVendor/idProduct are hex
    } catch (...) {
        return 0;
    }
}

} // namespace

bool TrackerIdentity::matchesName(const std::string& name) const {
    std::string n = lower(name);
    for (const auto& p : namePatterns)
        if (n.find(lower(p)) != std::string::npos) return true;
    return false;
}

// /proc/asound/cards entries span two lines:
//   ` 1 [TRACK3R        ]: USB-Audio - TRACK3R-OS UAC2`
//   `                      Polyend Tracker at usb-..., full speed`
std::vector<AlsaCardInfo> parseAsoundCards(const std::string& text) {
    std::vector<std::string> lines;
    {
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) lines.push_back(line);
    }
    std::vector<AlsaCardInfo> out;
    for (std::size_t n = 0; n < lines.size(); ++n) {
        const std::string& line = lines[n];
        // A card header: <spaces>index [id]: driver - name
        std::size_t i = line.find_first_not_of(" \t");
        if (i == std::string::npos) continue;
        if (!std::isdigit(static_cast<unsigned char>(line[i]))) continue;
        std::size_t lb = line.find('[', i);
        std::size_t rb = line.find(']', lb == std::string::npos ? i : lb);
        std::size_t colon = line.find(':', rb == std::string::npos ? i : rb);
        if (lb == std::string::npos || rb == std::string::npos || colon == std::string::npos) continue;
        AlsaCardInfo card;
        card.index = std::atoi(line.c_str() + i);
        card.id = trim(line.substr(lb + 1, rb - lb - 1));
        std::string rest = trim(line.substr(colon + 1));
        std::size_t dash = rest.find(" - ");
        if (dash != std::string::npos) {
            card.driver = trim(rest.substr(0, dash));
            card.longName = trim(rest.substr(dash + 3));
        } else {
            card.driver = rest;
        }
        // The next line, when indented and not a header, is the long-name detail.
        if (n + 1 < lines.size()) {
            const std::string& next = lines[n + 1];
            std::size_t j = next.find_first_not_of(" \t");
            if (j != std::string::npos && !std::isdigit(static_cast<unsigned char>(next[j])) &&
                next.find('[') == std::string::npos) {
                std::string detail = trim(next);
                if (!detail.empty()) card.longName += (card.longName.empty() ? "" : " ") + detail;
                ++n; // consumed the continuation line
            }
        }
        out.push_back(card);
    }
    return out;
}

// /proc/asound/seq/clients:
//   `Client 128 : "caps-probe" [User Legacy]`
//   `  Port   0 : "ReadOnly" (R-e-) [In]`
std::vector<SeqPortInfo> parseSeqClients(const std::string& text) {
    std::vector<SeqPortInfo> out;
    std::istringstream in(text);
    std::string line;
    SeqPortInfo current;
    bool haveClient = false;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.rfind("Client", 0) == 0) {
            current = SeqPortInfo{};
            std::size_t colon = t.find(':');
            if (colon != std::string::npos) current.client = std::atoi(t.c_str() + 6);
            current.clientName = extractQuoted(t);
            haveClient = true;
        } else if (t.rfind("Port", 0) == 0 && haveClient) {
            SeqPortInfo p;
            p.client = current.client;
            p.clientName = current.clientName;
            p.port = std::atoi(t.c_str() + 4);
            p.portName = extractQuoted(t);
            std::size_t lp = t.find('(');
            std::size_t rp = t.find(')', lp == std::string::npos ? 0 : lp);
            if (lp != std::string::npos && rp != std::string::npos) {
                std::string caps = t.substr(lp + 1, rp - lp - 1);
                p.canRead = caps.find('R') != std::string::npos || caps.find('r') != std::string::npos;
                p.canWrite = caps.find('W') != std::string::npos || caps.find('w') != std::string::npos;
            }
            out.push_back(p);
        }
    }
    return out;
}

std::vector<AlsaCardInfo> readAsoundCards(const std::string& root) {
    return parseAsoundCards(readTextFile(root + "/proc/asound/cards"));
}

std::vector<UsbDeviceInfo> listUsbDevices(const std::string& root) {
    std::vector<UsbDeviceInfo> out;
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::path(root) / "sys/bus/usb/devices";
    if (!std::filesystem::is_directory(dir, ec)) return out;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        std::string name = entry.path().filename().string();
        if (name.find(':') != std::string::npos) continue; // interface, not a device
        UsbDeviceInfo d;
        d.devPath = name;
        d.vendorId = parseHexOrDec(readTextFile((entry.path() / "idVendor").string()));
        d.productId = parseHexOrDec(readTextFile((entry.path() / "idProduct").string()));
        d.product = trim(readTextFile((entry.path() / "product").string()));
        d.manufacturer = trim(readTextFile((entry.path() / "manufacturer").string()));
        if (d.vendorId != 0 || d.productId != 0) out.push_back(d);
    }
    return out;
}

std::optional<TrackerPcmInfo> findTrackerPcm(const std::string& root, const TrackerIdentity& identity) {
    for (const auto& card : readAsoundCards(root)) {
        if (!identity.matchesName(card.id + " " + card.longName + " " + card.driver)) continue;
        TrackerPcmInfo info;
        info.cardIndex = card.index;
        info.cardId = card.id;
        info.cardName = card.longName;
        // Stable PCM name by card ID — survives card-index changes on replug.
        info.pcmName = "hw:" + card.id + "," + std::to_string(info.device);
        // Cross-check USB VID:PID via sysfs when the identity requires it.
        std::filesystem::path dev = std::filesystem::path(root) / "sys/class/sound" /
                                    ("card" + std::to_string(card.index)) / "device";
        int vid = parseHexOrDec(readTextFile((dev / "idVendor").string()));
        int pid = parseHexOrDec(readTextFile((dev / "idProduct").string()));
        if (identity.vendorId != 0 && vid != 0 && vid != identity.vendorId) continue;
        if (identity.productId != 0 && pid != 0 && pid != identity.productId) continue;
        info.vendorId = vid;
        info.productId = pid;
        return info;
    }
    return std::nullopt;
}

std::optional<TrackerMidiInfo> findTrackerMidi(const std::string& root, const TrackerIdentity& identity) {
    std::string text = readTextFile(root + "/proc/asound/seq/clients");
    std::vector<SeqPortInfo> ports = parseSeqClients(text);
    TrackerMidiInfo result;
    auto preferMidi = [](const SeqPortInfo& a, const SeqPortInfo& b) {
        // Prefer a port whose name mentions MIDI (USB MIDI ports are named e.g. "MIDI 1").
        bool am = lower(a.portName).find("midi") != std::string::npos;
        bool bm = lower(b.portName).find("midi") != std::string::npos;
        return am && !bm;
    };
    bool haveOut = false, haveIn = false;
    for (const auto& p : ports) {
        if (!identity.matchesName(p.clientName + " " + p.portName)) continue;
        if (p.canRead && (!haveOut || preferMidi(p, result.out))) {
            result.out = p;
            haveOut = true;
        }
        if (p.canWrite && (!haveIn || preferMidi(p, result.in))) {
            result.in = p;
            haveIn = true;
        }
    }
    result.found = haveOut;
    if (!result.found) return std::nullopt;
    return result;
}

} // namespace zero::usb
