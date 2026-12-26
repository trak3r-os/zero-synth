// ZERO-OS — user presets on disk: <root>/<engine>/user_NN.json, the same format
// as the factory presets. File I/O: panel thread only, never the audio thread.
// Writes are atomic (temporary file, fsync, rename), so pulling the plug while
// saving leaves either the old file or the new one.
#pragma once

#include "presets/preset.h"

#include <string>
#include <vector>

namespace zero::ui {

// $STATE_DIRECTORY/presets (systemd), else ~/.zero-os/presets, else "".
std::string defaultUserPresetRoot();

constexpr int kMaxUserPresets = 99; // per engine

struct UserPresetFile {
    std::string name; // "USER 03"
    std::string path;
};

// The lowest free number for this engine. False when all 99 are taken.
bool nextUserPreset(const std::string& root, const std::string& engineId, UserPresetFile& out);
// Creates missing directories. On failure `error` says why, for the journal.
bool writePresetFile(const std::string& path, const Preset& preset, std::string& error);
// Only removes files inside `root`: a factory preset can never be deleted.
bool deleteUserPreset(const std::string& root, const std::string& path, std::string& error);

} // namespace zero::ui
