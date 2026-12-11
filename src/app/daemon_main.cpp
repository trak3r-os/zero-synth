// ZERO-OS — daemon entry point (zero-os-daemon).
// Owns the active engine from the registry. MIDI (ALSA sequencer when
// available) drives it; audio goes to ALSA when available, otherwise an
// offline smoke render. Engine switching (panel ENGINE screen or a TRACK3R
// LINK restore) is prepared on the control thread and only switched to at a
// block boundary; the old engine is freed on the control thread. CC 21..24 map to the active engine's four macros
// (stable parameter IDs 21..24), CC 7 to its VOLUME descriptor.
//
// Profiles (see docs/USB_HOST.md / docs/USB_GADGET.md):
//   audioface  (default) — Pi Zero is a USB gadget plugged into the rpi-audio
//               Audioface (Pi 5 USB host). PCM comes from --pcm / ZERO_PCM.
//   standalone — Pi Zero is the USB HOST; the Polyend Tracker (TRACK3R-OS) is
//               plugged into the OTG data port and enumerated as UAC2 + USB
//               MIDI device. The Tracker's PCM and MIDI port are auto-detected
//               by stable identity (never by card index) unless overridden in
//               the config file. "No Tracker" is a recoverable device error:
//               the control thread retries with exponential backoff, counts
//               and reports attempts, and never crashes or spins. On disconnect
//               all voices are released (no stuck notes).
//
// Usage: zero-os-daemon [--engine <id>] [--preset <file.json>] [--seconds N]
//                       [--out <file.wav>] [--pcm <alsa-device>] [--midi-channel N]
//                       [--config <zero-os.conf>] [--profile audioface|standalone]
//                       [--block N] [--panel] [--no-link] [--offline | --require-alsa]
// --panel runs the local OLED panel (GPIO4/14/17 encoder+key, I2C-1 SSD1306
// 0x3C) on its own worker thread, off the audio path. Skipped silently on
// hosts without GPIO/I2C.
#include "app/telemetry_bridge.h"
#include "audio/alsa_backend.h"
#include "audio/offline_backend.h"
#include "core/app_config.h"
#include "core/engine_registry.h"
#include "core/engine_switcher.h"
#include "core/midi_event_queue.h"
#include "link/track3r_link.h"
#include "midi/alsa_midi_backend.h"
#include "presets/preset.h"
#include "ui/gpio_panel_input.h"
#include "ui/panel_model.h"
#include "ui/panel_worker.h"
#include "ui/ssd1306.h"
#include "usb/reconnect.h"
#include "usb/tracker_discovery.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <thread>

using namespace zero;

