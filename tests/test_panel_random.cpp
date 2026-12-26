// ZERO-OS — tests for the RANDOM screen and the double push that rolls one
// SOUND page: what is sent, what it is called, and the way back.
#include "core/engine_registry.h"
#include "panel_fixture.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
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

struct Table {
    explicit Table(const std::string& engine = "chorus_poly")
        : m((EngineRegistry::instance().registerBuiltinEngines(), EngineRegistry::instance()), ZERO_PRESETS_DIR) {
        m.tick(now);
        m.selectEngine(engine);
    }
    void act(PanelAction a, unsigned after = 400) { m.tick(now += after); m.handleAction(a); }
    void finish() {
        int guard = 0;
        while (m.working() && ++guard < 20000) { m.tick(now += 20); m.work(20.0f); }
        ZERO_CHECK(!m.working());
    }
    void openRandom() {
        openMenu(m, HomeItem::Random);
        m.tick(now += 1000);
        finish();
    }
    void choose(RandomChoice c) {
        for (int i = 0; i < m.randomChoiceCount() && m.randomChoice(m.cursor()) != c; ++i) act(PanelAction::Next);
        ZERO_CHECK(m.randomChoice(m.cursor()) == c);
    }
    void settle() { m.tick(now += 3000); } // messages are gone, the burst is over
    void roll() { act(PanelAction::Select); ZERO_CHECK(m.rolling()); finish(); }
    std::vector<float> sound() {
        std::vector<float> v;
        for (const auto& d : m.descriptors()) v.push_back(m.engine()->getParameter(d.id));
        return v;
    }
    std::uint64_t now = 1000;
    PanelModel m;
};

unsigned differing(const std::vector<float>& a, const std::vector<float>& b) {
    unsigned n = 0;
    for (std::size_t i = 0; i < a.size(); ++i) n += std::fabs(a[i] - b[i]) > 1e-4f;
    return n;
}

} // namespace

ZERO_TEST(PanelRandom, APushRollsANewNamedSoundAndUndoBringsBackTheOldOne) {
    Table t;
    ZERO_CHECK(t.m.loadPreset(1));
    const std::vector<float> before = t.sound();
    const std::string name = t.m.currentPresetName();
    t.openRandom();
    ZERO_CHECK(t.m.screen() == PanelScreen::Random && !t.m.rolling() && t.m.landedMs() == PanelModel::kNever);
    ZERO_CHECK(t.m.randomChoice(t.m.cursor()) == RandomChoice::New); // the most wanted one is under the thumb
    t.act(PanelAction::Select);
    ZERO_CHECK(t.m.rolling());
    ZERO_CHECK(differing(before, t.sound()) == 0);  // the old sound plays on
    ZERO_CHECK(t.m.currentPresetName() == name);
    ZERO_CHECK(layoutIsClean(t.m, "rolling"));
    const int face = t.m.dieFace();
    t.act(PanelAction::Select, 30); // pushing on changes nothing and is not kept for later
    t.act(PanelAction::Select, 30);
    t.finish();
    ZERO_CHECK(!t.m.rolling() && t.m.landedMs() < 1000);
    ZERO_CHECK(t.m.undoDepth() == 1);
    ZERO_CHECK(t.m.dieFace() == face && face >= 1 && face <= 6);
    ZERO_CHECK(differing(before, t.sound()) > 5);
    const std::string rolled = t.m.currentPresetName();
    ZERO_CHECK(!rolled.empty() && rolled.size() <= 16 && rolled != name);
    ZERO_CHECK(t.m.rolled() && !t.m.edited() && t.m.currentPresetPath().empty());
    t.settle();
    ZERO_CHECK(layoutIsClean(t.m, "landed"));
    t.roll();
    ZERO_CHECK(t.m.dieFace() != face); // it can be seen to have been thrown
    ZERO_CHECK(t.m.undoDepth() == 2);
    t.choose(RandomChoice::Undo);
    t.act(PanelAction::Select);
    ZERO_CHECK(t.m.currentPresetName() == rolled && t.m.rolled());
    t.act(PanelAction::Select);
    ZERO_CHECK(t.m.currentPresetName() == name && !t.m.rolled());
    ZERO_CHECK(differing(before, t.sound()) == 0);
    t.act(PanelAction::Select);
    ZERO_CHECK(t.m.toastIsError()); // nothing left to undo
    ZERO_CHECK(differing(before, t.sound()) == 0);
}

