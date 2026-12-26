// ZERO-OS — who modulates whom in the FM engines, for the operator graph on
// their ALGORITHM page, and where each operator goes in the picture.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace zero::ui {

struct FmGraph {
    static constexpr int kMaxOps = 6;
    int ops = 0;
    std::array<std::uint8_t, kMaxOps> into{}; // bit t of into[m]: operator m+1 modulates operator t+1; 0 = carrier
    std::uint8_t feedback = 0;                // operator with the feedback loop, 0 = none
    bool carrier(int op) const { return into[static_cast<std::size_t>(op)] == 0; }
};

// The graph behind one option of an ALGORITHM / TOPOLOGY list. `option` is its
// position, `label` its name (the four-operator engine is matched by name).
// False for engines and names without a known graph.
bool fmGraphFor(std::string_view engineId, int option, std::string_view label, FmGraph& out);

// Places the operators: carriers on row 0, every modulator one row above the
// highest operator it feeds, centred over them. `column` is in half columns.
struct FmLayout {
    std::array<std::uint8_t, FmGraph::kMaxOps> row{};
    std::array<std::uint8_t, FmGraph::kMaxOps> column{};
    int rows = 0, columns = 0; // columns in half columns
};
FmLayout layoutFmGraph(const FmGraph& g);

} // namespace zero::ui