namespace {

std::string readTextFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

[[maybe_unused]] ParameterId findVolumeParamId(SynthEngine& engine) {
    for (const auto& d : engine.parameterDescriptors())
        if (d.name == "VOLUME") return d.id;
    return 0;
}

// Where the panel keeps its settings: systemd's StateDirectory when present, else $HOME.
std::string panelSettingsPath() {
    if (const char* state = std::getenv("STATE_DIRECTORY"); state && *state)
        return std::string(state) + "/panel.conf";
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::string(home) + "/.zero-os-panel.conf";
    return {};
}

volatile std::sig_atomic_t g_stopFlag = 0;
void onStopSignal(int) { g_stopFlag = 1; }

// Sleep in small slices so SIGINT/SIGTERM stay responsive during backoff.
// `idle` (optional) runs every slice: control-thread work that must not wait
// for the next audio session (a panel engine switch).
[[maybe_unused]] void interruptibleSleep(std::chrono::milliseconds total,
                                         const std::function<void()>& idle = {}) {
    auto deadline = std::chrono::steady_clock::now() + total;
    while (!g_stopFlag && std::chrono::steady_clock::now() < deadline) {
        if (idle) idle();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string engineId = "westcoast";
    std::string presetPath, outPath = "/tmp/zero-os-daemon-smoke.wav";
    std::string pcmDevice; // empty = resolve from profile/config/env
    double seconds = 2.0;
    int midiChannel = -1; // -1 = omni
    bool usePanel = false;
    bool offline = false;
    bool requireAlsa = false;
    bool useLink = true;
    std::string configPath = "/etc/zero-os/zero-os.conf";
    std::string profileOverride;
    unsigned int blockFrames = 256; // --block: audio period in frames

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return std::string(argv[++i]); };
        if (a == "--engine" && i + 1 < argc) engineId = next();
        else if (a == "--preset" && i + 1 < argc) presetPath = next();
        else if (a == "--seconds" && i + 1 < argc) seconds = std::atof(next().c_str());
        else if (a == "--out" && i + 1 < argc) outPath = next();
        else if (a == "--pcm" && i + 1 < argc) pcmDevice = next();
        else if (a == "--midi-channel" && i + 1 < argc) midiChannel = std::atoi(next().c_str());
        else if (a == "--config" && i + 1 < argc) configPath = next();
        else if (a == "--profile" && i + 1 < argc) profileOverride = next();
        else if (a == "--block" && i + 1 < argc) {
            // Smaller period = lower latency but less time per block; the
            // ALSA device may still negotiate a different value.
            const long v = std::atol(next().c_str());
            if (v < 32 || v > 2048) {
                std::fprintf(stderr, "--block must be between 32 and 2048 frames\n");
                return 1;
            }
            blockFrames = static_cast<unsigned int>(v);
        }
        else if (a == "--panel") usePanel = true;
        else if (a == "--offline") offline = true;
        else if (a == "--require-alsa") requireAlsa = true;
        else if (a == "--no-link") useLink = false;
        else if (a == "--help") {
            std::printf("zero-os-daemon [--engine id] [--preset file.json] [--seconds N] [--out file.wav] "
                        "[--pcm alsa-device] [--midi-channel N] [--config zero-os.conf] "
                        "[--profile audioface|standalone] [--block frames] [--panel] [--no-link] "
                        "[--offline | --require-alsa]\n");
            return 0;
        } else {
            std::fprintf(stderr, "unknown or incomplete option '%s'\n", a.c_str());
            return 1;
        }
    }
    if (offline && requireAlsa) {
        std::fprintf(stderr, "--offline and --require-alsa are mutually exclusive\n");
        return 1;
    }