ZERO_TEST(PanelRandom, EightRollsCanBeTakenBack) {
    Table t("sine");
    t.openRandom();
    std::vector<std::vector<float>> sounds{t.sound()};
    for (int i = 0; i < 10; ++i) { t.roll(); sounds.push_back(t.sound()); }
    ZERO_CHECK(t.m.undoDepth() == SoundHistory::kDepth);
    t.choose(RandomChoice::Undo);
    for (unsigned i = 0; i < SoundHistory::kDepth; ++i) {
        t.act(PanelAction::Select);
        ZERO_CHECK(differing(sounds[sounds.size() - 2 - i], t.sound()) == 0);
    }
    ZERO_CHECK(t.m.undoDepth() == 0);
}

ZERO_TEST(PanelRandom, ALongPushCancelsTheRollAndKeepsTheSound) {
    Table t;
    t.openRandom();
    const std::vector<float> before = t.sound();
    t.act(PanelAction::Select);
    t.m.work(1.0f);
    t.act(PanelAction::Back);
    ZERO_CHECK(!t.m.rolling() && t.m.screen() == PanelScreen::Random);
    t.finish();
    ZERO_CHECK(differing(before, t.sound()) == 0 && t.m.undoDepth() == 0);
    t.act(PanelAction::Back);
    ZERO_CHECK(t.m.screen() == PanelScreen::Home);
    // Leaving in the middle of a roll by switching the engine drops it too.
    openMenu(t.m, HomeItem::Random);
    t.act(PanelAction::Select);
    t.m.selectEngine("sine");
    ZERO_CHECK(!t.m.rolling() && t.m.undoDepth() == 0);
    t.finish();
    ZERO_CHECK(t.m.currentEngineId() == "sine" && !t.m.rolled());
}

ZERO_TEST(PanelRandom, MutateStaysCloserThanNewAndASectionChangesOnlyItself) {
    Table t;
    t.openRandom();
    const std::vector<float> start = t.sound();
    float moved[2] = {0.0f, 0.0f};
    for (int round = 0; round < 6; ++round)
        for (int k = 0; k < 2; ++k) {
            t.choose(k ? RandomChoice::New : RandomChoice::Mutate);
            t.roll();
            const std::vector<float> now = t.sound();
            for (std::size_t i = 0; i < now.size(); ++i) moved[k] += std::fabs(now[i] - start[i]);
            t.choose(RandomChoice::Undo);
            t.act(PanelAction::Select);
        }
    ZERO_CHECK(moved[0] > 0.0f && moved[0] < 0.7f * moved[1]);
    // One section: only its parameters, the name stays, marked as edited.
    const std::string name = t.m.currentPresetName();
    unsigned sections = 0;
    for (int i = 0; i < t.m.randomChoiceCount(); ++i) {
        while (t.m.cursor() != i) t.act(PanelAction::Next);
        ZERO_CHECK(layoutIsClean(t.m, std::string("random ") + t.m.randomChoiceName(i)));
        if (t.m.randomChoice(i) != RandomChoice::Section) continue;
        ++sections;
        const std::string section = t.m.randomChoiceName(i);
        const std::vector<float> before = t.sound();
        t.roll();
        const std::vector<float> after = t.sound();
        ZERO_CHECK(t.m.currentPresetName() == name && t.m.edited());
        if (section == "FX") // the effects have a group of their own in every engine
            for (std::size_t k = 0; k < after.size(); ++k)
                if (std::fabs(after[k] - before[k]) > 1e-4f) { // the loudness is evened out with the volume
                    const auto& d = t.m.descriptors()[k];
                    if (d.group != "FX" && d.group != "MACRO" && d.name != "VOLUME") std::printf("  FX changed %s / %s\n", d.group.c_str(), d.name.c_str());
                    ZERO_CHECK(d.group == "FX" || d.group == "MACRO" || d.name == "VOLUME");
                }
        t.choose(RandomChoice::Undo);
        t.act(PanelAction::Select);
        ZERO_CHECK(differing(before, t.sound()) == 0);
    }
    ZERO_CHECK(sections >= 3);
}

