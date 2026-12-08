#include "ui/panel_model.h"

#include "presets/preset.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <sstream>

namespace zero::ui {

namespace {
std::string readText(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string formatReal(const ParameterDescriptor& d, float normalized) {
    float real = mapNormalizedToReal(d, normalized);
    char buf[48];
    if (d.type == ParameterType::Enumerated) {
        int idx = static_cast<int>(std::lround(real));
        if (idx >= 0 && static_cast<size_t>(idx) < d.options.size())
            std::snprintf(buf, sizeof(buf), "%s", d.options[idx].c_str());
        else
            std::snprintf(buf, sizeof(buf), "%d", idx);
    } else if (d.unit == "Hz" || d.unit == "s") {
        std::snprintf(buf, sizeof(buf), "%.4g %s", static_cast<double>(real), d.unit.c_str());
    } else {
        std::snprintf(buf, sizeof(buf), "%.3f", static_cast<double>(real));
    }
    return buf;
}

std::string bar(float v, int width = 10) {
    int fill = std::clamp(static_cast<int>(std::lround(v * width)), 0, width);
    return "[" + std::string(fill, '#') + std::string(width - fill, '-') + "]";
}

// First visible row of a 6-row list viewport such that the cursor stays
// visible (pages scroll only past the sixth row).
int listTop(int cursor, size_t size) {
    const int kRows = 6;
    int top = std::clamp(cursor - (kRows - 1), 0, std::max(0, static_cast<int>(size) - kRows));
    return top;
}

// Performance row: label left, value right-aligned ending at column 14
// (15 chars), matching the handoff's reference frame.
std::string perfRow(const char* label, const std::string& value) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%-9s%6s", label, value.c_str());
    return buf;
}

std::string formatMs(float ms) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.4gms", static_cast<double>(ms));
    return buf;
}

std::string formatDbfs(float dbfs, bool hasSignal) {
    if (!hasSignal) return "--";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.4g", static_cast<double>(dbfs));
    std::string s = std::string(buf) + "dBFS";
    if (s.size() > 6) s = std::string(buf) + "dB"; // keep the row within 16 cols
    return s;
}
} // namespace

PanelModel::PanelModel(EngineRegistry& registry, const std::string& presetsRoot,
                       double sampleRate, unsigned int maxBlockSize)
    : registry_(registry), presetsRoot_(presetsRoot), sampleRate_(sampleRate),
      maxBlockSize_(maxBlockSize) {
    engineIds_ = registry_.engineIds();
    if (!engineIds_.empty()) selectEngine(engineIds_.front());
}

bool PanelModel::selectEngine(const std::string& id) {
    auto e = registry_.create(id);
    if (!e) return false;
    if (!e->initialize(sampleRate_, maxBlockSize_)) return false;
    ownedEngine_ = std::move(e);
    engine_ = ownedEngine_.get();
    presetName_ = "(factory)";
    screen_ = PanelScreen::Home;
    cursor_ = 0;
    editing_ = false;
    rebuildMacros();
    refreshPresetList();
    return true;
}

void PanelModel::adoptExternalEngine(SynthEngine* e) {
    if (!e) return;
    ownedEngine_.reset();
    engine_ = e; // non-owning
    presetName_ = "(factory)";
    screen_ = PanelScreen::Home;
    cursor_ = 0;
    editing_ = false;
    rebuildMacros();
    refreshPresetList();
}

std::string PanelModel::currentEngineId() const {
    return engine_ ? engine_->info().id : std::string();
}

void PanelModel::rebuildMacros() {
    macroIds_.clear();
    if (!engine_) return;
    for (const auto& d : engine_->parameterDescriptors())
        if (d.id >= 21 && d.id <= 24) macroIds_.push_back(d.id);
    std::sort(macroIds_.begin(), macroIds_.end());
}