    // Profile: --profile flag > config file > "audioface" default.
    AppConfig appConfig;
    if (!appConfig.loadFile(configPath))
        std::printf("[zero-os] config '%s' not readable, using defaults\n", configPath.c_str());
    std::string profile = !profileOverride.empty() ? profileOverride : appConfig.profile;
    if (!AppConfig::isValidProfile(profile)) {
        std::fprintf(stderr, "[zero-os] invalid profile '%s' (want audioface|standalone)\n",
                     profile.c_str());
        return 1;
    }
    // Explicit --pcm wins over everything. The ZERO_PCM env var (audioface
    // service default) applies to the audioface profile only; in standalone
    // the PCM comes from the config's tracker_pcm (auto-detected by default).
    if (pcmDevice.empty() && profile == "audioface") {
        if (const char* env = std::getenv("ZERO_PCM")) pcmDevice = env;
    }
    std::printf("[zero-os] profile: %s\n", profile.c_str());

    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);

    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create(engineId);
    if (!engine) {
        std::fprintf(stderr, "unknown engine '%s'\n", engineId.c_str());
        return 1;
    }
    std::printf("[zero-os] engine: %s v%s (%u voices max)\n", engine->info().id.c_str(),
                engine->info().version.c_str(), engine->info().maxVoices);

    const double sampleRate = 44100.0; // Tracker UAC2 negotiates 44.1 kHz
    unsigned int block = blockFrames; // mutable: the panel's PERIOD setting can change it at run time
    const char* blockSource = "default / --block";
    if (usePanel) {
        // The period chosen on the panel (Settings > PERIOD) wins over --block / ZERO_BLOCK.
        ui::PanelSettings saved;
        const std::string path = panelSettingsPath();
        if (!path.empty() && ui::loadPanelSettings(path, saved) && saved.blockFrames != 0) {
            block = saved.blockFrames;
            blockSource = "panel setting";
        }
    }
    std::printf("[zero-os] audio period: %u frames (%s)\n", block, blockSource);
    std::atomic<unsigned int> requestedBlock{block}; // set by the panel thread, read by the control loop
    if (!engine->initialize(sampleRate, block)) {
        std::fprintf(stderr, "[zero-os] engine failed to initialize at %.0f Hz\n", sampleRate);
        return 1;
    }

    if (!presetPath.empty()) {
        std::string text = readTextFile(presetPath);
        std::string err;
        // Validates the preset's engine id against the live engine before
        // applying any numeric parameter ids (engines reuse ids differently).
        if (loadPresetIntoEngine(text, *engine, err)) {
            std::printf("[zero-os] preset loaded (engine %s validated)\n", engineId.c_str());
        } else {
            std::fprintf(stderr, "[zero-os] preset rejected: %s\n", err.c_str());
            return 1;
        }
    }

    // Command path shared by MIDI and the panel: a bounded event queue plus a
    // lock-free single-slot preset channel. Both are declared before the panel
    // worker and the audio worker start, so neither path allocates or writes
    // the live engine off the audio thread.
    MidiEventQueue queue(1024);
    std::array<std::string, 2> presetSlots;
    std::atomic<unsigned int> presetHead{0};
    std::atomic<unsigned int> presetErrors{0};
    // Engine switches chosen on the panel: requested from the panel thread,
    // prepared on the control thread, switched to by the audio thread.
    EngineSwitcher engineSwitcher(EngineRegistry::instance());
    engineSwitcher.setFormat(sampleRate, block);

    // Local panel (optional, own worker thread; skipped when no GPIO/I2C).
    ui::PanelModel panel(EngineRegistry::instance(), "presets");
    panel.adoptExternalEngine(engine.get()); // panel edits hit the live engine
    // Panel writes go through the same command path as MIDI: macro edits as
    // CC 21..24 into the queue, preset loads through the lock-free slot that
    // the audio block hook drains. The panel thread never calls the engine.
    panel.setCommandSink([&](const ui::PanelCommand& cmd) {
        if (cmd.type == ui::PanelCommand::Type::SetParam) {
            queue.push(MidiEvent{MidiEventType::ControlChange, 0,
                                 static_cast<std::uint8_t>(cmd.param),
                                 static_cast<std::uint8_t>(std::lround(std::clamp(cmd.value, 0.0f, 1.0f) * 127.0f)),
                                 0, 0, {}});
        } else if (cmd.type == ui::PanelCommand::Type::SelectEngine) {
            engineSwitcher.request(cmd.engineId); // never creates an engine on the panel thread
        } else {
            unsigned int h = presetHead.load(std::memory_order_acquire);
            presetSlots[1 - h] = cmd.presetText; // write the unpublished slot
            presetHead.store(1 - h, std::memory_order_release);
        }
    });
    ui::GpioPanelInput gpioInput; // CLK=GPIO4, DT=GPIO14, KEY=GPIO17
    ui::Ssd1306Display oled;
    std::unique_ptr<ui::PanelWorker> panelWorker;
    if (usePanel && gpioInput.start() && oled.openI2c(1, 0x3C)) {
        panelWorker = std::make_unique<ui::PanelWorker>(panel, gpioInput, oled);
        // Brightness / auto-dim / flip / encoder direction persist across
        // restarts: systemd's StateDirectory when present, else $HOME.
        const std::string settingsPath = panelSettingsPath();
        panel.setActiveBlock(block); // what the PERIOD row shows until the user picks one
        panelWorker->setSettingsListener([&requestedBlock](const ui::PanelSettings& st) {
            if (st.blockFrames != 0) requestedBlock.store(st.blockFrames, std::memory_order_relaxed);
        });
        panelWorker->setSettingsPath(settingsPath);
        panelWorker->start();
        std::printf("[zero-os] local panel running (OLED 0x3C on i2c-1, encoder GPIO4/14/17, settings %s)\n",
                    settingsPath.empty() ? "not persisted" : settingsPath.c_str());
    } else if (usePanel) {
        std::printf("[zero-os] --panel requested but GPIO/I2C unavailable; headless\n");
    }

