// ZERO-OS — usb-diag: USB/MIDI/audio diagnostics for the Raspberry Pi Zero.
// On Linux it inspects the active profile, the OTG role, ConfigFS gadget
// state, attached USB devices, Tracker PCM/MIDI detection, ALSA cards/seq
// clients and under-voltage flags. Read-only; exits 0 even when parts are
// unavailable (they are reported as "unknown"). On hosts without ALSA it
// reports what it can.
// Usage: zero-usb-diag [--json]
#include <cstdio>
#include <cstring>
#include <string>

#ifdef ZERO_HAS_ALSA
#include "audio/alsa_backend.h"
#endif
#include "core/app_config.h"
#include "usb/tracker_discovery.h"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

static std::string readFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::vector<std::string> listDir(const std::string& path) {
    std::vector<std::string> out;
    std::string cmd = "ls " + path + " 2>/dev/null";
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) return out;
    char line[512];
    while (fgets(line, sizeof(line), p)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (!s.empty()) out.push_back(s);
    }
    pclose(p);
    return out;
}

int main(int argc, char** argv) {
    bool json = argc > 1 && std::strcmp(argv[1], "--json") == 0;
    auto line = [&](const std::string& k, const std::string& v) {
        if (json) std::printf("  \"%s\": \"%s\",\n", k.c_str(), v.c_str());
        else std::printf("%-28s %s\n", k.c_str(), v.c_str());
    };
    if (!json) std::printf("ZERO-OS USB / audio diagnostics\n===============================\n");
    else std::printf("{\n");

    // ConfigFS gadget (USB Gadget profile).
    std::string gadgetDir = "/sys/kernel/config/usb_gadget";
    auto gadgets = listDir(gadgetDir);
    line("configfs_gadgets", gadgets.empty() ? "none" : gadgets[0]);
    if (!gadgets.empty()) {
        std::string g = gadgetDir + "/" + gadgets[0];
        line("gadget_udc", readFile(g + "/UDC").empty() ? "(not bound)" : readFile(g + "/UDC"));
        auto funcs = listDir(g + "/functions");
        std::string fs;
        for (auto& f : funcs) { if (!fs.empty()) fs += " "; fs += f; }
        line("gadget_functions", fs.empty() ? "none" : fs);
    }

    // Active profile (audioface = gadget, standalone = host).
    zero::AppConfig cfg;
    bool cfgOk = cfg.loadFile("/etc/zero-os/zero-os.conf");
    line("profile", cfgOk ? cfg.profile : "(no /etc/zero-os/zero-os.conf; default audioface)");

    // USB host side: is the OTG controller in host mode?
    std::string usbMode = readFile("/sys/devices/platform/soc/20980000.usb/mode");
    if (usbMode.empty()) usbMode = readFile("/sys/class/usb_role/usb0/role");
    line("otg_role", usbMode.empty() ? "unknown" : usbMode);

    // dwc2 controller mode as configured (dr_mode).
    std::string drMode = readFile("/sys/devices/platform/soc/20980000.usb/dr_mode");
    line("dwc2_dr_mode", drMode.empty() ? "unknown" : drMode);

    // Tracker detection (standalone profile): PCM by stable identity + MIDI ports.
    zero::usb::TrackerIdentity identity;
    identity.vendorId = cfg.trackerVid;
    identity.productId = cfg.trackerPid;
    auto trackerPcm = zero::usb::findTrackerPcm("/", identity);
    line("tracker_pcm", trackerPcm ? trackerPcm->pcmName + " (card " +
                                         std::to_string(trackerPcm->cardIndex) + " \"" +
                                         trackerPcm->cardId + "\")"
                                   : "not found");
    auto trackerMidi = zero::usb::findTrackerMidi("/", identity);
    line("tracker_midi", trackerMidi && trackerMidi->found
                             ? trackerMidi->out.address() + " -> zero-os" +
                                   (trackerMidi->in.port >= 0
                                        ? " ; zero-os -> " + trackerMidi->in.address()
                                        : "")
                             : "not found");

    // Under-voltage / throttling flags (read-only). vcgencmd get_throttled is
    // the canonical source; dmesg under-voltage lines are the fallback.
    {
        std::string throttled = "unknown";
        FILE* p = popen("vcgencmd get_throttled 2>/dev/null", "r");
        if (p) {
            char buf[256] = {0};
            if (fgets(buf, sizeof(buf), p)) throttled = buf;
            while (!throttled.empty() && (throttled.back() == '\n' || throttled.back() == '\r'))
                throttled.pop_back();
            pclose(p);
        }
        if (throttled.empty() || throttled == "unknown") {
            FILE* d = popen("dmesg 2>/dev/null | grep -i 'under-voltage\\|Undervoltage' | tail -3",
                            "r");
            if (d) {
                std::string lines;
                char buf[512];
                while (fgets(buf, sizeof(buf), d)) lines += buf;
                pclose(d);
                throttled = lines.empty() ? "no under-voltage lines in dmesg (or dmesg unreadable)"
                                          : lines;
            }
        }
        line("undervoltage", throttled.empty() ? "unknown" : throttled);
    }

    // Connected USB devices (host mode), with VID:PID and product name.
    auto usbDevs = zero::usb::listUsbDevices("/");
    line("usb_devices_attached", std::to_string(usbDevs.size()));
    for (auto& d : usbDevs) {
        char vidpid[32];
        std::snprintf(vidpid, sizeof(vidpid), "%04x:%04x", d.vendorId, d.productId);
        line("  usb " + d.devPath, std::string(vidpid) + " " + d.product);
    }

#ifdef ZERO_HAS_ALSA
    auto cards = zero::AlsaAudioBackend::enumerateDevices();
    std::string cs;
    for (auto& c : cards) { if (!cs.empty()) cs += " | "; cs += c; }
    line("alsa_pcm_devices", cs.empty() ? "none" : cs);
#else
    line("alsa_pcm_devices", "(ALSA support not compiled in)");
#endif

    // ALSA sequencer clients (MIDI).
    std::string clients = readFile("/proc/asound/seq/clients");
    line("alsa_seq_present", clients.empty() ? "no" : "yes");

    if (json) std::printf("  \"done\": true\n}\n");
    return 0;
}
