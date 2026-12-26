#include "core/parameter.h"

#include <algorithm>
#include <cmath>

namespace zero {

namespace {
float enumeratedSteps(const ParameterDescriptor& d) {
    if (d.type == ParameterType::Toggle) return 1.0f;
    return static_cast<float>(d.options.empty() ? 1 : d.options.size() - 1);
}
} // namespace

// NaN must never reach an engine: std::clamp passes it through, and one NaN in a
// smoother or filter coefficient poisons the voice until the next reset.
float mapNormalizedToReal(const ParameterDescriptor& d, float normalized) {
    float n = std::isnan(normalized) ? 0.0f : std::clamp(normalized, 0.0f, 1.0f);
    if (d.type == ParameterType::Enumerated || d.type == ParameterType::Toggle) {
        // Real value is the selected index (min + index).
        return d.min + std::round(n * enumeratedSteps(d));
    }
    if (d.curve == ParameterCurve::Exponential && d.min > 0.0f && d.max > d.min)
        return d.min * std::pow(d.max / d.min, n);
    return d.min + n * (d.max - d.min);
}

float mapRealToNormalized(const ParameterDescriptor& d, float real) {
    if (std::isnan(real)) return 0.0f;
    if (d.type == ParameterType::Enumerated || d.type == ParameterType::Toggle) {
        float steps = enumeratedSteps(d);
        if (steps <= 0.0f) return 0.0f;
        return std::clamp((real - d.min) / steps, 0.0f, 1.0f);
    }
    if (d.max <= d.min) return 0.0f;
    if (d.curve == ParameterCurve::Exponential && d.min > 0.0f)
        return real <= d.min ? 0.0f : std::clamp(std::log(real / d.min) / std::log(d.max / d.min), 0.0f, 1.0f);
    return std::clamp((real - d.min) / (d.max - d.min), 0.0f, 1.0f);
}

void ParameterSet::define(const ParameterDescriptor& desc) {
    if (has(desc.id)) return;
    descriptors_.push_back(desc);
    ids_.push_back(desc.id);
    values_.push_back(mapRealToNormalized(desc, desc.defaultValue));
}

const ParameterDescriptor* ParameterSet::descriptor(ParameterId id) const {
    const int i = indexOf(id);
    return i < 0 ? nullptr : &descriptors_[static_cast<std::size_t>(i)];
}

void ParameterSet::setNormalized(ParameterId id, float value) {
    if (std::isnan(value)) return; // ignored: keep the previous valid value
    const int i = indexOf(id);
    if (i >= 0) values_[static_cast<std::size_t>(i)] = std::clamp(value, 0.0f, 1.0f);
}

float ParameterSet::getNormalized(ParameterId id) const {
    const int i = indexOf(id);
    return i < 0 ? 0.0f : values_[static_cast<std::size_t>(i)];
}

void ParameterSet::setReal(ParameterId id, float value) {
    const ParameterDescriptor* d = descriptor(id);
    if (!d) return;
    setNormalized(id, mapRealToNormalized(*d, value));
}

float ParameterSet::getReal(ParameterId id) const {
    const ParameterDescriptor* d = descriptor(id);
    if (!d) return 0.0f;
    return mapNormalizedToReal(*d, getNormalized(id));
}

void ParameterSet::setToDefault(ParameterId id) {
    const ParameterDescriptor* d = descriptor(id);
    if (!d) return;
    setNormalized(id, mapRealToNormalized(*d, d->defaultValue));
}

void ParameterSet::resetAll() {
    for (std::size_t i = 0; i < descriptors_.size(); ++i)
        values_[i] = mapRealToNormalized(descriptors_[i], descriptors_[i].defaultValue);
}

} // namespace zero
