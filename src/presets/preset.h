// ZERO-OS — versioned preset format (see docs/PRESET_FORMAT.md).
#pragma once

#include "core/parameter.h"
#include "core/patch_values.h"

#include <map>
#include <string>
#include <vector>

namespace zero {

constexpr int kPresetFormatVersion = 1;

struct Preset {
    int version = kPresetFormatVersion;
    std::string name;
    std::string engineId;
    std::string category; // one of kPresetCategories, "" = none (optional in the file)
    // Parameter id -> normalized value [0,1].
    std::map<ParameterId, float> parameters;
};

// What a preset can be, in the order browsers show it. REAL = the realistic
// simulation of a thing.
constexpr const char* kPresetCategories[] = {"BASS",  "LEAD", "PAD",   "KEYS", "PLUCK", "BRASS", "STRINGS", "ORGAN",
                                             "BELL",  "CHORD", "ARP",  "VOICE", "DRUM", "LOOP",  "FX",      "REAL"};
constexpr int kPresetCategoryCount = static_cast<int>(sizeof(kPresetCategories) / sizeof(kPresetCategories[0]));
int presetCategoryIndex(const std::string& category); // -1 = none of them

// Serialize to JSON text.
std::string presetToJson(const Preset& preset);

// Parse from JSON text. Returns false on error; `error` gets details.
bool presetFromJson(const std::string& text, Preset& out, std::string& error);

// The fields a list of presets needs, read without building the document: many
// times faster than presetFromJson() on the Pi Zero. Rejects the same files.
struct PresetHeader {
    std::string name, engineId, category;
};
bool scanPresetHeader(const std::string& text, PresetHeader& out, std::string& error);

// Apply preset values onto an engine's parameter set (unknown ids ignored).
void applyPresetToParameters(const Preset& preset, ParameterSet& params);

// Capture current engine parameters into a preset.
Preset capturePreset(const std::string& name, const std::string& engineId, const ParameterSet& params);

// Turns a parsed preset into the exact list of writes an engine with these
// descriptors must receive:
//   1. a parameter the preset does not mention goes back to its default, so a
//      preset sounds the same whatever was loaded before it (older files know
//      nothing of the effects rack or of parameters added later);
//   2. the preset's own values in descending id order, so that when it contains
//      both sides of an engine alias (macros 21..24 and their targets) the
//      lower, canonical id is applied last and wins.
// Ids the engine does not have are skipped. Allocates nothing; `out` can be
// handed to the audio thread. False when the engine has more parameters than
// a PatchValues holds.
bool buildPatchValues(const Preset& preset, const std::vector<ParameterDescriptor>& descriptors,
                      PatchValues& out, std::string& error);

// Parse `text` and apply it to `engine`, but only after validating that the
// preset's engine id matches the engine's own id: different engines reuse the
// same numeric parameter ids for different meanings, so applying a preset
// across engines would silently scramble the patch. Returns false with
// `error` set on parse failure or engine-id mismatch.
bool loadPresetIntoEngine(const std::string& text, SynthEngine& engine, std::string& error);

} // namespace zero
