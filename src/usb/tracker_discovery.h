// ZERO-OS — Polyend Tracker discovery (standalone / USB-host profile).
//
// Locates the Tracker's ALSA PCM and ALSA sequencer MIDI ports by STABLE
// identity (USB vendor/product and card id/name), never by card index.
// All functions take a filesystem `root` (default "/") so the parsing and
// detection logic is testable against fixture trees on any host.
//
// These run on the daemon CONTROL thread only — never in the audio thread
// (AGENTS.md: no file I/O or device probing in the audio thread).
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace zero::usb {

// How the Tracker is recognised. Default: by card/client name substring
// (the TRACK3R-OS UAC2/MIDI descriptors name the device "TRACK3R").
// vendorId/productId, when non-zero, are additionally cross-checked against
// sysfs (…/sys/class/sound/cardN/device/idVendor). The exact VID:PID of the
// Tracker is NOT verified in this repo — set it via config when known.
struct TrackerIdentity {
    std::vector<std::string> namePatterns{"track3r", "tracker", "polyend"};
    int vendorId = 0;  // USB VID, 0 = do not cross-check
    int productId = 0; // USB PID, 0 = do not cross-check
    bool matchesName(const std::string& name) const;
};

struct AlsaCardInfo {
    int index = -1;
    std::string id;       // short card id, e.g. "TRACK3R" (no spaces)
    std::string driver;   // e.g. "USB-Audio"
    std::string longName; // second line of /proc/asound/cards, e.g. the USB product string
};

struct UsbDeviceInfo {
    std::string devPath; // sysfs entry, e.g. "1-1" (interfaces contain ':' and are skipped)
    int vendorId = 0;
    int productId = 0;
    std::string product;
    std::string manufacturer;
};

// The Tracker's playback PCM (UAC2 OUT = Tracker "USB RETURN" input).
struct TrackerPcmInfo {
    int cardIndex = -1;
    std::string cardId;   // stable identity, e.g. "TRACK3R"
    std::string cardName; // long name
    std::string pcmName;  // ALSA PCM by card ID (stable across re-enumeration): "hw:TRACK3R,0"
    int device = 0;
    int vendorId = 0;  // from sysfs when resolvable, else 0
    int productId = 0;
};

struct SeqPortInfo {
    int client = -1;
    int port = -1;
    std::string clientName;
    std::string portName;
    // Capability flags as printed in /proc/asound/seq/clients, e.g. "(R-e-)".
    // Verified on a live sequencer (2026-12-08): uppercase R/W mark the
    // READ/WRITE capabilities; lowercase r/w appear for user-space clients.
    // A port with read capability is a SOURCE (Tracker -> ZERO-OS); a port
    // with write capability is a SINK (ZERO-OS -> Tracker).
    bool canRead = false;
    bool canWrite = false;
    std::string address() const { return std::to_string(client) + ":" + std::to_string(port); }
};

struct TrackerMidiInfo {
    bool found = false;
    SeqPortInfo out; // Tracker MIDI out: connect Tracker -> ZERO-OS from this port
    SeqPortInfo in;  // Tracker MIDI in: connect ZERO-OS -> Tracker to this port (may be absent)
};

// --- Pure parsers (string in, structured out) — unit-testable, no I/O. ---
std::vector<AlsaCardInfo> parseAsoundCards(const std::string& text);
std::vector<SeqPortInfo> parseSeqClients(const std::string& text);

// --- Filesystem discovery against `root` (default "/"). Control thread only. ---
std::vector<AlsaCardInfo> readAsoundCards(const std::string& root = "/");
std::vector<UsbDeviceInfo> listUsbDevices(const std::string& root = "/");
std::optional<TrackerPcmInfo> findTrackerPcm(const std::string& root,
                                             const TrackerIdentity& identity = {});
std::optional<TrackerMidiInfo> findTrackerMidi(const std::string& root,
                                               const TrackerIdentity& identity = {});

} // namespace zero::usb
