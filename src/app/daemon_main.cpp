// ZERO-OS — daemon entry point (zero-os-daemon).
// Owns the active engine from the registry. MIDI (ALSA sequencer when
// available) drives it; audio goes to ALSA when available, otherwise an
// offline smoke render. Engine switching happens between blocks, never in
// the audio path. CC 21..24 map to the active engine's four macros
// (stable parameter IDs 21..24), CC 7 to its VOLUME descriptor.
//
// Usage: zero-os-daemon [--engine <id>] [--preset <file.json>] [--seconds N]
//                       [--out <file.wav>] [--pcm <alsa-device>] [--midi-channel N] [--panel]
// --panel runs the local OLED panel (GPIO4/14/17 encoder+key, I2C-1 SSD1306
// 0x3C) on its own worker thread, off the audio path. Skipped silently on
// hosts without GPIO/I2C.
#include "audio/alsa_backend.h"
#include "audio/offline_backend.h"
#include "core/engine_registry.h"
#include "core/midi_event_queue.h"
#include "link/track3r_link.h"
#include "midi/alsa_midi_backend.h"
#include "presets/preset.h"
#include "ui/gpio_panel_input.h"
#include "ui/panel_model.h"
#include "ui/panel_worker.h"
#include "ui/ssd1306.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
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

