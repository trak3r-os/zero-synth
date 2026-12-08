// ZERO-OS — versioned preset format (see docs/PRESET_FORMAT.md).
#pragma once

#include "core/parameter.h"

#include <map>
#include <string>

namespace zero {

class SynthEngine; // fwd

constexpr int kPresetFormatVersion = 1;

struct Preset {
    int version = kPresetFormatVersion;
    std::string name;
    std::string engineId;
    // Parameter id -> normalized value [0,1].
    std::map<ParameterId, float> parameters;
};

// Serialize to JSON text.
std::string presetToJson(const Preset& preset);

// Parse from JSON text. Returns false on error; `error` gets details.
bool presetFromJson(const std::string& text, Preset& out, std::string& error);

// Apply preset values onto an engine's parameter set (unknown ids ignored).
void applyPresetToParameters(const Preset& preset, ParameterSet& params);

// Capture current engine parameters into a preset.
Preset capturePreset(const std::string& name, const std::string& engineId, const ParameterSet& params);

// Parse `text` and apply it to `engine`, but only after validating that the
// preset's engine id matches the engine's own id: different engines reuse the
// same numeric parameter ids for different meanings, so applying a preset
// across engines would silently scramble the patch. Returns false with
// `error` set on parse failure or engine-id mismatch.
bool loadPresetIntoEngine(const std::string& text, SynthEngine& engine, std::string& error);

} // namespace zero
