// ZERO-OS — engine registry.
// Static engines register a factory at startup. The registry owns engine
// instances and performs engine switching outside the audio path.
#pragma once

#include "core/engine.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace zero {

using EngineFactory = std::function<std::unique_ptr<SynthEngine>()>;

class EngineRegistry {
public:
    static EngineRegistry& instance();

    void registerEngine(const std::string& id, EngineFactory factory);
    bool has(const std::string& id) const;
    std::vector<std::string> engineIds() const;

    // Create an engine instance. Returns nullptr for unknown ids.
    std::unique_ptr<SynthEngine> create(const std::string& id) const;

    // Register all built-in static engines. Idempotent.
    void registerBuiltinEngines();

private:
    EngineRegistry() = default;
    struct Entry {
        std::string id;
        EngineFactory factory;
    };
    std::vector<Entry> entries_;
};

} // namespace zero
