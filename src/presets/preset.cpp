#include "presets/preset.h"

#include "core/engine.h"
#include "presets/json.h"

#include <cmath>

namespace zero {

std::string presetToJson(const Preset& preset) {
    json::Value root = json::Value::makeObject();
    root.object["version"] = json::Value::makeNumber(preset.version);
    root.object["name"] = json::Value::makeString(preset.name);
    root.object["engine"] = json::Value::makeString(preset.engineId);
    json::Value params = json::Value::makeObject();
    for (const auto& kv : preset.parameters) {
        // Parameter ids are serialized as strings for JSON object keys.
        params.object[std::to_string(kv.first)] = json::Value::makeNumber(
            std::round(static_cast<double>(kv.second) * 1e6) / 1e6);
    }
    root.object["parameters"] = params;
    return json::serialize(root);
}

bool presetFromJson(const std::string& text, Preset& out, std::string& error) {
    json::Value root;
    if (!json::parse(text, root, error)) return false;
    if (root.type != json::Value::Type::Object) {
        error = "preset root is not an object";
        return false;
    }
    const json::Value* version = root.find("version");
    if (!version || version->type != json::Value::Type::Number) {
        error = "missing or invalid 'version'";
        return false;
    }
    int v = static_cast<int>(version->number);
    if (v < 1 || v > kPresetFormatVersion) {
        error = "unsupported preset version " + std::to_string(v);
        return false;
    }
    out.version = v;
    const json::Value* name = root.find("name");
    if (!name || name->type != json::Value::Type::String) {
        error = "missing or invalid 'name'";
        return false;
    }
    out.name = name->str;
    const json::Value* engine = root.find("engine");
    if (!engine || engine->type != json::Value::Type::String) {
        error = "missing or invalid 'engine'";
        return false;
    }
    out.engineId = engine->str;
    out.parameters.clear();
    const json::Value* params = root.find("parameters");
    if (params) {
        if (params->type != json::Value::Type::Object) {
            error = "'parameters' is not an object";
            return false;
        }
        for (const auto& kv : params->object) {
            if (kv.second.type != json::Value::Type::Number) {
                error = "parameter '" + kv.first + "' is not a number";
                return false;
            }
            ParameterId id = 0;
            try {
                id = static_cast<ParameterId>(std::stoul(kv.first));
            } catch (...) {
                error = "invalid parameter id '" + kv.first + "'";
                return false;
            }
            float value = static_cast<float>(kv.second.number);
            if (std::isnan(value) || std::isinf(value)) {
                error = "parameter '" + kv.first + "' is not finite";
                return false;
            }
            out.parameters[id] = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
        }
    }
    return true;
}

void applyPresetToParameters(const Preset& preset, ParameterSet& params) {
    for (const auto& kv : preset.parameters)
        if (params.has(kv.first)) params.setNormalized(kv.first, kv.second);
}

Preset capturePreset(const std::string& name, const std::string& engineId, const ParameterSet& params) {
    Preset p;
    p.name = name;
    p.engineId = engineId;
    for (const auto& d : params.descriptors()) p.parameters[d.id] = params.getNormalized(d.id);
    return p;
}

bool loadPresetIntoEngine(const std::string& text, SynthEngine& engine, std::string& error) {
    Preset p;
    if (!presetFromJson(text, p, error)) return false;
    if (p.engineId != engine.info().id) {
        error = "preset engine '" + p.engineId + "' does not match engine '" + engine.info().id + "'";
        return false;
    }
    // Apply in descending id order so that when a preset contains both sides
    // of an engine alias (e.g. Felucca macros 21..24 and their EDIT targets
    // 1..8), the lower, canonical id is applied last and takes precedence.
    // This preserves the audible values of the shipped v1 patches.
    for (auto it = p.parameters.rbegin(); it != p.parameters.rend(); ++it)
        engine.setParameter(it->first, it->second);
    return true;
}

} // namespace zero
