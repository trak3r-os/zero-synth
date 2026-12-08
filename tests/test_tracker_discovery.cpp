// ZERO-OS — tests for Tracker discovery/parsing (standalone profile).
// Uses fixture copies of /proc/asound/cards, /proc/asound/seq/clients and a
// sysfs-like tree under tests/fixtures (ZERO_FIXTURES_DIR).
#include "test_framework.h"
#include "usb/tracker_discovery.h"

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace zero;

#ifndef ZERO_FIXTURES_DIR
#define ZERO_FIXTURES_DIR "tests/fixtures"
#endif

namespace {
std::string fixture(const std::string& rel) { return std::string(ZERO_FIXTURES_DIR) + "/" + rel; }
std::string slurp(const std::string& path) {
    std::ifstream f(path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
} // namespace

ZERO_TEST(TrackerDiscovery, ParseAsoundCards) {
    auto cards = usb::parseAsoundCards(slurp(fixture("proc/asound/cards")));
    ZERO_CHECK(cards.size() == 2);
    ZERO_CHECK(cards[0].index == 0 && cards[0].id == "Loopback" && cards[0].driver == "Loopback");
    ZERO_CHECK(cards[1].index == 1 && cards[1].id == "TRACK3R" && cards[1].driver == "USB-Audio");
    ZERO_CHECK(cards[1].longName.find("TRACK3R-OS UAC2") != std::string::npos);
    ZERO_CHECK(cards[1].longName.find("Polyend Tracker") != std::string::npos);
}

ZERO_TEST(TrackerDiscovery, ParseSeqClientsCaps) {
    auto ports = usb::parseSeqClients(slurp(fixture("proc/asound/seq/clients")));
    // System Timer/Announce, Midi Through, TRACK3R x2, zero-os x1.
    ZERO_CHECK(ports.size() == 6);
    const usb::SeqPortInfo* trackerOut = nullptr;
    const usb::SeqPortInfo* trackerIn = nullptr;
    for (auto& p : ports) {
        if (p.client == 24 && p.port == 0) trackerOut = &p;
        if (p.client == 24 && p.port == 1) trackerIn = &p;
    }
    ZERO_CHECK(trackerOut && trackerOut->canRead && !trackerOut->canWrite);
    ZERO_CHECK(trackerIn && trackerIn->canWrite && !trackerIn->canRead);
    ZERO_CHECK(trackerOut->address() == "24:0");
    ZERO_CHECK(trackerIn->address() == "24:1");
}

ZERO_TEST(TrackerDiscovery, FindTrackerPcmByStableIdentity) {
    auto pcm = usb::findTrackerPcm(fixture(""), usb::TrackerIdentity{});
    ZERO_CHECK(pcm.has_value());
    ZERO_CHECK(pcm->cardIndex == 1);
    ZERO_CHECK(pcm->cardId == "TRACK3R");
    // PCM name is by card ID, not index — stable across re-enumeration.
    ZERO_CHECK(pcm->pcmName == "hw:TRACK3R,0");
    // VID:PID cross-checked from the sysfs-like tree.
    ZERO_CHECK(pcm->vendorId == 0x1234 && pcm->productId == 0x5678);
}

ZERO_TEST(TrackerDiscovery, PcmNameIndependentOfCardIndex) {
    // Same Tracker enumerated as card 0 must still resolve to hw:TRACK3R,0.
    std::string alt = " 0 [TRACK3R        ]: USB-Audio - TRACK3R-OS UAC2\n"
                      "                      Polyend Tracker at usb-3f980000.usb-1, full speed\n";
    auto cards = usb::parseAsoundCards(alt);
    ZERO_CHECK(cards.size() == 1 && cards[0].index == 0 && cards[0].id == "TRACK3R");
    ZERO_CHECK("hw:" + cards[0].id + ",0" == "hw:TRACK3R,0");
}

ZERO_TEST(TrackerDiscovery, VendorFilterRejectsMismatch) {
    usb::TrackerIdentity id;
    id.vendorId = 0x1234;
    id.productId = 0x5678;
    ZERO_CHECK(usb::findTrackerPcm(fixture(""), id).has_value());
    id.vendorId = 0x9999; // wrong VID: name matches but sysfs says otherwise
    ZERO_CHECK(!usb::findTrackerPcm(fixture(""), id).has_value());
}

ZERO_TEST(TrackerDiscovery, NoTrackerReturnsNullopt) {
    // Fixture tree with only the Loopback card.
    std::string root = fixture("empty-root");
    std::filesystem::create_directories(root + "/proc/asound");
    {
        std::ofstream f(root + "/proc/asound/cards");
        f << " 0 [Loopback       ]: Loopback - ALSA Loopback\n";
    }
    ZERO_CHECK(!usb::findTrackerPcm(root, usb::TrackerIdentity{}).has_value());
    std::filesystem::remove_all(root);
}

ZERO_TEST(TrackerDiscovery, FindTrackerMidiPorts) {
    auto m = usb::findTrackerMidi(fixture(""), usb::TrackerIdentity{});
    ZERO_CHECK(m.has_value() && m->found);
    ZERO_CHECK(m->out.client == 24 && m->out.port == 0 && m->out.canRead);
    ZERO_CHECK(m->in.client == 24 && m->in.port == 1 && m->in.canWrite);
    ZERO_CHECK(m->out.portName.find("MIDI") != std::string::npos);
}

ZERO_TEST(TrackerDiscovery, NoTrackerMidiReturnsNullopt) {
    std::string root = fixture("empty-root2");
    std::filesystem::create_directories(root + "/proc/asound/seq");
    {
        std::ofstream f(root + "/proc/asound/seq/clients");
        f << "Client   0 : \"System\" [Kernel Legacy]\n  Port   0 : \"Timer\" (Rwe-) [In/Out]\n";
    }
    ZERO_CHECK(!usb::findTrackerMidi(root, usb::TrackerIdentity{}).has_value());
    std::filesystem::remove_all(root);
}

ZERO_TEST(TrackerDiscovery, ListUsbDevicesSkipsInterfaces) {
    auto devs = usb::listUsbDevices(fixture(""));
    ZERO_CHECK(devs.size() == 1); // "1-1:1.0" (interface) must be skipped
    ZERO_CHECK(devs[0].devPath == "1-1");
    ZERO_CHECK(devs[0].vendorId == 0x1234 && devs[0].productId == 0x5678);
    ZERO_CHECK(devs[0].product == "TRACK3R-OS");
}