void PanelModel::refreshPresetList() {
    presetNames_.clear();
    presetPaths_.clear();
    if (!engine_) return;
    std::string dir = presetsRoot_ + "/" + engine_->info().id;
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (dirent* ent = readdir(d)) {
        std::string name = ent->d_name;
        if (name.size() > 5 && name.substr(name.size() - 5) == ".json") {
            presetNames_.push_back(name.substr(0, name.size() - 5));
            presetPaths_.push_back(dir + "/" + name);
        }
    }
    closedir(d);
    std::sort(presetNames_.begin(), presetNames_.end());
    // Keep paths aligned with sorted names.
    std::vector<std::string> sortedPaths;
    for (const auto& n : presetNames_) sortedPaths.push_back(dir + "/" + n + ".json");
    presetPaths_ = sortedPaths;
}

bool PanelModel::loadPreset(unsigned int index) {
    if (!engine_ || index >= presetPaths_.size()) return false;
    std::string text = readText(presetPaths_[index]);
    Preset p;
    std::string err;
    if (!presetFromJson(text, p, err)) return false;
    // Same validated loader as the daemon and renderer: reject a mismatched
    // engine id before any parameter is applied.
    if (p.engineId != engine_->info().id) return false;
    if (commandSink_) {
        // Hosts running an audio worker route the write through the same
        // command path as MIDI; the sink applies it on the audio thread.
        commandSink_(PanelCommand{PanelCommand::Type::LoadPreset, 0, 0.0f, text});
    } else {
        if (!loadPresetIntoEngine(text, *engine_, err)) return false;
    }
    presetName_ = p.name;
    rebuildMacros();
    return true;
}

std::string PanelModel::macroName(unsigned int i) const {
    if (!engine_ || i >= macroIds_.size()) return "";
    const ParameterDescriptor* d = nullptr;
    for (const auto& desc : engine_->parameterDescriptors())
        if (desc.id == macroIds_[i]) d = &desc;
    return d ? d->name : std::to_string(macroIds_[i]);
}

float PanelModel::macroValue(unsigned int i) const {
    if (!engine_ || i >= macroIds_.size()) return 0.0f;
    return engine_->getParameter(macroIds_[i]);
}

std::string PanelModel::macroRealText(unsigned int i) const {
    if (!engine_ || i >= macroIds_.size()) return "";
    for (const auto& d : engine_->parameterDescriptors())
        if (d.id == macroIds_[i]) return formatReal(d, engine_->getParameter(d.id));
    return "";
}

void PanelModel::moveCursor(int delta, int count) {
    if (count <= 0) return;
    cursor_ = ((cursor_ + delta) % count + count) % count;
}

void PanelModel::applyEditValue() {
    if (!engine_ || !editing_ || cursor_ < 0 ||
        static_cast<unsigned int>(cursor_) >= macroIds_.size())
        return;
    if (commandSink_)
        commandSink_(PanelCommand{PanelCommand::Type::SetParam, macroIds_[cursor_], editValue_, ""});
    else
        engine_->setParameter(macroIds_[cursor_], editValue_);
}

