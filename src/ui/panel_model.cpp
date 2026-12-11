#include "ui/panel_model.h"

#include "presets/preset.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <iterator>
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
    adopted_.store(engine_, std::memory_order_release);
    pendingEngineId_.clear();
    presetName_ = "(factory)";
    presetPath_.clear();
    previewDirty_ = false;
    screen_ = PanelScreen::Home;
    cursor_ = 0;
    editing_ = false;
    settingsEditing_ = false;
    rebuildMacros();
    refreshPresetList();
    return true;
}

void PanelModel::adoptExternalEngine(SynthEngine* e) {
    if (!e) return;
    ownedEngine_.reset();
    engine_ = e; // non-owning
    adopted_.store(e, std::memory_order_release);
    pendingEngineId_.clear();
    presetName_ = "(factory)";
    presetPath_.clear();
    previewDirty_ = false;
    screen_ = PanelScreen::Home;
    cursor_ = 0;
    editing_ = false;
    settingsEditing_ = false;
    rebuildMacros();
    refreshPresetList();
}

bool PanelModel::applyPostedEngine() {
    bool changed = false;
    if (engineRequestFailed_.exchange(false, std::memory_order_acquire) && !pendingEngineId_.empty()) {
        pendingEngineId_.clear(); // the host kept the engine that is playing
        changed = true;
    }
    SynthEngine* e = postedEngine_.exchange(nullptr, std::memory_order_acquire);
    if (!e) return changed;
    adoptExternalEngine(e);
    return true;
}

std::string PanelModel::currentEngineId() const {
    return engine_ ? engine_->info().id : std::string();
}

void PanelModel::rebuildMacros() {
    macroIds_.clear();
    pending_ = {};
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
        commandSink_(PanelCommand{PanelCommand::Type::LoadPreset, 0, 0.0f, text, ""});
    } else {
        if (!loadPresetIntoEngine(text, *engine_, err)) return false;
    }
    presetName_ = p.name;
    presetPath_ = presetPaths_[index];
    rebuildMacros();
    return true;
}

void PanelModel::settlePreview() {
    if (!previewDirty_) return;
    previewDirty_ = false;
    if (screen_ == PanelScreen::Preset && cursor_ >= 0 &&
        static_cast<size_t>(cursor_) < presetPaths_.size() && presetPaths_[cursor_] != presetPath_)
        loadPreset(static_cast<unsigned int>(cursor_));
}

void PanelModel::pollPreview() {
    if (!previewDirty_) return;
    if (++previewIdlePolls_ >= kPreviewSettlePolls) settlePreview();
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
    const PendingMacro& pm = pending_[macroIds_[i] - 21];
    if (pm.active) return pm.value;
    return engine_->getParameter(macroIds_[i]);
}

bool PanelModel::pollPending() {
    bool dropped = false;
    for (unsigned int i = 0; i < macroIds_.size(); ++i) {
        PendingMacro& pm = pending_[macroIds_[i] - 21];
        if (!pm.active) continue;
        // The engine holds the value as a 7-bit CC, so "arrived" means within one CC step.
        const bool arrived = engine_ && std::fabs(engine_->getParameter(macroIds_[i]) - pm.value) <= 1.0f / 127.0f;
        if (arrived || ++pm.polls >= kPendingMaxPolls) {
            pm.active = false;
            dropped = true;
        }
    }
    return dropped;
}

std::string PanelModel::macroRealText(unsigned int i) const {
    if (!engine_ || i >= macroIds_.size()) return "";
    for (const auto& d : engine_->parameterDescriptors())
        if (d.id == macroIds_[i]) return formatReal(d, macroValue(i));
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
    if (commandSink_) {
        commandSink_(PanelCommand{PanelCommand::Type::SetParam, macroIds_[cursor_], editValue_, "", ""});
        pending_[macroIds_[cursor_] - 21] = PendingMacro{true, editValue_, 0};
    } else
        engine_->setParameter(macroIds_[cursor_], editValue_);
}

