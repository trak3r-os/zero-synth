// ZERO-OS — parameter system.
// Stable numeric parameter IDs, descriptors with ranges/units, and a
// normalized (0..1) value store shared by all engines and transports.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zero {

using ParameterId = std::uint32_t;

enum class ParameterType : std::uint8_t {
    Continuous,   // float in [min, max]
    Stepped,      // integer in [min, max]
    Enumerated,   // integer index into `options`
    Toggle        // 0 or 1
};

// How a Continuous parameter maps 0..1 to its range. Exponential (min must be
// > 0) gives equal ratios per step: right for frequencies and times.
enum class ParameterCurve : std::uint8_t { Linear, Exponential };

struct ParameterDescriptor {
    ParameterId id = 0;             // stable identifier, independent of display name
    std::string name;               // short display name, e.g. "CUTOFF"
    ParameterType type = ParameterType::Continuous;
    float min = 0.0f;
    float max = 1.0f;
    float defaultValue = 0.0f;      // in real units (or index for enumerated)
    std::string unit;               // e.g. "Hz", "ms", "%"
    std::vector<std::string> options = {}; // enumerated: option labels
    ParameterCurve curve = ParameterCurve::Linear;
    std::string group = {}; // panel page, e.g. "OSC 1", "FILTER", "FX" ("" = the panel decides)
};

// Normalized parameter value store. All engine parameters are addressed by
// id and stored normalized in [0,1]; mapping to real units is done through
// the descriptor. Engines read values through ParameterSet at control rate.
class ParameterSet {
public:
    void define(const ParameterDescriptor& desc);
    bool has(ParameterId id) const { return indexOf(id) >= 0; }
    // Position in descriptors(), -1 when unknown.
    int indexOf(ParameterId id) const {
        for (std::size_t i = 0; i < ids_.size(); ++i)
            if (ids_[i] == id) return static_cast<int>(i);
        return -1;
    }
    const ParameterDescriptor* descriptor(ParameterId id) const;
    const std::vector<ParameterDescriptor>& descriptors() const { return descriptors_; }

    // Normalized access, clamped to [0,1].
    void setNormalized(ParameterId id, float value);
    float getNormalized(ParameterId id) const;

    // Real-unit access through the descriptor mapping.
    void setReal(ParameterId id, float value);
    float getReal(ParameterId id) const;

    void setToDefault(ParameterId id);
    void resetAll();

private:
    std::vector<ParameterDescriptor> descriptors_;
    // The ids alone, parallel to descriptors_: a search touches a few hundred
    // bytes instead of one cache line per descriptor (a preset load on the
    // audio thread does a few hundred searches).
    std::vector<ParameterId> ids_;
    std::vector<float> values_; // normalized, parallel to descriptors_
};

// Map helpers (also used by tests and the TRACK3R LINK protocol).
float mapNormalizedToReal(const ParameterDescriptor& d, float normalized);
float mapRealToNormalized(const ParameterDescriptor& d, float real);

} // namespace zero