void PanelModel::handleAction(PanelAction action) {
    if (!engine_) return;
    midiActivity_ = midiActivity_; // activity flag is host-driven; untouched here

    if (editing_) {
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Right:
            editValue_ = std::clamp(editValue_ + 0.02f, 0.0f, 1.0f);
            break;
        case PanelAction::Down:
        case PanelAction::Left:
            editValue_ = std::clamp(editValue_ - 0.02f, 0.0f, 1.0f);
            break;
        case PanelAction::Select:
            applyEditValue();
            editing_ = false;
            break;
        case PanelAction::Back:
            editValue_ = editEntryValue_; // restore value at edit entry
            applyEditValue();
            editing_ = false;
            break;
        }
        return;
    }

    switch (screen_) {
    case PanelScreen::Home:
        switch (action) {
        case PanelAction::Select:
        case PanelAction::Right:
            screen_ = PanelScreen::Engine;
            cursor_ = 0;
            for (size_t i = 0; i < engineIds_.size(); ++i)
                if (engineIds_[i] == currentEngineId()) cursor_ = static_cast<int>(i);
            break;
        case PanelAction::Up:
            screen_ = PanelScreen::Macros;
            cursor_ = 0;
            break;
        case PanelAction::Down:
            screen_ = PanelScreen::Preset;
            cursor_ = 0;
            break;
        case PanelAction::Left:
            screen_ = PanelScreen::Performance;
            perfPage_ = 0;
            confirmingReset_ = false;
            break;
        default:
            break;
        }
        break;

    case PanelScreen::Performance:
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Down:
            perfPage_ = perfPage_ == 0 ? 1 : 0; // turn changes pages
            break;
        case PanelAction::Select:
        case PanelAction::Right:
            if (perfPage_ == 0) {
                perfPage_ = 1; // enter the focused action: details
            } else if (!confirmingReset_) {
                confirmingReset_ = true; // first press arms the confirmation
            } else {
                resetPending_ = true;    // confirmed: host forwards to audio owner
                confirmingReset_ = false;
            }
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            if (confirmingReset_) {
                confirmingReset_ = false; // cancel the reset prompt
            } else {
                screen_ = PanelScreen::Home;
                cursor_ = 0;
            }
            break;
        }
        break;

    case PanelScreen::Engine:
        switch (action) {
        case PanelAction::Up: moveCursor(-1, static_cast<int>(engineIds_.size())); break;
        case PanelAction::Down: moveCursor(1, static_cast<int>(engineIds_.size())); break;
        case PanelAction::Select:
        case PanelAction::Right:
            if (cursor_ >= 0 && static_cast<size_t>(cursor_) < engineIds_.size())
                selectEngine(engineIds_[cursor_]);
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        }
        break;

    case PanelScreen::Preset:
        switch (action) {
        case PanelAction::Up: moveCursor(-1, static_cast<int>(presetNames_.size())); break;
        case PanelAction::Down: moveCursor(1, static_cast<int>(presetNames_.size())); break;
        case PanelAction::Select:
        case PanelAction::Right:
            loadPreset(static_cast<unsigned int>(std::max(cursor_, 0)));
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        }
        break;

    case PanelScreen::Macros:
        switch (action) {
        case PanelAction::Up: moveCursor(-1, static_cast<int>(macroIds_.size())); break;
        case PanelAction::Down: moveCursor(1, static_cast<int>(macroIds_.size())); break;
        case PanelAction::Select:
        case PanelAction::Right:
            if (cursor_ >= 0 && static_cast<unsigned int>(cursor_) < macroIds_.size()) {
                editing_ = true;
                editEntryValue_ = engine_->getParameter(macroIds_[cursor_]);
                editValue_ = editEntryValue_;
            }
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        }
        break;
    }
}