const char* homeItemName(int index) {
    switch (static_cast<HomeItem>(index)) {
    case HomeItem::Engine: return "ENGINE";
    case HomeItem::Preset: return "PRESET";
    case HomeItem::Macros: return "MACROS";
    case HomeItem::Performance: return "PERF";
    case HomeItem::Settings: return "SETTINGS";
    }
    return "";
}

void PanelModel::enterHomeItem(int item) {
    switch (static_cast<HomeItem>(item)) {
    case HomeItem::Engine:
        screen_ = PanelScreen::Engine;
        cursor_ = 0;
        for (size_t i = 0; i < engineIds_.size(); ++i)
            if (engineIds_[i] == currentEngineId()) cursor_ = static_cast<int>(i);
        break;
    case HomeItem::Preset:
        screen_ = PanelScreen::Preset;
        cursor_ = 0;
        for (size_t i = 0; i < presetPaths_.size(); ++i) // start on the preset that is loaded
            if (presetPaths_[i] == presetPath_) cursor_ = static_cast<int>(i);
        entryPresetPath_ = presetPath_;
        previewDirty_ = false;
        break;
    case HomeItem::Macros:
        screen_ = PanelScreen::Macros;
        cursor_ = 0;
        break;
    case HomeItem::Performance:
        screen_ = PanelScreen::Performance;
        perfPage_ = 0;
        confirmingReset_ = false;
        break;
    case HomeItem::Settings:
        screen_ = PanelScreen::Settings;
        cursor_ = 0;
        settingsEditing_ = false;
        break;
    }
}

std::string PanelModel::settingsRowName(int row) {
    switch (static_cast<SettingsRow>(row)) {
    case SettingsRow::Brightness: return "BRIGHTNESS";
    case SettingsRow::AutoDim: return "AUTO DIM";
    case SettingsRow::DimLevel: return "DIM LEVEL";
    case SettingsRow::Sleep: return "SLEEP";
    case SettingsRow::Flip: return "FLIP";
    case SettingsRow::Encoder: return "ENCODER";
    case SettingsRow::Period: return "PERIOD";
    case SettingsRow::UsbMode: return "USB MODE";
    case SettingsRow::Back: return "BACK";
    }
    return "";
}

std::string PanelModel::settingsRowValue(int row) const {
    auto minutes = [](unsigned m) { return m == 0 ? std::string("OFF") : std::to_string(m) + " MIN"; };
    switch (static_cast<SettingsRow>(row)) {
    case SettingsRow::Brightness: return std::to_string(settings_.brightness) + "%";
    case SettingsRow::AutoDim: return minutes(settings_.dimAfterMin);
    case SettingsRow::DimLevel: return std::to_string(settings_.dimLevel) + "%";
    case SettingsRow::Sleep: return minutes(settings_.sleepAfterMin);
    case SettingsRow::Flip: return settings_.flip ? "ON" : "OFF";
    case SettingsRow::Encoder: return settings_.reverseEncoder ? "REVERSE" : "NORMAL";
    case SettingsRow::Period: { // frames / milliseconds per block at 44.1 kHz, e.g. "128/2.9"
        const unsigned f = shownBlock();
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%u/%.1f", f, static_cast<double>(f) * 1000.0 / 44100.0);
        return buf;
    }
    case SettingsRow::UsbMode: return settings_.usbMode == UsbMode::Audio ? "AUDIO" : "ETHERNET";
    case SettingsRow::Back: return "";
    }
    return "";
}

