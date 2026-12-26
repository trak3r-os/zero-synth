// ZERO-OS — tests for the panel's browsers: preset categories, the list that is
// read in slices, jumping by family and category, and the engine emblems.
#include "core/engine_registry.h"
#include "panel_fixture.h"
#include "presets/preset.h"
#include "test_framework.h"
#include "ui/browse.h"
#include "ui/engine_catalog.h"
#include "ui/engine_emblems.h"
#include "ui/preset_list.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <set>
#include <string>
#include <sys/stat.h>
#include <vector>

using namespace zero;
using namespace zero::ui;
using zero::test::layoutIsClean;
using zero::test::openMenu;
using zero::test::TempRoot;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

namespace {

std::string slurp(const std::string& path) {
    std::ifstream f(path);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

void writePreset(TempRoot& root, const std::string& engine, const std::string& file, const std::string& name,
                 const std::string& category) {
    Preset p;
    p.name = name;
    p.engineId = engine;
    p.category = category;
    p.parameters[1] = 0.5f;
    const std::string path = root.path + "/" + engine + "/" + file + ".json";
    std::ofstream(path) << presetToJson(p);
    root.files.push_back(path);
}

} // namespace

ZERO_TEST(PanelBrowse, PresetFilesCarryAnOptionalCategory) {
    Preset p, back;
    std::string err;
    p.name = "X";
    p.engineId = "analog";
    ZERO_CHECK(presetToJson(p).find("category") == std::string::npos); // files without one stay as they were
    ZERO_CHECK(presetFromJson(presetToJson(p), back, err) && back.category.empty());
    p.category = "BASS";
    ZERO_CHECK(presetFromJson(presetToJson(p), back, err) && back.category == "BASS");
    // Lenient: lower case is fine, anything unknown or of the wrong type counts as none.
    auto read = [&](const char* json) { back = Preset{}; ZERO_CHECK(presetFromJson(json, back, err)); return back.category; };
    ZERO_CHECK(read("{\"version\":1,\"name\":\"a\",\"engine\":\"e\",\"category\":\"pad\",\"parameters\":{}}") == "PAD");
    ZERO_CHECK(presetCategoryIndex(read("{\"version\":1,\"name\":\"a\",\"engine\":\"e\",\"category\":\"polka\",\"parameters\":{}}")) == -1);
    ZERO_CHECK(read("{\"version\":1,\"name\":\"a\",\"engine\":\"e\",\"category\":7,\"parameters\":{}}").empty());
    ZERO_CHECK(presetCategoryIndex("BASS") == 0 && presetCategoryIndex("REAL") == kPresetCategoryCount - 1);
}

ZERO_TEST(PanelBrowse, TheHeaderScanAgreesWithTheParserOnEveryFactoryPreset) {
    unsigned files = 0;
    DIR* top = ::opendir(ZERO_PRESETS_DIR);
    ZERO_CHECK(top != nullptr);
    while (dirent* e = top ? ::readdir(top) : nullptr) {
        const std::string dir = std::string(ZERO_PRESETS_DIR) + "/" + e->d_name;
        DIR* d = e->d_name[0] == '.' ? nullptr : ::opendir(dir.c_str());
        if (!d) continue;
        while (dirent* f = ::readdir(d)) {
            const std::string name = f->d_name;
            if (name.size() < 6 || name.compare(name.size() - 5, 5, ".json") != 0) continue;
            const std::string text = slurp(dir + "/" + name);
            Preset p;
            PresetHeader h;
            std::string a, b;
            const bool parsed = presetFromJson(text, p, a), scanned = scanPresetHeader(text, h, b);
            if (parsed != scanned || (parsed && (p.name != h.name || p.engineId != h.engineId || p.category != h.category))) {
                std::printf("  %s/%s: the scan disagrees (%s / %s)\n", dir.c_str(), name.c_str(), a.c_str(), b.c_str());
                ZERO_CHECK(false);
            }
            ++files;
        }
        ::closedir(d);
    }
    if (top) ::closedir(top);
    ZERO_CHECK(files > 100);
}

ZERO_TEST(PanelBrowse, TheHeaderScanRejectsWhatTheParserRejects) {
    Preset p;
    p.name = "Slap \"n\" tickle \\ \xC3\xA9";
    p.engineId = "analog";
    p.category = "BASS";
    p.parameters = {{1, 0.25f}, {2, 1.0f}, {21, 0.0f}};
    const std::string good = presetToJson(p);
    PresetHeader h;
    std::string err;
    ZERO_CHECK(scanPresetHeader(good, h, err) && h.name == p.name && h.engineId == "analog" && h.category == "BASS");
    // Every truncation and a few thousand damaged copies: never accepted by one and refused by the other.
    unsigned differ = 0, seed = 77;
    auto compare = [&](const std::string& text) {
        Preset q;
        std::string a, b;
        PresetHeader s;
        const bool parsed = presetFromJson(text, q, a), scanned = scanPresetHeader(text, s, b);
        if (parsed != scanned || (parsed && (q.name != s.name || q.engineId != s.engineId || q.category != s.category))) {
            if (++differ <= 12) std::printf("  parser %d (%s), scan %d (%s): %s\n", parsed, a.c_str(), scanned, b.c_str(), text.c_str());
        }
    };
    for (std::size_t n = 0; n < good.size(); ++n) compare(good.substr(0, n));
    const char pool[] = "{}[]\",:0123456789.-+eE \\ntrufals\n";
    for (int i = 0; i < 6000; ++i) {
        std::string bad = good;
        for (int k = 0; k < 1 + i % 3; ++k) {
            seed = seed * 1664525u + 1013904223u;
            bad[(seed >> 8) % bad.size()] = pool[(seed >> 3) % (sizeof(pool) - 1)];
        }
        compare(bad);
    }
    ZERO_CHECK(differ == 0);
}

ZERO_TEST(PanelBrowse, PresetsAreGroupedByCategoryThenNameAndReadInSlices) {
    EngineRegistry::instance().registerBuiltinEngines();
    TempRoot factory, user;
    for (TempRoot* r : {&factory, &user}) {
        ::mkdir((r->path + "/analog").c_str(), 0755);
        r->dirs = {r->path + "/analog"};
    }
    writePreset(factory, "analog", "a", "zebra", "BASS");
    writePreset(factory, "analog", "b", "Apple", "BASS");
    writePreset(factory, "analog", "c", "Old One", "");
    writePreset(factory, "analog", "d", "Wind", "FX");
    writePreset(factory, "analog", "e", "Glass", "PAD");
    writePreset(factory, "analog", "f", "mist", "PAD");
    writePreset(user, "analog", "user_01", "USER 01", "BASS"); // your own stay together, whatever they are
    PresetList list;
    list.begin("analog", factory.path, user.path);
    ZERO_CHECK(!list.ready());
    int rounds = 0;
    while (!list.step(2)) { ZERO_CHECK(++rounds < 20); ZERO_CHECK(list.total() == 7 && list.read() < 7); }
    ZERO_CHECK(rounds >= 3); // spread out
    std::string order;
    for (const PresetEntry& e : list.entries()) order += e.title + "|";
    ZERO_CHECK(order == "Apple|zebra|Glass|mist|Wind|Old One|USER 01|");
    ZERO_CHECK(std::strcmp(PresetList::groupName(list.entries()[0].group), "BASS") == 0);
    ZERO_CHECK(std::strcmp(PresetList::groupName(list.entries()[5].group), "PRESET") == 0);
    ZERO_CHECK(std::strcmp(PresetList::groupName(list.entries()[6].group), "USER") == 0);
    // Jumps land on the first entry of a category; backwards first on the start of this one.
    ZERO_CHECK(list.jump(0, 1) == 2 && list.jump(1, 1) == 2 && list.jump(2, 1) == 4 && list.jump(6, 1) == 0);
    ZERO_CHECK(list.jump(3, -1) == 2 && list.jump(2, -1) == 0 && list.jump(0, -1) == 6);
    list.remove(user.path + "/analog/user_01.json");
    ZERO_CHECK(list.entries().size() == 6);
    // The same through the panel: header, cursor and a flick of the knob.
    PanelModel m(EngineRegistry::instance(), factory.path);
    m.selectEngine("analog");
    m.setUserPresetRoot(user.path);
    std::uint64_t now = 1000;
    m.tick(now);
    ZERO_CHECK(!m.presetsReady()); // nothing was read yet
    openMenu(m, HomeItem::Preset);
    ZERO_CHECK(layoutIsClean(m, "a list that is still being read"));
    while (m.working()) m.work(1.0f);
    ZERO_CHECK(m.presetsReady() && m.presets().size() == 7);
    ZERO_CHECK(layoutIsClean(m, "categories"));
    ZERO_CHECK(m.renderLines()[0].find("BASS") != std::string::npos);
    std::vector<int> visited;
    for (int i = 0; i < 12; ++i) {
        m.tick(now += 15);
        const int before = m.cursor();
        m.handleAction(PanelAction::Next);
        if (i > 4 && m.cursor() != before) visited.push_back(m.cursor());
    }
    for (int at : visited) ZERO_CHECK(at == 0 || at == 2 || at == 4 || at == 5 || at == 6);
    ZERO_CHECK(visited.size() >= 2);
    // A calm turn afterwards takes one entry again.
    m.tick(now += 500);
    const int before = m.cursor();
    m.handleAction(PanelAction::Next);
    ZERO_CHECK(m.cursor() == (before + 1) % 7);
}

ZERO_TEST(PanelBrowse, AFlickThroughTheEnginesJumpsByFamily) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    std::uint64_t now = 1000;
    m.tick(now);
    m.selectEngine("analog");
    openMenu(m, HomeItem::Engine);
    const auto& cards = m.engineCards();
    const int count = static_cast<int>(cards.size());
    auto first = [&](int i) { return i == 0 || cards[static_cast<std::size_t>(i)].category != cards[static_cast<std::size_t>(i - 1)].category; };
    // Slowly: every engine once, in family order.
    for (int i = 0; i < count; ++i) {
        const int before = m.cursor();
        m.tick(now += 200);
        m.handleAction(PanelAction::Next);
        ZERO_CHECK(m.cursor() == (before + 1) % count);
    }
    std::set<int> seen;
    for (int i = 0; i < 24; ++i) { // one brisk turn of the encoder
        m.tick(now += 15);
        const int before = m.cursor();
        m.handleAction(PanelAction::Next);
        if (i >= SpinJump::kRunUp && m.cursor() != before) { ZERO_CHECK(first(m.cursor())); seen.insert(static_cast<int>(cards[static_cast<std::size_t>(m.cursor())].category)); }
    }
    std::set<int> families;
    for (const EngineCard& c : cards) families.insert(static_cast<int>(c.category));
    ZERO_CHECK(seen.size() + 1 >= std::min<std::size_t>(families.size(), 7)); // all of them in one turn
    // The simulators close the list, in this copy even without a member.
    ZERO_CHECK(std::strcmp(familyName(EngineCategory::Simulation), "SIMULATORS") == 0);
    for (std::size_t i = 1; i < cards.size(); ++i) ZERO_CHECK(cards[i - 1].category != EngineCategory::Simulation || cards[i].category == EngineCategory::Simulation);
}

