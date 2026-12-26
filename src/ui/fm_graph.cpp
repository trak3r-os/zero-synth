#include "ui/fm_graph.h"

#include <algorithm>

namespace zero::ui {

namespace {

struct SixOp { std::uint8_t into[6]; std::uint8_t feedback; };

// The 32 six-operator algorithms, one row each: targets of operators 1..6 as
// bit masks, then the operator with the feedback loop. Derived from the bus
// table the engine plays from (FM6_ALG in third_party/fm6-core/fm6_core.c).
constexpr SixOp kSixOp[32] = {
    {{0x00, 0x01, 0x00, 0x04, 0x08, 0x10}, 6}, // 1
    {{0x00, 0x01, 0x00, 0x04, 0x08, 0x10}, 2}, // 2
    {{0x00, 0x01, 0x02, 0x00, 0x08, 0x10}, 6}, // 3
    {{0x00, 0x01, 0x02, 0x00, 0x08, 0x10}, 6}, // 4
    {{0x00, 0x01, 0x00, 0x04, 0x00, 0x10}, 6}, // 5
    {{0x00, 0x01, 0x00, 0x04, 0x00, 0x10}, 6}, // 6
    {{0x00, 0x01, 0x00, 0x04, 0x04, 0x10}, 6}, // 7
    {{0x00, 0x01, 0x00, 0x04, 0x04, 0x10}, 4}, // 8
    {{0x00, 0x01, 0x00, 0x04, 0x04, 0x10}, 2}, // 9
    {{0x00, 0x01, 0x02, 0x00, 0x08, 0x08}, 3}, // 10
    {{0x00, 0x01, 0x02, 0x00, 0x08, 0x08}, 6}, // 11
    {{0x00, 0x01, 0x00, 0x04, 0x04, 0x04}, 2}, // 12
    {{0x00, 0x01, 0x00, 0x04, 0x04, 0x04}, 6}, // 13
    {{0x00, 0x01, 0x00, 0x04, 0x08, 0x08}, 6}, // 14
    {{0x00, 0x01, 0x00, 0x04, 0x08, 0x08}, 2}, // 15
    {{0x00, 0x01, 0x01, 0x04, 0x01, 0x10}, 6}, // 16
    {{0x00, 0x01, 0x01, 0x04, 0x01, 0x10}, 2}, // 17
    {{0x00, 0x01, 0x01, 0x01, 0x08, 0x10}, 3}, // 18
    {{0x00, 0x01, 0x02, 0x00, 0x00, 0x18}, 6}, // 19
    {{0x00, 0x00, 0x03, 0x00, 0x08, 0x08}, 3}, // 20
    {{0x00, 0x00, 0x03, 0x00, 0x00, 0x18}, 3}, // 21
    {{0x00, 0x01, 0x00, 0x00, 0x00, 0x1c}, 6}, // 22
    {{0x00, 0x00, 0x02, 0x00, 0x00, 0x18}, 6}, // 23
    {{0x00, 0x00, 0x00, 0x00, 0x00, 0x1c}, 6}, // 24
    {{0x00, 0x00, 0x00, 0x00, 0x00, 0x18}, 6}, // 25
    {{0x00, 0x00, 0x02, 0x00, 0x08, 0x08}, 6}, // 26
    {{0x00, 0x00, 0x02, 0x00, 0x08, 0x08}, 3}, // 27
    {{0x00, 0x01, 0x00, 0x04, 0x08, 0x00}, 5}, // 28
    {{0x00, 0x00, 0x00, 0x04, 0x00, 0x10}, 6}, // 29
    {{0x00, 0x00, 0x00, 0x04, 0x08, 0x00}, 5}, // 30
    {{0x00, 0x00, 0x00, 0x00, 0x00, 0x10}, 6}, // 31
    {{0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 6}, // 32
};

// Four operators: 4 is always a carrier, operators only feed higher ones.
struct FourOp { const char* name; std::uint8_t into[4]; };
constexpr FourOp kFourOp[] = {
    {"CHAIN", {0x02, 0x04, 0x08, 0}},     // 1>2>3>4
    {"Y STACK", {0x04, 0x04, 0x08, 0}},   // 1+2>3>4
    {"BRANCH", {0x02, 0x08, 0x08, 0}},    // 1>2>4, 3>4
    {"STACK+1", {0x02, 0x04, 0, 0}},      // 1>2>3, 4
    {"PAIRS", {0x04, 0x08, 0, 0}},        // 1>3, 2>4
    {"FAN", {0x0E, 0, 0, 0}},             // 1>2, 1>3, 1>4
    {"PAIR+2", {0x02, 0, 0, 0}},          // 1>2, 3, 4
    {"ADDITIVE", {0, 0, 0, 0}},           // 1, 2, 3, 4
    {"MULTI MOD", {0x08, 0x08, 0x08, 0}}, // 1+2+3>4
};

} // namespace

bool fmGraphFor(std::string_view engineId, int option, std::string_view label, FmGraph& out) {
    out = FmGraph{};
    if (engineId == "fm6") {
        if (option < 0 || option >= 32) return false;
        out.ops = 6;
        std::copy(kSixOp[option].into, kSixOp[option].into + 6, out.into.begin());
        out.feedback = kSixOp[option].feedback;
        return true;
    }
    if (engineId == "fm")
        for (const FourOp& f : kFourOp)
            if (label == f.name) {
                out.ops = 4;
                std::copy(f.into, f.into + 4, out.into.begin());
                return true; // the loop depends on another parameter (FB OP)
            }
    return false;
}

FmLayout layoutFmGraph(const FmGraph& g) {
    FmLayout l;
    // Rows: longest path down to a carrier. Six operators settle in five passes.
    for (int pass = 0; pass < g.ops; ++pass)
        for (int m = 0; m < g.ops; ++m)
            for (int t = 0; t < g.ops; ++t)
                if (g.into[static_cast<std::size_t>(m)] & (1u << t))
                    l.row[static_cast<std::size_t>(m)] =
                        std::max<std::uint8_t>(l.row[static_cast<std::size_t>(m)],
                                               static_cast<std::uint8_t>(l.row[static_cast<std::size_t>(t)] + 1u));
    // Columns: every operator without a modulator of its own takes the next
    // free one; the others stand in the middle of what feeds them. Operators
    // are visited from the carriers up, left to right.
    std::array<bool, FmGraph::kMaxOps> placed{};
    int next = 0;
    auto place = [&](auto&& self, int op) -> void {
        const auto at = static_cast<std::size_t>(op);
        if (placed[at]) return;
        placed[at] = true;
        int lo = 1000, hi = -1;
        for (int m = 0; m < g.ops; ++m) {
            if (!(g.into[static_cast<std::size_t>(m)] & (1u << op)) || placed[static_cast<std::size_t>(m)]) continue;
            self(self, m);
            lo = std::min<int>(lo, l.column[static_cast<std::size_t>(m)]);
            hi = std::max<int>(hi, l.column[static_cast<std::size_t>(m)]);
        }
        if (hi < 0) { lo = hi = next; next += 2; }
        l.column[at] = static_cast<std::uint8_t>((lo + hi) / 2);
    };
    for (int op = 0; op < g.ops; ++op)
        if (g.carrier(op)) place(place, op);
    // One operator that feeds several stands above their middle.
    for (int m = 0; m < g.ops; ++m) {
        int lo = 1000, hi = -1, targets = 0;
        for (int t = 0; t < g.ops; ++t)
            if (g.into[static_cast<std::size_t>(m)] & (1u << t)) {
                lo = std::min<int>(lo, l.column[static_cast<std::size_t>(t)]);
                hi = std::max<int>(hi, l.column[static_cast<std::size_t>(t)]);
                ++targets;
            }
        if (targets > 1) l.column[static_cast<std::size_t>(m)] = static_cast<std::uint8_t>((lo + hi) / 2);
    }
    for (int op = 0; op < g.ops; ++op) {
        l.rows = std::max(l.rows, l.row[static_cast<std::size_t>(op)] + 1);
        l.columns = std::max(l.columns, l.column[static_cast<std::size_t>(op)] + 1);
    }
    return l;
}

} // namespace zero::ui
