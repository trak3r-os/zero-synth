// ZERO-OS — a resolved patch: a fixed-size list of parameter writes in the
// exact order an engine must receive them. Parsing a preset (JSON, allocation)
// happens off the audio thread; this plain block of memory is what crosses to
// it. Built by buildPatchValues() (presets/preset.h).
#pragma once

#include "core/engine.h"
#include "core/parameter.h"

namespace zero {

struct PatchValues {
    static constexpr unsigned kMax = 192; // more than any engine publishes, effects rack included

    unsigned count = 0;
    ParameterId id[kMax] = {};
    float value[kMax] = {};

    bool add(ParameterId paramId, float normalized) {
        if (count >= kMax) return false;
        id[count] = paramId;
        value[count] = normalized;
        ++count;
        return true;
    }

    // Audio-thread safe as long as the engine's setParameter() is.
    void applyTo(SynthEngine& engine) const {
        for (unsigned i = 0; i < count; ++i) engine.setParameter(id[i], value[i]);
    }
};

} // namespace zero
