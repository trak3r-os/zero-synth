// ZERO-OS — the engines as the panel's browser shows them: grouped by family,
// with display name, tagline and icon.
#pragma once

#include "core/engine_registry.h"
#include "ui/gfx_font.h"

#include <string>
#include <vector>

namespace zero::ui {

struct EngineCard {
    std::string id;
    std::string name;
    std::string tagline;
    EngineCategory category = EngineCategory::Other;
    unsigned voices = 1;
};

const char* familyName(EngineCategory category);
Icon familyIcon(EngineCategory category);

// Family by family, registration order inside each. An engine that names no
// tagline of its own gets the one kept here for it, else its voice count. Constructs every engine
// once (not initialized) to read its description, so call it before audio
// starts or from a thread that may take a few milliseconds.
std::vector<EngineCard> buildEngineCatalog(const EngineRegistry& registry);

} // namespace zero::ui