#ifdef ZERO_HAS_ALSA
    AlsaMidiBackend midi;
    AlsaAudioBackend audio;
    // Live DSP load / voices / xruns for the OLED, read by the panel thread (never the audio
    // thread). Set before any session starts; the panel is stopped before `audio` goes away.
    if (panelWorker) {
        panelWorker->setTelemetrySource(
            [bridge = TelemetryBridge{}, &audio, &queue](ui::PanelTelemetry& t, std::uint64_t nowMs) mutable {
                AudioTelemetrySnapshot snap;
                if (!audio.readTelemetry(snap)) return false;
                t = bridge.convert(snap, nowMs, queue.overflowed());
                return true;
            });
    }
    // Engines swapped out (panel switch or LINK restore), kept until the panel
    // thread no longer references them (see reapEngines). Control thread only.
    std::vector<std::unique_ptr<SynthEngine>> zombies;
    // Control thread: `next` is now the live engine (the audio thread renders it,
    // or no audio thread runs). Retire the old one and move the panel over.
    auto installLive = [&](std::unique_ptr<SynthEngine> next) {
        zombies.push_back(std::move(engine));
        engine = std::move(next);
        if (panelWorker) panel.postEngine(engine.get());
        else panel.adoptExternalEngine(engine.get());
    };
    // An engine can be deleted once the panel thread runs on the live one.
    auto reapEngines = [&] {
        if (!zombies.empty() && (!panelWorker || panel.adoptedEngine() == engine.get()))
            zombies.clear();
    };
    // Control thread: prepare an engine chosen on the panel (create + initialize,
    // off the audio thread). Returns true when one was staged.
    auto preparePanelEngine = [&] {
        std::string failedId;
        switch (engineSwitcher.prepare(&failedId)) {
        case EngineSwitcher::Prepared::Staged: return true;
        case EngineSwitcher::Prepared::Failed:
            std::fprintf(stderr, "[zero-os] panel engine switch failed: '%s' could not be created\n",
                         failedId.c_str());
            panel.postEngineRequestFailed();
            return false;
        case EngineSwitcher::Prepared::Nothing: break;
        }
        return false;
    };
    // No audio thread runs (between sessions, waiting for the host): the
    // control thread switches the engine itself. The next session's
    // openDevice() initializes it for the negotiated format.
    auto switchWhileStopped = [&] {
        preparePanelEngine();
        if (engineSwitcher.take()) {
            installLive(engineSwitcher.collect());
            std::printf("[zero-os] panel engine switch applied (no audio running): engine %s\n",
                        engine->info().id.c_str());
        }
        reapEngines();
    };

    // One full audio+MIDI session on an already-resolved PCM. Runs the audio
    // worker and the control poll loop until the device fails or a stop is
    // requested. Returns true if the exit was caused by a DEVICE error
    // (standalone: recoverable, retry with backoff).
    // Set by runSession once the PCM is open and the audio thread is about to run.
    bool sessionStreamed = false;
    auto runSession = [&](const std::string& pcmName,
                          const std::optional<usb::TrackerMidiInfo>& trackerMidi) -> bool {
        switchWhileStopped(); // a switch chosen while no session ran
        if (!midi.open()) return true;
        // Standalone: wire the Tracker's sequencer ports to ours.
        if (trackerMidi && trackerMidi->found) {
            if (!midi.connectFrom(trackerMidi->out.client, trackerMidi->out.port))
                std::fprintf(stderr, "[zero-os] warn: could not connect Tracker %s -> ZERO-OS\n",
                             trackerMidi->out.address().c_str());
            else
                std::printf("[zero-os] MIDI: Tracker %s -> ZERO-OS\n",
                            trackerMidi->out.address().c_str());
            if (trackerMidi->in.port >= 0) {
                if (midi.connectTo(trackerMidi->in.client, trackerMidi->in.port))
                    std::printf("[zero-os] MIDI: ZERO-OS -> Tracker %s (feedback/LINK SysEx)\n",
                                trackerMidi->in.address().c_str());
            }
        }
        if (!audio.openDevice(engine.get(), pcmName, sampleRate, block)) {
            audio.close();
            midi.close();
            return true;
        }
        std::printf("[zero-os] ALSA MIDI + audio running on '%s' (44.1 kHz, %u frames requested, %u negotiated)\n",
                    pcmName.c_str(), block, audio.periodFrames());
        sessionStreamed = true;
        // Bounded queue between the MIDI polling thread and the audio worker.
        // The audio thread owns the live engine and applies events at block
        // boundaries via the backend's block hook. The drain buffer is
        // allocated here, before the worker starts — the hook itself never
        // allocates.
        // Engine ownership: the control thread owns every engine (`engine` is
        // the live one); the audio thread works on the raw pointer `active`
        // and switches it only through EngineSwitcher::take() (panel) or
        // LinkSession::applyStaged() (LINK), then reports the swap. The
        // control thread takes ownership of the new engine and retires the
        // old one only after the panel let go of it. One swap is in flight at
        // a time: the audio thread does not switch again until the control
        // thread collected the previous switch, so `engine` is never wrong.
        SynthEngine* active = engine.get();
        std::atomic<bool> linkSwapUncollected{false};
        // Prepared engines must match what the device negotiated: process()
        // is called with periodFrames() frames per block.
        engineSwitcher.setFormat(audio.sampleRate(), audio.periodFrames());
        ParameterId volId = findVolumeParamId(*active);
        std::vector<MidiEvent> blockEvents;
        blockEvents.reserve(64);
        unsigned int lastPresetHead = presetHead.load(std::memory_order_acquire);
        // TRACK3R LINK session: SysEx is handled on the control (poll) thread;
        // staged restores are applied here at the render boundary and acked
        // after the swap; snapshot reads are answered from values the audio
        // thread copies here (never read from the control thread).
        link::LinkSession linkSession(EngineRegistry::instance(), "zero-os-pizero", audio.sampleRate(),
                                      audio.periodFrames());
        linkSession.setCurrentEngine(engine->info().id);
        audio.setBlockHook([&] {
            if (queue.overflowed()) {
                // Dropped events may include a Note Off: panic so no note
                // can sustain forever.
                queue.clearOverflow();
                active->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 120, 0, 0, 0, {}});
            }
            // Preset command from the panel (validated loader, audio thread).
            unsigned int h = presetHead.load(std::memory_order_acquire);
            if (h != lastPresetHead) {
                std::string err;
                if (!loadPresetIntoEngine(presetSlots[h], *active, err)) ++presetErrors;
                lastPresetHead = h;
            }
            // Engine chosen on the panel: prepared on the control thread,
            // switched to here; the control thread takes it over and frees
            // the old one. take() waits while its previous switch is uncollected.
            if (!linkSwapUncollected.load(std::memory_order_acquire)) {
                if (SynthEngine* next = engineSwitcher.take()) {
                    active = next;
                    audio.setEngine(active);
                    volId = findVolumeParamId(*active);
                }
            }
            // TRACK3R LINK at the render boundary: answer a snapshot request,
            // then apply a staged restore (same handoff as above). Held back
            // while a switch waits to be collected.
            linkSession.serviceSnapshot(*active);
            if (!linkSwapUncollected.load(std::memory_order_acquire) && !engineSwitcher.uncollected()) {
                SynthEngine* next = nullptr;
                if (linkSession.applyStaged(*active, next) && next) {
                    active = next;
                    audio.setEngine(active);
                    volId = findVolumeParamId(*active);
                    linkSwapUncollected.store(true, std::memory_order_release);
                }
            }
            blockEvents.clear();
            queue.drain(blockEvents, 64); // bounded drain into preallocated storage
            for (auto& ev : blockEvents) {
                if (ev.type == MidiEventType::ControlChange && ev.data1 == 7 && volId != 0)
                    active->setParameter(volId, ev.data2 / 127.0f);
                else if (ev.type != MidiEventType::SysEx)
                    active->handleEvent(ev);
            }
        });
        // Control side of a restore: take over the engine the audio thread
        // switched to, move the panel onto it, send the deferred ACK.
        auto collectLink = [&] {
            std::vector<std::vector<std::uint8_t>> replies;
            std::unique_ptr<SynthEngine> newLive;
            if (linkSession.collectApplied(newLive, replies) && newLive) {
                installLive(std::move(newLive)); // the audio thread already left the old one
                linkSwapUncollected.store(false, std::memory_order_release);
                std::printf("[zero-os] LINK restore applied: engine %s\n", engine->info().id.c_str());
            }
            for (auto& r : replies) midi.sendSysEx(r);
        };
        // Control side of a panel switch: same takeover, and LINK learns which
        // engine is live (a later restore for it applies its parameters there).
        auto collectPanelEngine = [&] {
            if (auto next = engineSwitcher.collect()) {
                installLive(std::move(next));
                linkSession.setCurrentEngine(engine->info().id);
                std::printf("[zero-os] panel engine switch applied: engine %s\n", engine->info().id.c_str());
            }
        };
        std::atomic<bool> running{true};
        std::thread audioThread([&] {
            audio.run();
            running = false;
        });
        std::vector<MidiEvent> events;
        // Audioface profile: the host's USB MIDI arrives on the gadget's `f_midi` sequencer
        // client; wire it to our port (and ours back to it). Re-checked every 2 s so a gadget
        // that binds after the daemon, or is re-created, gets connected without a restart.
        const bool wireGadgetMidi = !trackerMidi;
        bool gadgetMidiLogged = false;
        auto nextGadgetCheck = std::chrono::steady_clock::now();
        while (running && !g_stopFlag && requestedBlock.load(std::memory_order_relaxed) == block) {
            if (wireGadgetMidi && std::chrono::steady_clock::now() >= nextGadgetCheck) {
                nextGadgetCheck += std::chrono::seconds(2);
                const bool connected = midi.connectGadgetMidi();
                if (connected && !gadgetMidiLogged)
                    std::printf("[zero-os] MIDI: USB gadget port f_midi <-> ZERO-OS connected\n");
                gadgetMidiLogged = connected;
            }
            midi.poll(events);
            for (auto& ev : events) {
                if (ev.type == MidiEventType::SysEx && !ev.sysex.empty()) {
                    // TRACK3R LINK: handled on this control thread, replies sent
                    // back over MIDI out; never queued into the audio path.
                    std::vector<std::vector<std::uint8_t>> replies;
                    if (useLink) linkSession.handleSysEx(ev.sysex, replies);
                    for (auto& r : replies) midi.sendSysEx(r);
                    continue;
                }
                if (midiChannel >= 0 && ev.channel != midiChannel && ev.type != MidiEventType::Clock)
                    continue;
                queue.push(ev); // bounded: drops + latches overflow, never blocks
            }
            events.clear();
            std::vector<std::vector<std::uint8_t>> pending;
            linkSession.pollReplies(pending); // a finished snapshot read
            for (auto& r : pending) midi.sendSysEx(r);
            collectPanelEngine();
            collectLink();
            preparePanelEngine();
            reapEngines();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        audio.stop();
        if (audioThread.joinable()) audioThread.join();
        collectPanelEngine(); // a switch applied just before the stop still hands over its engine
        collectLink();
        // Device error or stop: release every voice so no note can sustain
        // into a disconnected Tracker. Safe here — the audio thread is joined.
        engine->reset();
        const AudioBackendStats& st = audio.stats();
        std::printf("[zero-os] audio stopped: frames=%lu xruns=%lu clips=%u peak=%.3f "
                    "worst_block_ms=%.2f budget_ms=%.2f\n",
                    st.framesRendered, st.xruns, st.clipCount, st.peakLevel,
                    st.maxBlockSeconds * 1000.0, audio.periodFrames() * 1000.0 / sampleRate);
        if (presetErrors.load() > 0)
            std::fprintf(stderr, "[zero-os] panel preset commands rejected: %u\n",
                         presetErrors.load());
        audio.close();
        midi.close();
        return !g_stopFlag; // true = device error (recoverable), false = clean stop
    };

    if (profile == "standalone") {
        // USB host profile: discover the Tracker by stable identity on this
        // control thread (never in the audio thread), then run sessions with
        // backoff. "No Tracker" (boot before it powers up, or live unplug) is
        // a recoverable device error: counted, reported, retried — never a
        // crash, never a spin.
        usb::TrackerIdentity identity;
        identity.vendorId = appConfig.trackerVid;
        identity.productId = appConfig.trackerPid;
        usb::ReconnectController reconn;
        bool pcmFixed = !pcmDevice.empty(); // --pcm / ZERO_PCM override: no discovery
        while (!g_stopFlag) {
            auto now = usb::ReconnectController::Clock::now();
            if (!reconn.shouldAttempt(now)) {
                interruptibleSleep(reconn.delayUntilNext(now), switchWhileStopped);
                continue;
            }
            reconn.beginAttempt(now);
            std::string pcm = pcmDevice;
            if (!pcmFixed || pcm == "auto") {
                if (appConfig.trackerPcm != "auto") {
                    pcm = appConfig.trackerPcm; // explicit PCM from config
                } else {
                    auto t = usb::findTrackerPcm("/", identity);
                    if (!t) {
                        auto d = reconn.onFailure(now);
                        std::fprintf(stderr,
                                     "[zero-os] Tracker not found (attempt %llu, %llu failures); "
                                     "retry in %lld ms — is the Tracker powered and in AUDIO mode "
                                     "with USB RETURN enabled?\n",
                                     (unsigned long long)reconn.attempts(),
                                     (unsigned long long)reconn.failures(), (long long)d.count());
                        interruptibleSleep(d, switchWhileStopped);
                        continue;
                    }
                    pcm = t->pcmName;
                    std::printf("[zero-os] Tracker PCM detected: %s (card %d \"%s\", USB %04x:%04x)\n",
                                pcm.c_str(), t->cardIndex, t->cardId.c_str(), t->vendorId,
                                t->productId);
                }
            }
            // MIDI port: auto-detect, or explicit "client:port[,client:port]"
            // (first = Tracker->ZERO-OS, second = ZERO-OS->Tracker).
            std::optional<usb::TrackerMidiInfo> trackerMidi;
            if (appConfig.trackerMidi == "auto") {
                trackerMidi = usb::findTrackerMidi("/", identity);
                if (!trackerMidi || !trackerMidi->found)
                    std::fprintf(stderr, "[zero-os] Tracker MIDI port not found; continuing "
                                         "audio-only (attempt %llu)\n",
                                 (unsigned long long)reconn.attempts());
            } else {
                usb::TrackerMidiInfo m;
                std::string spec = appConfig.trackerMidi;
                auto comma = spec.find(',');
                std::string inSpec = spec.substr(0, comma);
                auto c1 = inSpec.find(':');
                if (c1 != std::string::npos) {
                    m.out.client = std::atoi(inSpec.c_str());
                    m.out.port = std::atoi(inSpec.c_str() + c1 + 1);
                    m.out.clientName = "config";
                    m.found = true;
                }
                if (comma != std::string::npos) {
                    std::string outSpec = spec.substr(comma + 1);
                    auto c2 = outSpec.find(':');
                    if (c2 != std::string::npos) {
                        m.in.client = std::atoi(outSpec.c_str());
                        m.in.port = std::atoi(outSpec.c_str() + c2 + 1);
                        m.in.clientName = "config";
                    }
                }
                if (m.found) trackerMidi = m;
            }
            bool deviceError = runSession(pcm, trackerMidi);
            if (g_stopFlag) break;
            if (requestedBlock.load() != block) { // the user changed the period on the panel: reopen now
                std::printf("[zero-os] audio period changed on the panel: %u -> %u frames\n", block,
                            requestedBlock.load());
                block = requestedBlock.load();
                continue;
            }
            reconn.takeAllNotesOff(); // latched by onFailure; engine->reset() already ran
            auto d = reconn.onFailure(usb::ReconnectController::Clock::now());
            std::fprintf(stderr,
                         "[zero-os] Tracker session ended (device error, attempt %llu, %llu "
                         "failures); retry in %lld ms\n",
                         (unsigned long long)reconn.attempts(),
                         (unsigned long long)reconn.failures(), (long long)d.count());
            (void)deviceError;
            interruptibleSleep(d, switchWhileStopped);
        }
        if (panelWorker) { panelWorker->stop(); gpioInput.stop(); oled.closeI2c(); }
        std::printf("[zero-os] standalone profile stopped (attempts=%llu failures=%llu)\n",
                    (unsigned long long)reconn.attempts(), (unsigned long long)reconn.failures());
        return 0;
    }

    // audioface profile (USB gadget towards the rpi-audio Audioface host).
    // Appliance mode: an audio open failure is a recoverable device error
    // (e.g. gadget not enumerated yet) — retry with backoff before falling
    // back to the offline smoke render.
    if (pcmDevice.empty()) pcmDevice = "default";
    // The PCM can be unavailable (gadget not enumerated yet) or stop streaming (the USB host
    // is not capturing: a UAC2 gadget only accepts audio while the host streams). Neither ends
    // the daemon: reopen with backoff (1 s up to 10 s), so the panel and the MIDI wiring stay
    // up and playing resumes as soon as the host streams. Without --require-alsa the old
    // behaviour stays: after 30 failed opens fall back to the offline smoke render.
    bool everStreamed = false;
    if (!offline) {
        usb::ReconnectController::Config rc;
        rc.minDelay = std::chrono::milliseconds(1000);
        rc.maxDelay = std::chrono::milliseconds(10000);
        usb::ReconnectController reconn(rc);
        unsigned openFailures = 0;
        while (!g_stopFlag) {
            sessionStreamed = false;
            const auto began = usb::ReconnectController::Clock::now();
            reconn.beginAttempt(began);
            (void)runSession(pcmDevice, std::nullopt);
            if (g_stopFlag) break;
            everStreamed = everStreamed || sessionStreamed;
            if (requestedBlock.load() != block) { // the user changed the period on the panel: reopen now
                std::printf("[zero-os] audio period changed on the panel: %u -> %u frames\n", block,
                            requestedBlock.load());
                block = requestedBlock.load();
                continue;
            }
            const auto now = usb::ReconnectController::Clock::now();
            if (!sessionStreamed) {
                ++openFailures;
                if (!requireAlsa && openFailures >= 30) break;
            } else if (now - began > std::chrono::seconds(5)) {
                reconn.onConnected(now); // a healthy session: restart the backoff from 1 s
                openFailures = 0;
            }
            reconn.takeAllNotesOff();
            const auto d = reconn.onFailure(now);
            std::fprintf(stderr,
                         "[zero-os] %s on '%s' (attempt %llu); retrying in %lld ms\n",
                         sessionStreamed ? "audio stopped (device error or host not streaming)"
                                         : "audio/MIDI open failed",
                         pcmDevice.c_str(), (unsigned long long)reconn.attempts(),
                         (long long)d.count());
            interruptibleSleep(d, switchWhileStopped);
        }
        if (everStreamed || g_stopFlag) {
            if (panelWorker) { panelWorker->stop(); gpioInput.stop(); oled.closeI2c(); }
            return 0;
        }
    }
    if (!offline) std::fprintf(stderr, "[zero-os] ALSA unavailable after retries\n");
