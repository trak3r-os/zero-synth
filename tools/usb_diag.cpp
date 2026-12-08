// ZERO-OS — usb-diag: USB/MIDI/audio diagnostics for the Raspberry Pi Zero.
// On Linux it inspects ConfigFS gadget state, ALSA cards/seq clients and USB
// device presence. On hosts without ALSA it reports what it can and exits 0.
// Usage: zero-usb-diag [--json]
#include <cstdio>
#include <cstring>
#include <string>

#ifdef ZERO_HAS_ALSA
#include "audio/alsa_backend.h"
#endif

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

    // USB host side: is the OTG controller in host mode?
    std::string usbMode = readFile("/sys/devices/platform/soc/20980000.usb/mode");
    if (usbMode.empty()) usbMode = readFile("/sys/class/usb_role/usb0/role");
    line("otg_role", usbMode.empty() ? "unknown" : usbMode);

    // Connected USB devices (host mode).
    auto devs = listDir("/sys/bus/usb/devices");
    int count = 0;
    for (auto& d : devs) {
        if (d.find(':') == std::string::npos) ++count; // skip interfaces
    }
    line("usb_devices_attached", std::to_string(count));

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
