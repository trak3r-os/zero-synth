// ZERO-OS — panel simulator: drives the hardware-independent PanelModel from
// the keyboard and renders the current engine+preset to a WAV on demand, so
// every stage is audible without hardware.
//
// Keys:  w/s or k/j  = Up/Down      a/d or h/l = Left/Right
//        Enter       = Select       Backspace/Esc = Back
//        r           = render demo phrase to /tmp/zero-panel.wav
//        t           = next scripted telemetry scenario (offline, idle,
//                      sustained chord, voice cap, clip, xrun, stale, reset)
//        q (Home)    = quit
//
// Usage: zero-panel-sim [--presets DIR] [--engine ID]
#include "audio/offline_backend.h"
#include "audio/wav_writer.h"
#include "core/engine_registry.h"
#include "ui/panel_model.h"
#include "ui/panel_telemetry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <termios.h>
#include <unistd.h>
#include <vector>

using namespace zero;
using namespace zero::ui;

namespace {

PanelAction keyToAction(int key, bool& valid, bool& render) {
    valid = true;
    render = false;
    switch (key) {
    case 'w': case 'k': return PanelAction::Up;
    case 's': case 'j': return PanelAction::Down;
    case 'a': case 'h': return PanelAction::Left;
    case 'd': case 'l': return PanelAction::Right;
    case '\n': case '\r': return PanelAction::Select;
    case 127: case 27: return PanelAction::Back;
    case 'r': render = true; return PanelAction::Back;
    default: valid = false; return PanelAction::Back;
    }
}

// Render the same fixed phrase as zero-render-preset to /tmp/zero-panel.wav.
bool renderPhrase(SynthEngine& engine, const std::string& outPath) {
    const double sr = 44100.0;
    const unsigned int block = 256;
    const int notes[] = {60, 63, 65, 67, 65, 63, 60, 58};
    const unsigned long noteLen = static_cast<unsigned long>(0.25 * sr);
    const unsigned long total = static_cast<unsigned long>(4.0 * sr);
    WavWriter wav;
    if (!wav.open(outPath, static_cast<unsigned int>(sr), 2, 16)) return false;
    std::vector<float> l(block), r(block), inter(block * 2);
    unsigned long rendered = 0;
    int noteIdx = 0;
    bool held = false;
    unsigned long noteStart = 0;
    float peak = 0.0f;
    while (rendered < total) {
        unsigned int n = static_cast<unsigned int>(std::min<unsigned long>(block, total - rendered));
        if (!held) {
            engine.noteOn(notes[noteIdx % 8], (noteIdx % 2 == 0) ? 0.3f : 1.0f);
            held = true;
            noteStart = rendered;
            ++noteIdx;
        }
        if (held && rendered - noteStart >= noteLen) {
            engine.noteOff(notes[(noteIdx - 1) % 8]);
            held = false;
        }
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        engine.process(l.data(), r.data(), n);
        for (unsigned int i = 0; i < n; ++i) {
            inter[2 * i] = std::clamp(l[i], -1.0f, 1.0f);
            inter[2 * i + 1] = std::clamp(r[i], -1.0f, 1.0f);
            peak = std::max(peak, std::max(std::fabs(inter[2 * i]), std::fabs(inter[2 * i + 1])));
        }
        wav.write(inter.data(), n);
        rendered += n;
    }
    wav.close();
    std::printf("\n[render] 4.00 s phrase -> %s  peak=%.3f\n", outPath.c_str(), peak);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string presetsDir = "presets";
    std::string engineId;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--presets" && i + 1 < argc) presetsDir = argv[++i];
        else if (a == "--engine" && i + 1 < argc) engineId = argv[++i];
    }

    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel panel(EngineRegistry::instance(), presetsDir);
    if (!engineId.empty()) panel.selectEngine(engineId);

    // Scripted telemetry sequence: start offline, `t` steps through the rest.
    unsigned int telStep = 0;
    panel.setTelemetry(scriptedTelemetry(telStep));

    termios oldt{};
    tcgetattr(STDIN_FILENO, &oldt);
    termios raw = oldt;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    std::printf("ZERO-OS panel simulator. w/s/a/d move, Enter select, Backspace back, r render, q quit\n");
    bool quit = false;
    while (!quit) {
        // Draw 16x8 character frame.
        std::printf("\033[2J\033[H"); // clear screen, home cursor
        for (const auto& line : panel.renderLines()) std::printf("|%s|\n", line.c_str());
        std::printf("engine=%s preset=%s screen=%d cursor=%d editing=%d telemetry=%s gen=%u\n",
                    panel.currentEngineId().c_str(), panel.currentPresetName().c_str(),
                    static_cast<int>(panel.screen()), panel.cursor(),
                    static_cast<int>(panel.editing()),
                    scriptedTelemetryName(telStep), panel.telemetryGeneration());
        std::fflush(stdout);

        int key = std::getchar();
        if (key == EOF) break; // stdin closed (piped input): exit cleanly
        if (key == 'q' && panel.screen() == PanelScreen::Home) break;
        if (key == 't') { // advance the scripted telemetry sequence
            telStep = (telStep + 1) % kScriptedTelemetryCount;
            panel.setTelemetry(scriptedTelemetry(telStep));
            continue;
        }
        bool valid = false, doRender = false;
        PanelAction a = keyToAction(key, valid, doRender);
        if (doRender) {
            if (panel.engine()) renderPhrase(*panel.engine(), "/tmp/zero-panel.wav");
            continue;
        }
        if (!valid || key == 'q') continue;
        panel.handleAction(a);
        panel.settlePreview(); // no worker loop here: load the previewed preset right away
        if (panel.engine()) panel.noteMidiActivity();
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    std::printf("\nbye\n");
    return 0;
}