#else
    if (!offline) std::fprintf(stderr, "[zero-os] built without ALSA\n");
    (void)useLink;
    (void)profile;
    (void)midiChannel;
#endif
    if (requireAlsa) {
        if (panelWorker) { panelWorker->stop(); gpioInput.stop(); oled.closeI2c(); }
        return 1;
    }
    // Offline smoke path: note on at frame 0 (AFTER initialize, via scheduled
    // events), note off at 60% so the render contains both attack and release.
    OfflineAudioBackend backend;
    const unsigned long total = static_cast<unsigned long>(seconds * sampleRate);
    std::vector<std::pair<unsigned long, MidiEvent>> events = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 60, 115, 0, 0, {}}},
        {static_cast<unsigned long>(total * 0.6),
         MidiEvent{MidiEventType::NoteOff, 0, 60, 0, 0, 0, {}}},
    };
    bool ok = backend.renderToFile(engine.get(), sampleRate, block, seconds, outPath, events);
    const AudioBackendStats& st = backend.stats();
    // Audibility check: the smoke render must produce a real peak and release.
    bool audible = ok && st.peakLevel > 0.05f && st.framesRendered == total;
    std::printf("[zero-os] smoke render %s -> %s (peak=%.3f frames=%lu clips=%u)\n",
                audible ? "OK" : "FAILED", outPath.c_str(), st.peakLevel, st.framesRendered,
                st.clipCount);
    if (panelWorker) { panelWorker->stop(); gpioInput.stop(); oled.closeI2c(); }
    return audible ? 0 : 1;
}
