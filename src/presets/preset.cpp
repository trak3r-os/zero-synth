#include "presets/preset.h"

#include "presets/json.h"

#include <cmath>
#include <cstdlib>

namespace zero {

namespace {

std::string upperCase(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

// Walks a JSON text once and keeps only what it is asked for.
class Scanner {
public:
    explicit Scanner(const std::string& text) : p_(text.data()), end_(p_ + text.size()) {}

    char peek() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) ++p_;
        return p_ < end_ ? *p_ : '\0';
    }
    bool take(char c) {
        if (peek() != c) return false;
        ++p_;
        return true;
    }
    bool string(std::string* out) {
        if (!take('"')) return false;
        if (out) out->clear();
        while (p_ < end_ && *p_ != '"') {
            char c = *p_++;
            if (c == '\\' && p_ < end_) {
                c = *p_++;
                c = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
            }
            if (out) out->push_back(c);
        }
        if (p_ >= end_) return false;
        ++p_;
        return true;
    }
    bool number(double* out) {
        peek();
        char digits[40];
        unsigned n = 0;
        while (p_ < end_ && n + 1 < sizeof(digits) &&
               ((*p_ >= '0' && *p_ <= '9') || *p_ == '-' || *p_ == '+' || *p_ == '.' || *p_ == 'e' || *p_ == 'E'))
            digits[n++] = *p_++;
        digits[n] = '\0';
        // Usually nobody wants the value: is there a digit where strtod() looks for the first one?
        const char* d = digits + (digits[0] == '-' || digits[0] == '+');
        if (*d == '.') ++d;
        if (*d < '0' || *d > '9') return false;
        if (out) *out = std::strtod(digits, nullptr);
        return true;
    }
    bool atEnd() { return peek() == '\0' && p_ >= end_; }
    bool skip(int depth = 0) {
        if (depth > 16) return false;
        switch (peek()) {
        case '"': return string(nullptr);
        case '{':
            ++p_;
            if (take('}')) return true;
            do {
                if (!string(nullptr) || !take(':') || !skip(depth + 1)) return false;
            } while (take(','));
            return take('}');
        case '[':
            ++p_;
            if (take(']')) return true;
            do {
                if (!skip(depth + 1)) return false;
            } while (take(','));
            return take(']');
        case 't': return word("true");
        case 'f': return word("false");
        case 'n': return word("null");
        default: return number(nullptr);
        }
    }

private:
    bool word(const char* w) {
        for (; *w; ++w, ++p_)
            if (p_ >= end_ || *p_ != *w) return false;
        return true;
    }
    const char* p_;
    const char* end_;
};

} // namespace

int presetCategoryIndex(const std::string& category) {
    for (int i = 0; i < kPresetCategoryCount; ++i)
        if (category == kPresetCategories[i]) return i;
    return -1;
}

bool scanPresetHeader(const std::string& text, PresetHeader& out, std::string& error) {
    out = PresetHeader{};
    Scanner s(text);
    bool versioned = false, named = false, assigned = false;
    std::string key;
    auto fail = [&](const char* why) { error = why; return false; };
    if (!s.take('{')) return fail("preset root is not an object");
    if (!s.take('}')) {
        do {
            if (!s.string(&key) || !s.take(':')) return fail("broken JSON");
            const char next = s.peek();
            if (key == "version") {
                double v = 0.0;
                if (next == '"' || !s.number(&v)) return fail("missing or invalid 'version'");
                if (v < 1.0 || v >= kPresetFormatVersion + 1) return fail("unsupported preset version");
                versioned = true;
            } else if (key == "name" || key == "engine") {
                if (next != '"') return fail("missing or invalid 'name' or 'engine'");
                if (!s.string(key == "name" ? &out.name : &out.engineId)) return fail("broken JSON");
                (key == "name" ? named : assigned) = true;
            } else if (key == "category" && next == '"') {
                if (!s.string(&out.category)) return fail("broken JSON");
                out.category = upperCase(out.category);
            } else if (key == "parameters") {
                if (!s.take('{')) return fail("'parameters' is not an object");
                if (!s.take('}')) {
                    do {
                        if (!s.string(&key) || !s.take(':')) return fail("broken JSON");
                        const std::size_t first = !key.empty() && (key[0] == '-' || key[0] == '+') ? 1 : 0;
                        if (key.size() <= first || key[first] < '0' || key[first] > '9') return fail("invalid parameter id");
                        if (!s.number(nullptr)) return fail("a parameter is not a number");
                    } while (s.take(','));
                    if (!s.take('}')) return fail("broken JSON");
                }
            } else if (!s.skip()) {
                return fail("broken JSON");
            }
        } while (s.take(','));
        if (!s.take('}')) return fail("broken JSON");
    }
    if (!s.atEnd()) return fail("trailing characters");
    if (!versioned) return fail("missing or invalid 'version'");
    if (!named) return fail("missing or invalid 'name'");
    if (!assigned) return fail("missing or invalid 'engine'");
    return true;
}

std::string presetToJson(const Preset& preset) {
    json::Value root = json::Value::makeObject();
    root.object["version"] = json::Value::makeNumber(preset.version);
    root.object["name"] = json::Value::makeString(preset.name);
    root.object["engine"] = json::Value::makeString(preset.engineId);
    if (!preset.category.empty()) root.object["category"] = json::Value::makeString(preset.category);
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
    // A label for browsers, never a reason to refuse a sound.
    const json::Value* category = root.find("category");
    out.category = category && category->type == json::Value::Type::String ? upperCase(category->str) : std::string();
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

bool buildPatchValues(const Preset& preset, const std::vector<ParameterDescriptor>& descriptors,
                      PatchValues& out, std::string& error) {
    out.count = 0;
    bool fits = true;
    for (const ParameterDescriptor& d : descriptors)
        if (preset.parameters.find(d.id) == preset.parameters.end())
            fits = out.add(d.id, mapRealToNormalized(d, d.defaultValue)) && fits;
    for (auto it = preset.parameters.rbegin(); it != preset.parameters.rend(); ++it)
        for (const ParameterDescriptor& d : descriptors)
            if (d.id == it->first) { fits = out.add(it->first, it->second) && fits; break; }
    if (!fits) error = "engine has more parameters than a patch holds";
    return fits;
}

bool loadPresetIntoEngine(const std::string& text, SynthEngine& engine, std::string& error) {
    Preset p;
    if (!presetFromJson(text, p, error)) return false;
    if (p.engineId != engine.info().id) {
        error = "preset engine '" + p.engineId + "' does not match engine '" + engine.info().id + "'";
        return false;
    }
    PatchValues patch;
    if (!buildPatchValues(p, engine.parameterDescriptors(), patch, error)) return false;
    patch.applyTo(engine);
    return true;
}

} // namespace zero