void PanelModel::stepSetting(int row, int delta) {
    PanelSettings s = settings_;
    switch (static_cast<SettingsRow>(row)) {
    case SettingsRow::Brightness:
        s.brightness = stepChoice(SettingChoices::kBrightness, std::size(SettingChoices::kBrightness),
                                  s.brightness, delta);
        break;
    case SettingsRow::AutoDim:
        s.dimAfterMin = stepChoice(SettingChoices::kDimAfter, std::size(SettingChoices::kDimAfter),
                                   s.dimAfterMin, delta);
        break;
    case SettingsRow::DimLevel:
        s.dimLevel = stepChoice(SettingChoices::kDimLevel, std::size(SettingChoices::kDimLevel),
                                s.dimLevel, delta);
        break;
    case SettingsRow::Sleep:
        s.sleepAfterMin = stepChoice(SettingChoices::kSleepAfter, std::size(SettingChoices::kSleepAfter),
                                   s.sleepAfterMin, delta);
        break;
    case SettingsRow::Period: {
        // Starts from what is running when nothing was chosen yet, so the first click moves one step from it.
        const std::uint16_t base = static_cast<std::uint16_t>(shownBlock());
        s.blockFrames = stepChoice16(SettingChoices::kBlock, std::size(SettingChoices::kBlock), base, delta);
        break;
    }
    case SettingsRow::UsbMode: // two values: any rotation flips it (edit mode = confirm before it persists)
        s.usbMode = s.usbMode == UsbMode::Audio ? UsbMode::Ethernet : UsbMode::Audio;
        break;
    case SettingsRow::Flip:
    case SettingsRow::Encoder:
    case SettingsRow::Back:
        return;
    }
    if (s != settings_) {
        settings_ = s;
        ++settingsRevision_; // applied live while editing
    }
}

void PanelModel::handleSettings(PanelAction action) {
    if (settingsEditing_) {
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Right:
            stepSetting(cursor_, +1);
            break;
        case PanelAction::Down:
        case PanelAction::Left:
            stepSetting(cursor_, -1);
            break;
        case PanelAction::Select: // confirm: persist
            settingsEditing_ = false;
            settingsSavePending_ = true;
            break;
        case PanelAction::Back: // cancel: restore the value at entry
            settings_ = settingsEntry_;
            ++settingsRevision_;
            settingsEditing_ = false;
            break;
        default:
            break;
        }
        return;
    }
    switch (action) {
    case PanelAction::Up: moveCursor(-1, kSettingsRowCount); break;
    case PanelAction::Down: moveCursor(1, kSettingsRowCount); break;
    case PanelAction::Select:
    case PanelAction::Right:
        switch (static_cast<SettingsRow>(cursor_)) {
        case SettingsRow::Flip:
            settings_.flip = !settings_.flip; // toggles take effect and persist at once
            ++settingsRevision_;
            settingsSavePending_ = true;
            break;
        case SettingsRow::Encoder:
            settings_.reverseEncoder = !settings_.reverseEncoder;
            ++settingsRevision_;
            settingsSavePending_ = true;
            break;
        case SettingsRow::Back:
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        default: // stepped value: enter edit mode
            settingsEntry_ = settings_;
            settingsEditing_ = true;
            break;
        }
        break;
    case PanelAction::Back:
    case PanelAction::Left:
        screen_ = PanelScreen::Home;
        cursor_ = 0;
        break;
    default:
        break;
    }
}