ParameterId findVolumeParamId(SynthEngine& engine) {
    for (const auto& d : engine.parameterDescriptors())
        if (d.name == "VOLUME") return d.id;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::string engineId = "westcoast";
    std::string presetPath, outPath = "/tmp/zero-os-daemon-smoke.wav";
    std::string pcmDevice = "default";
    double seconds = 2.0;
    int midiChannel = -1; // -1 = omni
    bool usePanel = false;
    bool offline = false;
    bool requireAlsa = false;
    bool useLink = true;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return std::string(argv[++i]); };
        if (a == "--engine" && i + 1 < argc) engineId = next();
        else if (a == "--preset" && i + 1 < argc) presetPath = next();
        else if (a == "--seconds" && i + 1 < argc) seconds = std::atof(next().c_str());
        else if (a == "--out" && i + 1 < argc) outPath = next();
        else if (a == "--pcm" && i + 1 < argc) pcmDevice = next();
        else if (a == "--midi-channel" && i + 1 < argc) midiChannel = std::atoi(next().c_str());
        else if (a == "--panel") usePanel = true;
        else if (a == "--offline") offline = true;
        else if (a == "--require-alsa") requireAlsa = true;
        else if (a == "--no-link") useLink = false;
        else if (a == "--help") {
            std::printf("zero-os-daemon [--engine id] [--preset file.json] [--seconds N] [--out file.wav] "
                        "[--pcm alsa-device] [--midi-channel N] [--panel] [--no-link] "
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

    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create(engineId);
    if (!engine) {
        std::fprintf(stderr, "unknown engine '%s'\n", engineId.c_str());
        return 1;
    }
    std::printf("[zero-os] engine: %s v%s (%u voices max)\n", engine->info().id.c_str(),
                engine->info().version.c_str(), engine->info().maxVoices);

    const double sampleRate = 44100.0; // Tracker UAC2 negotiates 44.1 kHz
    const unsigned int block = 256;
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
                                 static_cast<std::uint8_t>(std::clamp(cmd.value, 0.0f, 1.0f) * 127.0f),
                                 0, 0, {}});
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
        std::string settingsPath;
        if (const char* state = std::getenv("STATE_DIRECTORY"); state && *state) {
            settingsPath = std::string(state) + "/panel.conf";
        } else if (const char* home = std::getenv("HOME"); home && *home) {
            settingsPath = std::string(home) + "/.zero-os-panel.conf";
        }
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
    // Appliance mode: an audio open failure is a recoverable device error
    // (e.g. gadget not enumerated yet) — retry with backoff before falling
    // back to the offline smoke render.
    bool opened = false;
    for (int attempt = 0; attempt < 30 && !offline; ++attempt) {
        if (midi.open() && audio.openDevice(engine.get(), pcmDevice, sampleRate, block)) {
            opened = true;
            break;
        }
        audio.close();
        midi.close();
        std::fprintf(stderr, "[zero-os] audio/MIDI open failed (pcm '%s'), retrying (%d/30)...\n",
                     pcmDevice.c_str(), attempt + 1);
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    if (opened) {
        std::printf("[zero-os] ALSA MIDI + audio running on '%s' (44.1 kHz, %u frames)\n",
                    pcmDevice.c_str(), block);
        // Bounded queue between the MIDI polling thread and the audio worker.
        // The audio thread owns the live engine and applies events at block
        // boundaries via the backend's block hook. The drain buffer is
        // allocated here, before the worker starts — the hook itself never
        // allocates.
        ParameterId volId = findVolumeParamId(*engine);
        std::vector<MidiEvent> blockEvents;
        blockEvents.reserve(64);
        unsigned int lastPresetHead = presetHead.load(std::memory_order_acquire);
        // TRACK3R LINK session: SysEx is handled on the control (poll) thread;
        // staged restores are applied here at the render boundary and acked
        // after the swap. Swapped-out engines are retired on the poll thread.
        link::LinkSession linkSession(EngineRegistry::instance(), "zero-os-pizero", sampleRate, block);
        std::atomic<bool> restoreApplied{false};
        std::atomic<SynthEngine*> retiredEngine{nullptr};
        audio.setBlockHook([&] {
            if (queue.overflowed()) {
                // Dropped events may include a Note Off: panic so no note
                // can sustain forever.
                queue.clearOverflow();
                engine->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 120, 0, 0, 0, {}});
            }
            // Preset command from the panel (validated loader, audio thread).
            unsigned int h = presetHead.load(std::memory_order_acquire);
            if (h != lastPresetHead) {
                std::string err;
                if (!loadPresetIntoEngine(presetSlots[h], *engine, err)) ++presetErrors;
                lastPresetHead = h;
            }
            // Apply a staged TRACK3R LINK restore at the render boundary.
            std::unique_ptr<SynthEngine> newEngine;
            if (linkSession.applyStaged(*engine, newEngine)) {
                if (newEngine) {
                    retiredEngine.store(engine.release()); // retired off the audio thread
                    engine.reset(newEngine.release());
                    panel.adoptExternalEngine(engine.get()); // keep the panel on the live engine
                }
                restoreApplied.store(true, std::memory_order_release);
            }
            blockEvents.clear();
            queue.drain(blockEvents, 64); // bounded drain into preallocated storage
            for (auto& ev : blockEvents) {
                if (ev.type == MidiEventType::ControlChange && ev.data1 == 7 && volId != 0)
                    engine->setParameter(volId, ev.data2 / 127.0f);
                else if (ev.type != MidiEventType::SysEx)
                    engine->handleEvent(ev);
            }
        });
        std::atomic<bool> running{true};
        std::thread audioThread([&] {
            audio.run();
            running = false;
        });
        std::vector<MidiEvent> events;
        while (running) {
            midi.poll(events);
            for (auto& ev : events) {
                if (ev.type == MidiEventType::SysEx && !ev.sysex.empty()) {
                    // TRACK3R LINK: handled on this control thread, replies sent
                    // back over MIDI out; never queued into the audio path.
                    std::vector<std::vector<std::uint8_t>> replies;
                    if (useLink) linkSession.handleSysEx(ev.sysex, engine.get(), replies);
                    for (auto& r : replies) midi.sendSysEx(r);
                    continue;
                }
                if (midiChannel >= 0 && ev.channel != midiChannel && ev.type != MidiEventType::Clock)
                    continue;
                queue.push(ev); // bounded: drops + latches overflow, never blocks
            }
            events.clear();
            // Retire engines swapped out at the last render boundary (off the
            // audio thread) and acknowledge applied restores after the swap.
            if (SynthEngine* old = retiredEngine.exchange(nullptr)) delete old;
            if (restoreApplied.exchange(false)) {
                linkSession.endpoint().markRestoreApplied();
                std::vector<std::vector<std::uint8_t>> replies;
                if (linkSession.endpoint().acknowledge(replies))
                    for (auto& r : replies) midi.sendSysEx(r);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        audio.stop();
        if (audioThread.joinable()) audioThread.join();
        const AudioBackendStats& st = audio.stats();
        std::printf("[zero-os] audio stopped: frames=%lu xruns=%lu clips=%u peak=%.3f\n",
                    st.framesRendered, st.xruns, st.clipCount, st.peakLevel);
        if (presetErrors.load() > 0)
            std::fprintf(stderr, "[zero-os] panel preset commands rejected: %u\n",
                         presetErrors.load());
        audio.close();
        midi.close();
        if (panelWorker) { panelWorker->stop(); gpioInput.stop(); oled.closeI2c(); }
        return 0;
    }
    if (!offline) std::fprintf(stderr, "[zero-os] ALSA unavailable after retries\n");
#else
    if (!offline) std::fprintf(stderr, "[zero-os] built without ALSA\n");
    (void)useLink;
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
