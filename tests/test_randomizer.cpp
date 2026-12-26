// ZERO-OS — patch randomizer: every roll of every engine must be a usable
// sound, and each mode must change what it promises and nothing else.
#include "core/engine_registry.h"
#include "core/patch_randomizer.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <dirent.h>
#include <fstream>
#include <set>
#include <sstream>

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

using namespace zero;
using Mode = PatchRandomizer::Mode;

namespace {

constexpr double kRate = 44100.0;

std::unique_ptr<SynthEngine> make(const std::string& id) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create(id);
    if (e && !e->initialize(kRate, 256)) e.reset();
    return e;
}

std::vector<PatchRandomizer::Values> presetsOf(const std::string& id) {
    std::vector<std::string> names;
    const std::string dir = std::string(ZERO_PRESETS_DIR) + "/" + id;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0) names.push_back(n);
        }
        closedir(d);
    }
    std::sort(names.begin(), names.end());
    std::vector<PatchRandomizer::Values> out;
    for (const std::string& n : names) {
        std::ifstream f(dir + "/" + n);
        std::ostringstream ss;
        ss << f.rdbuf();
        Preset p;
        std::string err;
        if (presetFromJson(ss.str(), p, err) && p.engineId == id) out.push_back(p.parameters);
    }
    return out;
}

void prepare(PatchRandomizer& dice, const std::string& id) {
    dice.setEngine(make(id), kRate);
    dice.setLoadLimit(100.0f); // the test machine may be busy: cost is tested on its own
    for (const auto& p : presetsOf(id)) dice.addParent(p);
}

PatchRandomizer::Writes roll(PatchRandomizer& dice, Mode mode, const PatchRandomizer::Values& current, const std::string& section = "") {
    dice.begin(mode, current, section);
    unsigned guard = 0;
    while (!dice.step(4096) && ++guard < 5000) {}
    ZERO_CHECK(guard < 5000);
    return dice.result();
}

PatchRandomizer::Values toValues(const PatchRandomizer::Writes& w) { return {w.begin(), w.end()}; }

struct Heard { float db = -120.0f, peak = 0.0f; bool finite = true; };
// Loudest 0.1 s of C3, held for up to 2.5 s, on a fresh engine.
Heard hear(const std::string& id, const PatchRandomizer::Writes& patch) {
    auto e = make(id);
    for (const auto& w : patch) e->setParameter(w.first, w.second);
    std::vector<float> l(256), r(256);
    const auto render = [&] { // engines add to the buffers
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e->process(l.data(), r.data(), 256);
    };
    for (int i = 0; i < 9; ++i) render();
    e->noteOn(48, 0.85f, 0);
    Heard h;
    double best = 0.0, sum = 0.0;
    for (int b = 1; b <= 430; ++b) {
        render();
        for (int i = 0; i < 256; ++i) {
            h.finite = h.finite && std::isfinite(l[static_cast<std::size_t>(i)]) && std::isfinite(r[static_cast<std::size_t>(i)]);
            sum += 0.5 * (static_cast<double>(l[static_cast<std::size_t>(i)]) * l[static_cast<std::size_t>(i)] +
                          static_cast<double>(r[static_cast<std::size_t>(i)]) * r[static_cast<std::size_t>(i)]);
            h.peak = std::max(h.peak, std::max(std::fabs(l[static_cast<std::size_t>(i)]), std::fabs(r[static_cast<std::size_t>(i)])));
        }
        if (b % 17 == 0) { best = std::max(best, sum / (17 * 256)); sum = 0.0; }
    }
    h.db = 10.0f * std::log10(static_cast<float>(best) + 1.0e-12f);
    return h;
}

} // namespace

// The promise of the button: whatever the engine, a press gives a sound that
// can be heard, is not distorted by overload and is not one of the presets.
ZERO_TEST(Randomizer, EveryEngineGivesUsableSounds) {
    EngineRegistry::instance().registerBuiltinEngines();
    unsigned item = 0;
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        if (!test::shardOwns(item++)) continue;
        PatchRandomizer dice(1234u + item);
        prepare(dice, id);
        const auto parents = presetsOf(id);
        float lowest = 0.0f, highest = -120.0f;
        for (unsigned n = 0; n < 6; ++n) {
            const auto patch = roll(dice, n < 4 ? Mode::New : Mode::Wild, {});
            ZERO_CHECK(patch.size() == make(id)->parameterDescriptors().size());
            const Heard h = hear(id, patch);
            lowest = std::min(lowest, h.db);
            highest = std::max(highest, h.db);
            ZERO_CHECK(h.finite);
            ZERO_CHECK(h.peak <= 1.0f);
            if (h.db < -30.0f || h.db > -5.0f) {
                std::printf("  %s roll %u: %.1f dBFS\n", id.c_str(), n, static_cast<double>(h.db));
                ZERO_CHECK(false);
            }
            for (const auto& p : parents) {
                float distance = 0.0f;
                for (const auto& w : patch) {
                    const auto it = p.find(w.first);
                    if (it != p.end()) distance += std::fabs(it->second - w.second);
                }
                ZERO_CHECK(distance > 0.02f);
            }
        }
        std::printf("  %-12s %.1f .. %.1f dBFS\n", id.c_str(), static_cast<double>(lowest), static_cast<double>(highest));
    }
}