std::vector<std::string> PanelModel::renderLines() const {
    std::vector<std::string> lines(8, std::string(16, ' '));
    auto put = [&](int row, const std::string& text) {
        if (row < 0 || row >= 8) return;
        std::string t = text.substr(0, 16);
        for (size_t i = 0; i < t.size(); ++i) lines[row][i] = t[i];
    };
    switch (screen_) {
    case PanelScreen::Home:
        put(0, "ZERO-OS");
        put(1, "ENG " + (engine_ ? engine_->info().name : "-"));
        put(2, "PRS " + presetName_);
        if (telemetry_.valid) {
            put(3, "voices " + std::to_string(telemetry_.voicesActive) + "/" +
                       std::to_string(telemetry_.voicesCap));
        } else {
            put(3, "voices " + std::to_string(engine_ ? engine_->activeVoiceCount() : 0));
        }
        put(4, midiActivity_ ? "MIDI *" : "MIDI -");
        put(5, audioStatusText(telemetry_)); // AUDIO OK / WAIT HOST / OFFLINE / XRUN
        put(6, "sel:eng up:mac");
        put(7, "dn:prs l:perf");
        break;
    case PanelScreen::Engine: {
        // 6-row viewport that keeps the cursor visible (11 engines now).
        const size_t n = engineIds_.size();
        const int top = listTop(cursor_, n);
        std::string head = "ENGINE";
        if (top > 0) head += "^";
        if (top + 6 < static_cast<int>(n)) head += "v";
        put(0, head);
        for (int i = 0; i < 6 && static_cast<size_t>(top + i) < n; ++i) {
            int idx = top + i;
            std::string row = (idx == cursor_ ? ">" : " ") + engineIds_[idx];
            put(1 + i, row);
        }
        break;
    }
    case PanelScreen::Preset: {
        const size_t n = presetNames_.size();
        const int top = listTop(cursor_, n);
        std::string head = "PRESET";
        if (top > 0) head += "^";
        if (top + 6 < static_cast<int>(n)) head += "v";
        put(0, head);
        for (int i = 0; i < 6 && static_cast<size_t>(top + i) < n; ++i) {
            int idx = top + i;
            std::string row = (idx == cursor_ ? ">" : " ") + presetNames_[idx];
            put(1 + i, row);
        }
        if (n == 0) put(1, "(none)");
        break;
    }
    case PanelScreen::Macros:
        put(0, currentEngineId() + " MACROS");
        for (unsigned int i = 0; i < macroIds_.size() && i < 6; ++i) {
            bool sel = static_cast<int>(i) == cursor_;
            float v = (editing_ && sel) ? editValue_ : macroValue(i);
            std::string row = (sel ? ">" : " ");
            std::string nm = macroName(i);
            if (nm.size() > 6) nm = nm.substr(0, 6);
            row += nm;
            while (row.size() < 8) row += ' ';
            // 8 name columns + 7-char bar + edit marker = the 16-column grid.
            row += bar(v, 5);
            if (editing_ && sel) row += "*";
            put(1 + static_cast<int>(i), row);
        }
        if (editing_) put(7, "edit ^v sel ok esc");
        break;
    case PanelScreen::Performance: {
        const PanelTelemetry& t = telemetry_;
        if (perfPage_ == 0) {
            std::string head = "PERFORMANCE";
            if (t.xruns > 0) head += "!";
            if (t.stale) head += "*";
            put(0, head);
            if (t.valid) {
                put(1, perfRow("VOICES", std::to_string(t.voicesActive) + "/" +
                                         std::to_string(t.voicesCap)));
                put(2, perfRow("RENDER", std::to_string(t.renderLoadPercent) + " %"));
                put(3, perfRow("WORST", formatMs(t.worstBlockMs)));
                put(4, perfRow("PEAK", formatDbfs(t.peakDbfs, t.hasSignal)));
                put(5, perfRow("XRUNS", std::to_string(t.xruns)));
                put(6, perfRow("LATE", std::to_string(t.lateBlocks)));
            } else {
                put(1, "WAIT HOST"); // no valid measurement yet
            }
            put(7, "SELECT DETAILS");
        } else {
            std::string head = "PERF DETAILS";
            if (t.stale) head += "*";
            put(0, head);
            if (t.valid) {
                put(1, perfRow("RATE", std::to_string(t.sampleRate)));
                put(2, perfRow("PERIOD", std::to_string(t.periodFrames)));
                put(3, perfRow("CLIPS", std::to_string(t.clips)));
                put(4, perfRow("DROPS", std::to_string(t.eventDrops)));
                put(5, perfRow("GEN", std::to_string(t.generation)));
            } else {
                put(1, "WAIT HOST");
            }
            put(7, confirmingReset_ ? "RESET? SEL YES" : "RESET COUNTERS");
        }
        break;
    }
    }
    return lines;
}

} // namespace zero::ui
