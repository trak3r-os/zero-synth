// ZERO-OS — one 24x24 picture per engine for the browser and the engine card.
// Original pixel art, kept as ASCII in engine_emblems.cpp. An id without a
// drawing gets a badge generated from the id, never an empty space.
#pragma once

#include <cstdint>
#include <string_view>

namespace zero::ui {

struct Emblem {
    static constexpr int kSize = 24;
    std::uint32_t col[kSize] = {}; // bit 0 = top row
};

Emblem emblemFor(std::string_view engineId);
bool hasDrawnEmblem(std::string_view engineId); // false = generated

} // namespace zero::ui