ZERO_TEST(PanelBrowse, EveryEngineHasAnEmblemOfItsOwn) {
    EngineRegistry::instance().registerBuiltinEngines();
    std::vector<std::string> ids = EngineRegistry::instance().engineIds();
    for (const char* coming : {"motor", "rotor", "dubsiren", "gizmo", "brown", "tract", "critter", "elements"})
        if (std::find(ids.begin(), ids.end(), coming) == ids.end()) ids.push_back(coming);
    for (const std::string& id : ids) {
        if (!hasDrawnEmblem(id)) std::printf("  %s has no drawn emblem\n", id.c_str());
        ZERO_CHECK(hasDrawnEmblem(id));
    }
    // Unknown engines get a generated one: never blank, never the same.
    for (const char* unknown : {"", "x", "some_engine", "another-engine", "Engine 3000", "zzz"}) {
        ZERO_CHECK(!hasDrawnEmblem(unknown));
        ids.push_back(unknown);
    }
    std::set<std::string> pictures;
    for (const std::string& id : ids) {
        const Emblem e = emblemFor(id);
        int lit = 0, columns = 0;
        std::string bits;
        for (std::uint32_t c : e.col) {
            lit += __builtin_popcount(c);
            columns += c != 0;
            ZERO_CHECK((c >> Emblem::kSize) == 0);
            bits += std::to_string(c) + ",";
        }
        if (lit < 60 || lit > 460 || columns < 14) std::printf("  emblem of '%s': %d pixels, %d columns\n", id.c_str(), lit, columns);
        ZERO_CHECK(lit >= 60 && lit <= 460 && columns >= 14);
        ZERO_CHECK(pictures.insert(bits).second);
    }
}
