// ZERO-OS — panel simulator: drives the hardware-independent PanelModel from
// the keyboard and renders the current engine+preset to a WAV on demand, so
// every stage is audible without hardware.
//
// Two views: 16x8 text, one frame per key press (also with piped input), and
// the OLED picture, which runs the daemon's panel worker in real time: scope,
// animations, rolling dice, dimming and screensaver included.
//
// Keys:  n/p or +/-  = turn the encoder clockwise / counter-clockwise
//        Enter       = push         Backspace/Esc = long push
//        w/s or k/j  = Up/Down      a/d or h/l = Left/Right (five buttons)
//        g           = OLED picture (needs UTF-8 and 130 columns) / text
//        space       = hold / release a chord (picture: moves the scope; no sound)
//        r           = render demo phrase to /tmp/zero-panel.wav
//        t           = next scripted telemetry scenario (offline, idle,
//                      sustained chord, voice cap, clip, xrun, stale, reset)
//        q (Home)    = quit
//
// SAVE writes to --user-presets (default /tmp/zero-panel-presets, so that
// trying things out does not touch the presets of a daemon on this machine).
//
// Usage: zero-panel-sim [--presets DIR] [--user-presets DIR] [--engine ID] [--picture]
#include "audio/scope_tap.h"
#include "audio/wav_writer.h"
#include "core/engine_registry.h"
#include "ui/panel_model.h"
#include "ui/panel_telemetry.h"
#include "ui/panel_view.h"
#include "ui/panel_worker.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <poll.h>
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
    case 'n': case '+': return PanelAction::Next;
    case 'p': case '-': return PanelAction::Prev;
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

// Two pixels per character cell. Monochrome: no shades, no scaling.
void printPicture(const Ssd1306Display& display) {
    std::string out = "\033[H+" + std::string(128, '-') + "+\n";
    for (int y = 0; y < 64; y += 2) {
        out += '|';
        for (int x = 0; x < 128; ++x) {
            const bool top = display.pixel(x, y), bottom = display.pixel(x, y + 1);
            out += top && bottom ? "\u2588" : top ? "\u2580" : bottom ? "\u2584" : " ";
        }
        out += "|\n";
    }
    out += "+" + std::string(128, '-') + "+\n";
    std::fputs(out.c_str(), stdout);
}

class KeySource final : public PanelInputSource {
public:
    void push(PanelAction a) { action_ = a; waiting_ = true; }
    bool pollAction(PanelAction& out) override {
        if (!waiting_) return false;
        out = action_;
        waiting_ = false;
        return true;
    }

private:
    PanelAction action_ = PanelAction::Back;
    bool waiting_ = false;
};

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Stands in for the audio side: runs the panel's engine as far as the clock
// says, whenever the panel wants to look at it.
class SilentAudio final : public PanelLiveSource {
public:
    explicit SilentAudio(PanelModel& panel) : panel_(panel) {}
    void toggleChord() {
        held_ = !held_;
        ++midi_;
        for (int note : {45, 57, 60, 64}) {
            if (!panel_.engine()) return;
            if (held_) panel_.engine()->noteOn(note, 0.8f);
            else panel_.engine()->noteOff(note);
        }
    }
    void service() override {
        if (panel_.engine() != engine_) { // a new engine starts silent
            engine_ = panel_.engine();
            held_ = false;
        }
        const std::uint64_t now = nowMs();
        ms_ = std::max(ms_, now > 200 ? now - 200 : 0);
        for (; engine_ && ms_ < now; ms_ += 6) { // 256 frames are 5.8 ms
            std::array<float, 256> l{}, r{};
            engine_->process(l.data(), r.data(), 256);
            float peak = 0.0f;
            for (unsigned i = 0; i < 256; ++i) {
                peak = std::max({peak, std::fabs(l[i]), std::fabs(r[i])});
                pcm_[2 * i] = static_cast<std::int16_t>(std::clamp(l[i], -1.0f, 1.0f) * 32767.0f);
                pcm_[2 * i + 1] = static_cast<std::int16_t>(std::clamp(r[i], -1.0f, 1.0f) * 32767.0f);
            }
            tap_.push(pcm_.data(), 256, peak);
        }
    }
    std::uint32_t midiEvents() override { return midi_; }
    float takePeak() override { return tap_.takePeak(); }
    void setScopeActive(bool on) override { tap_.enable(on); }
    bool readScope(float* left, float* right, unsigned n) override { return tap_.read(left, right, n); }
    void resetCounters() override {}

private:
    PanelModel& panel_;
    SynthEngine* engine_ = nullptr;
    bool held_ = false;
    std::uint32_t midi_ = 0;
    std::uint64_t ms_ = 0;
    ScopeTap tap_;
    std::array<std::int16_t, 512> pcm_{};
};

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
    std::string userDir = "/tmp/zero-panel-presets";
    std::string engineId;
    bool picture = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--presets" && i + 1 < argc) presetsDir = argv[++i];
        else if (a == "--user-presets" && i + 1 < argc) userDir = argv[++i];
        else if (a == "--engine" && i + 1 < argc) engineId = argv[++i];
        else if (a == "--picture") picture = true;
    }

    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel panel(EngineRegistry::instance(), presetsDir);
    panel.setUserPresetRoot(userDir);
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

    KeySource keys;
    Ssd1306Display display; // never opened: a framebuffer
    PanelWorker worker(panel, keys, display);
    SilentAudio audio(panel);
    worker.setLiveSource(&audio);
    const char* const help = "n/p turn, Enter push, Backspace long push, space chord, g picture/text, r render, t telemetry, q quit\n";

    std::printf("\033[2J");
    while (true) {
        if (picture) { // until a key is pressed
            pollfd in{STDIN_FILENO, POLLIN, 0};
            unsigned shown = worker.framesDrawn();
            printPicture(display);
            std::fputs(help, stdout);
            std::fflush(stdout);
            while (::poll(&in, 1, panel.working() ? 2 : 10) == 0) {
                worker.step();
                if (worker.framesDrawn() == shown) continue;
                shown = worker.framesDrawn();
                printPicture(display);
                std::fflush(stdout);
            }
        } else {
            panel.tick(nowMs());
            while (panel.working()) panel.work(50.0f);
            std::printf("\033[2J\033[H"); // clear screen, home cursor
            for (const auto& line : panel.renderLines()) std::printf("|%s|\n", line.c_str());
            std::fputs(help, stdout);
        }
        if (!picture)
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
        if (key == 'g') { picture = !picture; std::printf("\033[2J"); continue; }
        if (key == ' ') { audio.toggleChord(); continue; }
        bool valid = false, doRender = false;
        PanelAction a = keyToAction(key, valid, doRender);
        if (doRender) {
            if (panel.engine()) renderPhrase(*panel.engine(), "/tmp/zero-panel.wav");
            continue;
        }
        if (!valid || key == 'q') continue;
        if (picture) { keys.push(a); worker.step(); continue; }
        panel.tick(nowMs()); // the knob's speed is measured between key presses
        panel.handleAction(a);
        panel.settlePreview(); // no worker loop here: load the previewed preset right away
        if (panel.engine()) panel.noteMidiActivity();
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    std::printf("\nbye\n");
    return 0;
}