ZERO_TEST(PanelRandom, ADoublePushRollsTheSoundPageAndTheLongPushAfterItTakesItBack) {
    Table t;
    openMenu(t.m, HomeItem::Sound);
    int filter = -1;
    for (std::size_t i = 0; i < t.m.pages().size(); ++i) if (t.m.pages()[i].graph == PageGraph::Filter) filter = static_cast<int>(i);
    ZERO_CHECK(filter >= 0);
    while (t.m.soundPage() != filter) t.act(PanelAction::Next);
    const std::vector<float> before = t.sound();
    // Two calm pushes open the page and then a parameter, as ever.
    t.act(PanelAction::Select);
    t.act(PanelAction::Select);
    ZERO_CHECK(t.m.editing() && !t.m.rolling());
    t.act(PanelAction::Back);
    t.act(PanelAction::Back);
    ZERO_CHECK(t.m.soundSlot() == -1);
    // Two quick ones roll it.
    t.act(PanelAction::Select);
    t.act(PanelAction::Select, 150);
    ZERO_CHECK(t.m.rolling() && !t.m.editing() && t.m.soundSlot() == -1);
    t.finish();
    ZERO_CHECK(t.m.screen() == PanelScreen::Sound && t.m.soundPage() == filter);
    ZERO_CHECK(t.m.toast().find("ROLLED") != std::string::npos);
    ZERO_CHECK(differing(before, t.sound()) > 0 && t.m.edited());
    t.act(PanelAction::Back);
    ZERO_CHECK(differing(before, t.sound()) == 0 && t.m.screen() == PanelScreen::Sound);
    t.act(PanelAction::Back);
    ZERO_CHECK(t.m.screen() == PanelScreen::Home);
}

ZERO_TEST(PanelRandom, ARolledSoundIsSavedUnderItsOwnName) {
    TempRoot root;
    Table t("analog");
    root.dirs = {root.path + "/analog"};
    root.files = {root.path + "/analog/user_01.json", root.path + "/analog/user_02.json"};
    t.m.setUserPresetRoot(root.path);
    t.openRandom();
    t.roll();
    const std::string rolled = t.m.currentPresetName();
    const std::vector<float> sound = t.sound();
    t.choose(RandomChoice::Save); // right there, without a detour through the menu
    t.act(PanelAction::Select);
    ZERO_CHECK(t.m.currentPresetIsUser() && t.m.currentPresetName() == rolled && !t.m.rolled());
    Preset p;
    std::string err;
    std::ifstream f(root.files[0]);
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    ZERO_CHECK(presetFromJson(text, p, err) && p.name == rolled && p.engineId == "analog");
    // Listed, and it comes back as it was.
    t.m.loadPreset(0);
    unsigned at = 0;
    while (at < t.m.presets().size() && t.m.presetTitle(at) != rolled) ++at;
    ZERO_CHECK(at < t.m.presets().size() && t.m.presetIsUser(at) && t.m.loadPreset(at));
    ZERO_CHECK(differing(sound, t.sound()) == 0);
    // An edited one is an ordinary user preset again.
    t.m.engine()->setParameter(t.m.descriptors()[0].id, 0.5f);
    openMenu(t.m, HomeItem::Save);
    ZERO_CHECK(t.m.saveRowTarget(SaveRow::New) == "USER 02");
}

ZERO_TEST(PanelRandom, EveryEngineRollsAndEveryRollFitsTheScreen) {
    EngineRegistry::instance().registerBuiltinEngines();
    unsigned item = 0;
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        if (!zero::test::shardOwns(item++)) continue;
        Table t(id);
        t.openRandom();
        for (RandomChoice c : {RandomChoice::New, RandomChoice::Wild}) {
            const std::vector<float> before = t.sound();
            t.choose(c);
            t.roll();
            if (differing(before, t.sound()) == 0) std::printf("  %s: the roll changed nothing\n", id.c_str());
            ZERO_CHECK(differing(before, t.sound()) > 0);
            t.settle();
            ZERO_CHECK(layoutIsClean(t.m, id + " " + t.m.currentPresetName()));
        }
        t.act(PanelAction::Back);
        ZERO_CHECK(layoutIsClean(t.m, id + " home, rolled"));
    }
}