void PanelModel::handleAction(PanelAction action) {
    // Encoder rotation: optional direction reversal (a setting), then map to
    // the button semantics. While a value is being edited rotation changes the
    // value (Next = increase); everywhere else it moves the highlight.
    if (action == PanelAction::Next || action == PanelAction::Prev) {
        if (settings_.reverseEncoder)
            action = action == PanelAction::Next ? PanelAction::Prev : PanelAction::Next;
        const bool inEdit = editing_ || settingsEditing_;
        if (action == PanelAction::Next) action = inEdit ? PanelAction::Up : PanelAction::Down;
        else action = inEdit ? PanelAction::Down : PanelAction::Up;
    }
    // Settings do not depend on a live engine.
    if (screen_ == PanelScreen::Settings) {
        handleSettings(action);
        return;
    }
    if (!engine_) return;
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
        default: break; // Next/Prev are normalized before dispatch
        }
        return;
    }

    switch (screen_) {
    case PanelScreen::Home:
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Left:
            menuCursor_ = (menuCursor_ + kHomeItemCount - 1) % kHomeItemCount;
            break;
        case PanelAction::Down:
        case PanelAction::Right:
            menuCursor_ = (menuCursor_ + 1) % kHomeItemCount;
            break;
        case PanelAction::Select:
            enterHomeItem(menuCursor_);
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
        default: break; // Next/Prev are normalized before dispatch
        }
        break;

    case PanelScreen::Engine:
        switch (action) {
        case PanelAction::Up: moveCursor(-1, static_cast<int>(engineIds_.size())); break;
        case PanelAction::Down: moveCursor(1, static_cast<int>(engineIds_.size())); break;
        case PanelAction::Select:
        case PanelAction::Right:
            if (cursor_ >= 0 && static_cast<size_t>(cursor_) < engineIds_.size()) {
                const std::string& id = engineIds_[cursor_];
                if (commandSink_) {
                    // The host switches the engine the audio thread renders and
                    // posts it back; until then the panel stays on the live one.
                    if (id != currentEngineId() || !pendingEngineId_.empty()) {
                        pendingEngineId_ = id == currentEngineId() ? std::string() : id;
                        commandSink_(PanelCommand{PanelCommand::Type::SelectEngine, 0, 0.0f, "", id});
                    }
                } else {
                    selectEngine(id);
                }
            }
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        default: break; // Next/Prev are normalized before dispatch
        }
        break;

    case PanelScreen::Preset:
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Down:
            if (!presetNames_.empty()) {
                moveCursor(action == PanelAction::Up ? -1 : 1, static_cast<int>(presetNames_.size()));
                previewDirty_ = true; // loaded once the cursor rests (pollPreview / settlePreview)
                previewIdlePolls_ = 0;
            }
            break;
        case PanelAction::Select:
        case PanelAction::Right:
            previewDirty_ = true; // accept: make sure the highlighted preset is the loaded one
            settlePreview();
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            previewDirty_ = false; // cancel: drop an unloaded preview, undo a loaded one
            if (!entryPresetPath_.empty() && entryPresetPath_ != presetPath_) {
                for (size_t i = 0; i < presetPaths_.size(); ++i)
                    if (presetPaths_[i] == entryPresetPath_) loadPreset(static_cast<unsigned int>(i));
            }
            screen_ = PanelScreen::Home;
            cursor_ = 0;
            break;
        default: break; // Next/Prev are normalized before dispatch
        }
        break;

    case PanelScreen::Settings:
        break; // handled before the engine check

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
        default: break; // Next/Prev are normalized before dispatch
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
        if (!pendingEngineId_.empty())
            put(1, "ENG >" + pendingEngineId_); // requested, the daemon has not switched yet
        else
            put(1, "ENG " + (engine_ ? engine_->info().name : "-"));
        put(2, "PRS " + presetName_);
        if (telemetry_.valid) {
            put(3, "voices " + std::to_string(telemetry_.voicesActive) + "/" +
                       std::to_string(telemetry_.voicesCap));
        } else {
            put(3, "voices " + std::to_string(engine_ ? engine_->activeVoiceCount() : 0));
        }
        {
            std::string left = midiActivity_ ? "MIDI *" : "MIDI -";
            if (telemetry_.valid) { // DSP load of the audio thread; "--" when the snapshot is stale
                const std::string cpu = telemetry_.stale
                                            ? std::string("CPU --")
                                            : "CPU " + std::to_string(telemetry_.renderLoadPercent) + "%";
                while (left.size() + cpu.size() < 16) left += ' ';
                left += cpu;
            }
            put(4, left);
        }
        put(5, audioStatusText(telemetry_)); // AUDIO OK / WAIT HOST / OFFLINE / XRUN
        put(6, std::string("> ") + homeItemName(menuCursor_));
        put(7, "turn=move push=ok");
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
    case PanelScreen::Settings: {
        const int top = listTop(cursor_, kSettingsRowCount);
        put(0, "SETTINGS");
        for (int i = 0; i < 6 && top + i < kSettingsRowCount; ++i) {
            const int idx = top + i;
            std::string row = (idx == cursor_ ? (settingsEditing_ ? "*" : ">") : " ") + settingsRowName(idx);
            const std::string v = settingsRowValue(idx);
            while (row.size() + v.size() < 16) row += ' ';
            put(1 + i, row + v);
        }
        break;
    }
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