ZERO_TEST(Randomizer, SameSeedSameRolls) {
    PatchRandomizer a(77), b(77), c(78);
    for (PatchRandomizer* d : {&a, &b, &c}) prepare(*d, "viper");
    for (int n = 0; n < 3; ++n) {
        const auto x = roll(a, Mode::New, {}), y = roll(b, Mode::New, {}), z = roll(c, Mode::New, {});
        ZERO_CHECK(x == y);
        ZERO_CHECK(a.name() == b.name());
        ZERO_CHECK(x != z);
    }
}

// One section re-rolled: the others keep every value (volume may follow).
ZERO_TEST(Randomizer, SectionTouchesNothingElse) {
    PatchRandomizer dice(5);
    prepare(dice, "oracle");
    const auto current = presetsOf("oracle").front();
    auto engine = make("oracle");
    ZERO_CHECK(std::find(dice.sections().begin(), dice.sections().end(), "FILTER") != dice.sections().end());
    ZERO_CHECK(std::find(dice.sections().begin(), dice.sections().end(), "MACRO") == dice.sections().end());
    unsigned changed = 0;
    for (int n = 0; n < 4; ++n) {
        const auto patch = toValues(roll(dice, Mode::Section, current, "FILTER"));
        for (const ParameterDescriptor& d : engine->parameterDescriptors()) {
            if (d.name == "VOLUME" || d.group == "MACRO") continue;
            const auto it = current.find(d.id);
            const float was = it == current.end() ? mapRealToNormalized(d, d.defaultValue) : it->second;
            const bool same = std::fabs(patch.at(d.id) - was) < 1.0e-4f;
            if (d.group == "FILTER") changed += same ? 0u : 1u;
            else ZERO_CHECK(same);
        }
    }
    ZERO_CHECK(changed > 4);
}

// Mutations stay near the current sound: same tuning, small steps.
ZERO_TEST(Randomizer, MutationIsSmallAndStaysInTune) {
    PatchRandomizer dice(9);
    prepare(dice, "jove");
    const auto current = presetsOf("jove").front();
    auto engine = make("jove");
    for (int n = 0; n < 5; ++n) {
        const auto patch = toValues(roll(dice, Mode::Mutate, current));
        double sum = 0.0;
        unsigned moved = 0, total = 0;
        for (const ParameterDescriptor& d : engine->parameterDescriptors()) {
            if (d.group == "MACRO" || d.name == "VOLUME") continue;
            const auto it = current.find(d.id);
            const float was = it == current.end() ? mapRealToNormalized(d, d.defaultValue) : it->second;
            const float step = std::fabs(patch.at(d.id) - was);
            if (d.name == "O1 RANGE" || d.name == "O2 RANGE" || d.name == "O2 SEMI") ZERO_CHECK(step < 1.0e-4f);
            sum += step;
            moved += step > 1.0e-4f ? 1u : 0u;
            ++total;
        }
        ZERO_CHECK(moved >= 3);
        ZERO_CHECK(sum / total < 0.08);
    }
}

// A macro that is a second handle on a parameter must agree with it, or the
// patch would depend on the order of the writes.
ZERO_TEST(Randomizer, ResultReadsBackUnchanged) {
    unsigned item = 0;
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        if (!test::shardOwns(item++)) continue;
        PatchRandomizer dice(3);
        prepare(dice, id);
        const auto patch = roll(dice, Mode::Wild, {});
        auto e = make(id);
        for (const auto& w : patch) e->setParameter(w.first, w.second);
        for (const auto& w : patch) {
            if (std::fabs(e->getParameter(w.first) - w.second) > 1.0e-3f) {
                std::printf("  %s id %u: wrote %.4f, reads %.4f\n", id.c_str(), w.first, static_cast<double>(w.second),
                            static_cast<double>(e->getParameter(w.first)));
                ZERO_CHECK(false);
            }
        }
    }
}

// With an impossible cost limit nothing passes: the roll must still end, with
// a preset instead of an unchecked patch.
ZERO_TEST(Randomizer, FallsBackToAPresetWhenNothingFits) {
    PatchRandomizer dice(4);
    prepare(dice, "acid");
    dice.setLoadLimit(0.0f);
    const auto patch = roll(dice, Mode::Wild, {});
    ZERO_CHECK(dice.candidatesTried() > 4);
    const Heard h = hear("acid", patch);
    ZERO_CHECK(h.db > -30.0f);
}

ZERO_TEST(Randomizer, NamesFitThePanel) {
    PatchRandomizer dice(21);
    prepare(dice, "acid");
    std::set<std::string> names;
    for (int n = 0; n < 200; ++n) {
        dice.begin(Mode::New, {});
        ZERO_CHECK(!dice.name().empty() && dice.name().size() <= 16);
        names.insert(dice.name());
    }
    ZERO_CHECK(names.size() > 150);
}
