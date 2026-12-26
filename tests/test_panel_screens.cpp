// ZERO-OS — tests for the panel's screens: typography, layout of every page
// of every engine, values in real units, and the SOUND / MACROS / PRESET /
// SAVE interactions. No hardware: a model, a framebuffer, a fake clock.
#include "core/engine_registry.h"
#include "panel_fixture.h"
#include "presets/preset.h"
#include "test_framework.h"
#include "ui/fm_graph.h"
#include "ui/gfx.h"
#include "ui/panel_view.h"
#include "ui/param_graphs.h"
#include "ui/param_pages.h"
#include "ui/scope_view.h"
#include "ui/user_presets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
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

bool exists(const std::string& path) { return ::access(path.c_str(), F_OK) == 0; }

ParameterDescriptor param(ParameterType type, float min, float max, const char* unit = "", std::vector<std::string> options = {},
                          ParameterCurve curve = ParameterCurve::Linear) {
    ParameterDescriptor d;
    d.name = "X";
    d.type = type;
    d.min = min;
    d.max = max;
    d.unit = unit;
    d.options = std::move(options);
    d.curve = curve;
    return d;
}

} // namespace

// ---- typography -------------------------------------------------------------------

ZERO_TEST(PanelScreens, EveryFaceCoversPrintableAscii) {
    for (Font f : {Font::Tiny, Font::Text, Font::TextBold, Font::Big}) {
        for (char c = 33; c < 127; ++c) {
            const Glyph& g = glyph(f, c);
            ZERO_CHECK(g.width >= 1 && g.width <= 11);
            unsigned bits = 0;
            for (unsigned i = 0; i < g.width; ++i) bits |= g.col[i];
            ZERO_CHECK(bits != 0);
            // Nothing hangs lower than two rows under the base line.
            ZERO_CHECK((bits >> (fontHeight(f) + 2)) == 0);
        }
        // Numbers do not jitter: all digits have one width.
        for (char c = '1'; c <= '9'; ++c) ZERO_CHECK(glyph(f, c).width == glyph(f, '0').width);
        // Letters that are easily confused stay apart.
        ZERO_CHECK(std::memcmp(glyph(f, 'O').col, glyph(f, 'D').col, sizeof(Glyph::col)) != 0);
        ZERO_CHECK(std::memcmp(glyph(f, 'S').col, glyph(f, '5').col, sizeof(Glyph::col)) != 0);
        ZERO_CHECK(std::memcmp(glyph(f, 'B').col, glyph(f, '8').col, sizeof(Glyph::col)) != 0);
    }
    ZERO_CHECK(fontHeight(Font::Tiny) == 5 && fontHeight(Font::Text) == 7 && fontHeight(Font::Big) == 12);
    // Big is drawn, not a doubled 5x7: its strokes do not come in 2x2 blocks only.
    bool odd = false;
    const Glyph& s = glyph(Font::Big, 'S');
    for (unsigned i = 0; i < s.width; ++i)
        for (unsigned y = 0; y + 1 < 12; y += 2) odd = odd || (((s.col[i] >> y) & 1u) != ((s.col[i] >> (y + 1)) & 1u));
    ZERO_CHECK(odd);
}

ZERO_TEST(PanelScreens, TextIsShortenedNeverCut) {
    using namespace gfx;
    const std::string name = "Portamento Whistle Lead";
    for (int width = 0; width < 140; ++width) {
        const std::string s(std::string_view(fitText(Font::Text, name, width)));
        ZERO_CHECK(textWidth(Font::Text, s) <= width);
        if (!s.empty() && s != name) ZERO_CHECK(s.size() > 2 && s.compare(s.size() - 2, 2, "..") == 0);
    }
    ZERO_CHECK(std::string_view(fitText(Font::Text, name, 200)) == name);
    for (int width = 0; width < 60; ++width) { // as many letters as fit, and not one less
        const std::string word = "NATURAL", s(std::string_view(headOf(Font::Tiny, word, width)));
        ZERO_CHECK(word.compare(0, s.size(), s) == 0 && (s.empty() || textWidth(Font::Tiny, s) <= width));
        if (s != word) ZERO_CHECK(textWidth(Font::Tiny, word.substr(0, s.size() + 1)) > width);
    }
    ZERO_CHECK(std::string_view(headOf(Font::Tiny, "LOW PASS", textWidth(Font::Tiny, "LOW P") - 1)) == "LOW");
    ZERO_CHECK(std::string_view(headOf(Font::Tiny, "OK", 15)) == "OK" && headOf(Font::Tiny, "OK", 2).empty());
    ZERO_CHECK(headlineFont("FM6", 118) == Font::Big);
    ZERO_CHECK(headlineFont("COMPLEX OSCILLATOR", 119) != Font::Big);
    // A scrolling text stays inside its window at every phase.
    for (unsigned phase = 0; phase < 200; ++phase) {
        Ssd1306Display d;
        drawMarquee(Canvas(d), 40, 20, 50, name, Font::Text, phase);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 128; ++x)
                if (d.pixel(x, y)) ZERO_CHECK(x >= 40 && x < 90 && y >= 20 && y < 29);
    }
}

// ---- values -----------------------------------------------------------------------

ZERO_TEST(PanelScreens, ValuesReadInRealUnits) {
    const auto hz = param(ParameterType::Continuous, 20.0f, 20000.0f, "Hz", {}, ParameterCurve::Exponential);
    ZERO_CHECK(formatValue(hz, 0.0f).joined() == "20 Hz" || formatValue(hz, 0.0f).joined() == "20.0 Hz");
    ZERO_CHECK(formatValue(hz, 1.0f).joined() == "20.0 kHz");
    ZERO_CHECK(formatValue(hz, 0.5f).unit == "Hz");              // 632 Hz
    const auto sec = param(ParameterType::Continuous, 0.0f, 5.0f, "s");
    ZERO_CHECK(formatValue(sec, 0.01f).unit == "ms");
    ZERO_CHECK(formatValue(sec, 0.5f).joined() == "2.50 s");
    const auto semis = param(ParameterType::Continuous, -24.0f, 24.0f, "st");
    ZERO_CHECK(formatValue(semis, 0.5f).number == "0");
    ZERO_CHECK(formatValue(semis, 1.0f).number == "+24");
    ZERO_CHECK(isBipolar(semis) && !isBipolar(sec));
    const auto wave = param(ParameterType::Enumerated, 0.0f, 2.0f, "", {"saw", "pulse", "sine"});
    ZERO_CHECK(formatValue(wave, 0.0f).number == "SAW" && formatValue(wave, 1.0f).number == "SINE");
    const auto toggle = param(ParameterType::Toggle, 0.0f, 1.0f);
    ZERO_CHECK(formatValue(toggle, 0.0f).number == "OFF" && formatValue(toggle, 1.0f).number == "ON");
}

ZERO_TEST(PanelScreens, StepsAreFineWhenSlowAndLargeWhenSpun) {
    KnobSpeed slow, fast, casual;
    float s = 0.0f, f = 0.0f;
    for (std::uint64_t t = 0; t < 10; ++t) s = slow.detent(1, 1000 + t * 300);
    for (std::uint64_t t = 0; t < 20; ++t) f = fast.detent(1, 1000 + t * 15);
    float c10 = 0.0f;
    for (std::uint64_t t = 0; t < 10; ++t) c10 = casual.detent(1, 1000 + t * 100);
    ZERO_CHECK(c10 > 3.0f && c10 < 5.0f); // a relaxed turn: about 2 % per detent
    ZERO_CHECK_NEAR(s, 1.0f, 0.01f);
    ZERO_CHECK(f > 6.0f && f <= KnobSpeed::kMax);
    ZERO_CHECK_NEAR(fast.detent(-1, 1300), 1.0f, 0.01f); // turning back is precise at once
    const auto c = param(ParameterType::Continuous, 0.0f, 1.0f);
    ZERO_CHECK_NEAR(stepValue(c, 0.5f, 1, 1.0f), 0.505f, 1e-6f);
    ZERO_CHECK(stepValue(c, 0.99f, 1, 10.0f) == 1.0f && stepValue(c, 0.01f, -1, 10.0f) == 0.0f);
    // A list moves one entry per detent however fast the knob is.
    const auto e = param(ParameterType::Enumerated, 0.0f, 3.0f, "", {"A", "B", "C", "D"});
    ZERO_CHECK_NEAR(stepValue(e, 0.0f, 1, 10.0f), 1.0f / 3.0f, 1e-6f);
    ZERO_CHECK(stepValue(e, 1.0f, 1, 1.0f) == 1.0f);
    // The full range takes a handful of turns when fine, well under one when spun (24 detents a turn).
    float v = 0.0f;
    int detents = 0;
    KnobSpeed k;
    for (std::uint64_t t = 0; v < 1.0f; t += 15, ++detents) v = stepValue(c, v, 1, k.detent(1, t));
    ZERO_CHECK(detents < 40);
}

// ---- pages ------------------------------------------------------------------------

ZERO_TEST(PanelScreens, EveryParameterOfEveryEngineIsOnExactlyOnePage) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        const auto e = EngineRegistry::instance().create(id);
        const auto& d = e->parameterDescriptors();
        ZERO_CHECK(d.size() <= PatchValues::kMax);
        std::vector<int> seen(d.size(), 0);
        for (const ParamPage& page : buildParamPages(d)) {
            ZERO_CHECK(!page.title.empty() && !page.slots.empty() && page.slots.size() <= kMaxSlotsPerPage);
            ZERO_CHECK(gfx::textWidth(Font::TextBold, page.title) < 100); // leaves room for the page number
            std::set<std::string> names;
            for (const ParamSlot& s : page.slots) {
                ZERO_CHECK(s.index < d.size());
                ++seen[s.index];
                ZERO_CHECK(!s.label.empty() && !s.shortName.empty() && s.shortName.size() <= 4);
                names.insert(s.label);
            }
            if (names.size() != page.slots.size()) std::printf("  %s / %s has two parameters of the same name\n", id.c_str(), page.title.c_str());
            ZERO_CHECK(names.size() == page.slots.size());
        }
        for (std::size_t i = 0; i < seen.size(); ++i) {
            // A release that is a macro also completes the envelope it belongs to.
            const bool macro = d[i].id >= 21 && d[i].id <= 24;
            if (seen[i] != 1 && !(macro && seen[i] == 2)) std::printf("  %s / %s is on %d pages\n", id.c_str(), d[i].name.c_str(), seen[i]);
            ZERO_CHECK(seen[i] == 1 || (macro && seen[i] == 2));
        }
    }
}

ZERO_TEST(PanelScreens, NamedGroupsKeepTheirOrderAndTheFilterPageGetsItsCurve) {
    std::vector<ParameterDescriptor> d;
    auto add = [&](const char* name, const char* group, const char* unit = "") {
        auto p = param(ParameterType::Continuous, 0.0f, 1.0f, unit);
        p.id = static_cast<ParameterId>(d.size() + 1);
        p.name = name;
        p.group = group;
        d.push_back(p);
    };
    add("OSC1 LEVEL", "OSC 1");
    add("CUTOFF", "FILTER", "Hz");
    add("RESONANCE", "FILTER");
    add("DLY MIX", "FX");
    add("AMP ATTACK", "AMP");
    add("AMP DECAY", "AMP");
    add("AMP SUSTAIN", "AMP");
    add("AMP RELEASE", "AMP");
    add("OSC1 TUNE", "OSC 1");
    add("OSC 1", "OSC 1"); // its level, in an engine's own words
    const auto pages = buildParamPages(d);
    ZERO_CHECK(pages.size() == 4);
    ZERO_CHECK(pages[0].title == "OSC 1" && pages[0].slots.size() == 3 && pages[0].slots[2].label == "OSC 1");
    ZERO_CHECK(pages[1].title == "FILTER" && pages[1].graph == PageGraph::Filter);
    ZERO_CHECK(pages[2].title == "AMP" && pages[2].graph == PageGraph::Envelope);
    ZERO_CHECK(pages[3].title == "FX"); // effects always close the list
}

ZERO_TEST(PanelScreens, PageTitlesLabelsAndPicturesOfLongGroups) {
    std::vector<ParameterDescriptor> d;
    auto add = [&](const char* name, const char* group, std::vector<std::string> options = {}) {
        auto p = param(options.empty() ? ParameterType::Continuous : ParameterType::Enumerated, 0.0f,
                       options.empty() ? 1.0f : static_cast<float>(options.size() - 1), "");
        p.id = static_cast<ParameterId>(d.size() + 1);
        p.name = name;
        p.group = group;
        p.options = std::move(options);
        d.push_back(p);
    };
    add("PW/SPREAD", "OSC 2");
    for (const char* n : {"SEMI", "FINE", "SYNC", "FM", "RING", "TRACK", "DRIFT"}) add(n, "OSC 2");
    add("OSC BAL", "MIXER");
    add("NOISE", "MIXER");
    add("SUB WAVE", "MIXER", {"SQUARE", "TRI"});
    add("WAVE", "LFO", {"SINE", "SAW"});
    add("L1>PITCH", "LFO");
    add("VEL>FILT", "LFO");
    for (int i = 0; i < 8; ++i) add((std::string("SEND ") + static_cast<char>('A' + i)).c_str(), "ROUTING");
    const auto pages = buildParamPages(d);
    ZERO_CHECK(pages.size() == 6);
    ZERO_CHECK(pages[0].title == "OSC 2A" && pages[1].title == "OSC 2B"); // not "OSC 2 1"
    ZERO_CHECK(pages[0].slots[0].label == "PW/SPREAD" && pages[0].slots[0].shortName == "PW");
    ZERO_CHECK(pages[2].title == "MIXER" && pages[2].graph == PageGraph::Dials); // the wave is a detail there
    ZERO_CHECK(pages[3].title == "LFO" && pages[3].graph == PageGraph::Wave && pages[3].slots[1].shortName == "PIT" &&
               pages[3].slots[2].shortName == "VEL");
    ZERO_CHECK(pages[4].title == "ROUTING 1" && pages[5].title == "ROUTING 2");
}

ZERO_TEST(PanelScreens, FilterCurveFollowsCutoffResonanceAndType) {
    const FilterShape lp12{FilterKind::LowPass, 2}, lp24{FilterKind::LowPass, 4}, hp12{FilterKind::HighPass, 2}, bp12{FilterKind::BandPass, 2};
    ZERO_CHECK_NEAR(filterResponseDb(lp24, 50.0f, 1000.0f, 0.0f), 0.0f, 0.5f);
    ZERO_CHECK(filterResponseDb(lp24, 8000.0f, 1000.0f, 0.0f) < -40.0f);
    ZERO_CHECK(filterResponseDb(lp12, 8000.0f, 1000.0f, 0.0f) > filterResponseDb(lp24, 8000.0f, 1000.0f, 0.0f) + 10.0f);
    ZERO_CHECK(filterResponseDb(hp12, 50.0f, 1000.0f, 0.0f) < -40.0f);
    ZERO_CHECK(filterResponseDb(bp12, 1000.0f, 1000.0f, 0.5f) > filterResponseDb(bp12, 500.0f, 1000.0f, 0.5f) + 6.0f);
    // Resonance is a hump at the corner that grows all the way up the knob.
    float last = -100.0f;
    for (float r = 0.0f; r <= 1.0f; r += 0.125f) {
        const float peak = filterResponseDb(lp24, 1000.0f, 1000.0f, r);
        ZERO_CHECK(peak > last + 1.5f);
        last = peak;
    }
    ZERO_CHECK(last > 14.0f);
    // The type comes from the names engines give their modes.
    auto is = [](const char* label, FilterKind kind, int poles) {
        const FilterShape f = filterShapeOf(label);
        return f.kind == kind && f.poles == poles;
    };
    ZERO_CHECK(is("HP12", FilterKind::HighPass, 2) && is("LP24", FilterKind::LowPass, 4));
    ZERO_CHECK(is("BP24", FilterKind::BandPass, 4) && is("LADDER", FilterKind::LowPass, 4));
}

// Pages, values and a frame to draw one graphic into.
struct Drawing {
    explicit Drawing(const std::string& id)
        : engine((EngineRegistry::instance().registerBuiltinEngines(), EngineRegistry::instance().create(id))),
          pages(buildParamPages(engine->parameterDescriptors())), values(engine->parameterDescriptors().size()) {
        for (std::size_t i = 0; i < values.size(); ++i)
            values[i] = mapRealToNormalized(engine->parameterDescriptors()[i], engine->parameterDescriptors()[i].defaultValue);
    }
    const ParamPage& page(PageGraph g) const {
        for (const ParamPage& p : pages) if (p.graph == g) return p;
        ZERO_CHECK(false);
        return pages.front();
    }
    ParamValues v() const { return {engine->parameterDescriptors(), values.data(), values.data()}; }
    float& at(const ParamPage& p, ParamRole role) { return values[p.find(role)->index]; }
    std::unique_ptr<SynthEngine> engine;
    std::vector<ParamPage> pages;
    std::vector<float> values;
};
int topLit(const Ssd1306Display& d, int x, int y0, int y1) {
    for (int y = y0; y < y1; ++y) if (d.pixel(x, y)) return y;
    return y1;
}

ZERO_TEST(PanelScreens, TheFilterDrawingStandsWhereTheKnobStands) {
    Drawing g("chorus_poly");
    const ParamPage& page = g.page(PageGraph::Filter);
    const gfx::Rect r{2, 10, 124, 36};
    g.at(page, ParamRole::Resonance) = 1.0f;
    int lastX = -1;
    for (float cut : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        g.at(page, ParamRole::Cutoff) = cut;
        Ssd1306Display d;
        drawFilter(gfx::Canvas(d), r, page, g.v());
        // The hump: the highest part of the curve (the dotted marker above it has gaps, the curve has none).
        int best = r.y + r.h, x0 = 0, x1 = 0;
        for (int x = r.x; x < r.x + r.w; ++x) {
            int y = topLit(d, x, r.y, r.y + r.h);
            while (y + 1 < r.y + r.h && !d.pixel(x, y + 1)) y = topLit(d, x, y + 1, r.y + r.h); // skip the marker
            if (y < best) { best = y; x0 = x; }
            if (y == best) x1 = x;
        }
        const int hump = (x0 + x1) / 2;
        const int expected = static_cast<int>(2.0f + 124.0f * 0.09f + cut * (123.0f - 2.0f * 124.0f * 0.09f) + 0.5f);
        if (std::abs(hump - expected) > 3) std::printf("  cutoff %.2f: hump at %d, knob at %d\n", static_cast<double>(cut), hump, expected);
        ZERO_CHECK(std::abs(hump - expected) <= 3);
        ZERO_CHECK(hump > lastX);
        lastX = hump;
        const int pass = topLit(d, r.x + 1, r.y, r.y + r.h);
        if (cut >= 0.25f) ZERO_CHECK(pass - best >= 6); // a hump, not a rounding error
    }
}

ZERO_TEST(PanelScreens, EveryEnvelopeStageMovesOnlyInItsOwnSlot) {
    Drawing g("chorus_poly");
    const ParamPage& page = g.page(PageGraph::Envelope);
    const gfx::Rect r{2, 10, 124, 36};
    const ParamRole stages[] = {ParamRole::Attack, ParamRole::Decay, ParamRole::Sustain, ParamRole::Release};
    for (ParamRole role : stages) ZERO_CHECK(page.find(role) != nullptr);
    for (ParamRole role : stages) g.at(page, role) = 0.5f;
    auto columns = [&] {
        Ssd1306Display d;
        drawEnvelope(gfx::Canvas(d), r, page, 0, g.v(), ParamRole::None);
        std::array<std::uint64_t, 124> c{};
        for (int x = 0; x < 124; ++x)
            for (int y = 0; y < 64; ++y) c[static_cast<std::size_t>(x)] |= static_cast<std::uint64_t>(d.pixel(x + r.x, y)) << y;
        return c;
    };
    const auto before = columns();
    for (int stage = 0; stage < 4; ++stage) {
        const float was = g.at(page, stages[stage]);
        for (float value : {0.0f, 0.2f, 0.8f, 1.0f}) {
            g.at(page, stages[stage]) = value;
            const auto after = columns();
            int first = 124, last = -1;
            for (int x = 0; x < 124; ++x)
                if (after[static_cast<std::size_t>(x)] != before[static_cast<std::size_t>(x)]) { first = std::min(first, x); last = x; }
            ZERO_CHECK(last >= 0); // every turn is visible
            const int x0 = stage * 123 / 4, x1 = (stage + 1) * 123 / 4;
            if (stage == 2) ZERO_CHECK(first >= 123 / 4 - 1);   // the sustain level also ends the decay and starts the release
            else ZERO_CHECK(first >= x0 - 2 && last <= x1 + 2); // the handles are 5 pixels wide
        }
        g.at(page, stages[stage]) = was;
    }
}

ZERO_TEST(PanelScreens, AlgorithmGraphsShowWhatTheEnginePlays) {
    // Every operator alone at full level: heard if and only if the picture has it on the output line.
    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create("fm6");
    engine->initialize(44100.0, 256);
    const auto& d = engine->parameterDescriptors();
    auto idOf = [&](const std::string& name) {
        for (const auto& p : d) if (p.name == name) return p.id;
        ZERO_CHECK(false);
        return ParameterId{0};
    };
    std::array<ParameterId, 6> level{};
    for (int op = 0; op < 6; ++op) level[static_cast<std::size_t>(op)] = idOf("OP" + std::to_string(op + 1) + " LEVEL");
    const ParameterId algorithm = idOf("ALGORITHM");
    unsigned wrong = 0;
    std::set<std::string> graphs;
    for (int alg = 0; alg < 32; ++alg) {
        FmGraph g;
        ZERO_CHECK(fmGraphFor("fm6", alg, "", g) && g.ops == 6);
        for (int op = 0; op < 6; ++op) {
            engine->reset();
            engine->setParameter(algorithm, static_cast<float>(alg) / 31.0f);
            for (int k = 0; k < 6; ++k) engine->setParameter(level[static_cast<std::size_t>(k)], k == op ? 1.0f : 0.0f);
            std::array<float, 256> l{}, r{};
            engine->noteOn(60, 1.0f);
            float peak = 0.0f;
            for (int b = 0; b < 12; ++b) {
                l.fill(0.0f);
                r.fill(0.0f);
                engine->process(l.data(), r.data(), 256);
                for (float x : l) peak = std::max(peak, std::fabs(x));
            }
            engine->noteOff(60);
            if ((peak > 0.002f) != g.carrier(op)) {
                std::printf("  algorithm %d, operator %d: peak %.4f, drawn as a %s\n", alg + 1, op + 1, static_cast<double>(peak),
                            g.carrier(op) ? "carrier" : "modulator");
                ++wrong;
            }
        }
    }
    ZERO_CHECK(wrong == 0);
    // Layout: carriers at the bottom, modulators above what they feed, no two in one place.
    auto check = [&](const FmGraph& g) {
        const FmLayout l = layoutFmGraph(g);
        ZERO_CHECK(l.rows >= 1 && l.rows <= 4 && l.columns <= 11);
        for (int a = 0; a < g.ops; ++a) {
            const auto i = static_cast<std::size_t>(a);
            ZERO_CHECK((l.row[i] == 0) == g.carrier(a));
            for (int b = 0; b < g.ops; ++b) {
                const auto k = static_cast<std::size_t>(b);
                if ((g.into[i] >> b) & 1u) ZERO_CHECK(l.row[i] > l.row[k]);
                if (a < b && l.row[i] == l.row[k]) ZERO_CHECK(std::abs(l.column[i] - l.column[k]) >= 2);
            }
        }
    };
    for (int alg = 0; alg < 32; ++alg) { FmGraph g; fmGraphFor("fm6", alg, "", g); check(g); }
    const auto four = EngineRegistry::instance().create("fm");
    for (const auto& p : four->parameterDescriptors())
        if (p.name == "TOPOLOGY")
            for (std::size_t i = 0; i < p.options.size(); ++i) {
                FmGraph g;
                ZERO_CHECK(fmGraphFor("fm", static_cast<int>(i), p.options[i], g));
                check(g);
            }
    FmGraph none;
    ZERO_CHECK(!fmGraphFor("sine", 0, "X", none) && !fmGraphFor("fm6", 32, "", none));
}

// ---- scope ------------------------------------------------------------------------

ZERO_TEST(PanelScreens, ScopeHoldsAPeriodicSignalStill) {
    // Whatever phase the block of samples starts at, the picture is the same.
    for (float hz : {55.0f, 110.0f, 440.0f, 1200.0f}) {
        ScopeView v;
        std::array<float, ScopeView::kSamples> s{};
        std::array<std::int8_t, ScopeTrace::kPoints> first{};
        int worst = 0;
        for (int shot = 0; shot < 20; ++shot) {
            for (unsigned i = 0; i < s.size(); ++i) {
                const float phase = hz / 11025.0f * static_cast<float>(i) + 0.173f * static_cast<float>(shot);
                s[i] = 0.3f * waveShapeAt(WaveShape::Triangle, phase, 0.5f);
            }
            const ScopeTrace& t = v.update(ScopeMode::Line, s.data(), s.data(), 60.0f);
            ZERO_CHECK(t.live);
            if (shot == 8) first = t.y; // time base and gain have settled
            if (shot > 8)
                for (int x = 0; x < ScopeTrace::kPoints; ++x)
                    worst = std::max(worst, std::abs(t.y[static_cast<std::size_t>(x)] - first[static_cast<std::size_t>(x)]));
        }
        ZERO_CHECK(worst <= 30); // of +-100: under three pixels of the 18 px high trace, at the steepest point
        // It fills the height and starts on a rising edge.
        ZERO_CHECK(*std::max_element(first.begin(), first.end()) > 80);
        ZERO_CHECK(first[6] > first[0]);
        // Two to three periods across, when the time base reaches that far.
        const float periods = v.span() * hz / 11025.0f;
        ZERO_CHECK(periods > (hz < 60.0f ? 1.5f : 1.8f) && periods < (hz > 1000.0f ? 6.0f : 3.4f));
    }
    ScopeView v;
    std::array<float, ScopeView::kSamples> quiet{};
    ZERO_CHECK(!v.update(ScopeMode::Line, quiet.data(), quiet.data(), 60.0f).live);
    quiet.fill(0.4f); // DC is not a signal either
    ZERO_CHECK(!v.update(ScopeMode::Line, quiet.data(), quiet.data(), 60.0f).live);
}

// ---- layout -----------------------------------------------------------------------

// The voice marks sit at the right end under the engine's name; a long name
// ("Brown Trombone") reaches over them.
ZERO_TEST(PanelScreens, TheEngineNameOnHomeTouchesNothingBelowIt) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
        ZERO_CHECK(m.selectEngine(id));
        m.setTelemetry(scriptedTelemetry(3)); // every voice sounding
        PanelView view;
        Ssd1306Display d;
        view.draw(m, d);
        unsigned name = 0, gap = 0, marks = 0;
        for (int x = 0; x < 128; ++x) {
            for (int y = 10; y < 22; ++y) name += d.pixel(x, y);
            gap += d.pixel(x, 22);
            for (int y = 23; y < 26; ++y) marks += x > 94 && d.pixel(x, y);
        }
        ZERO_CHECK(name > 40);
        ZERO_CHECK(marks > 20);
        if (gap) std::printf("  %s: %u pixels between the name and the marks\n", id.c_str(), gap);
        ZERO_CHECK(gap == 0);
    }
}

ZERO_TEST(PanelScreens, NoTextIsCutOrOverlapsOnAnyScreenOfAnyEngine) {
    EngineRegistry::instance().registerBuiltinEngines();
    unsigned item = 0;
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        if (!zero::test::shardOwns(item++)) continue;
        PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
        ZERO_CHECK(m.selectEngine(id));
        for (unsigned step = 0; step < kScriptedTelemetryCount; ++step) {
            m.setTelemetry(scriptedTelemetry(step));
            for (int i = 0; i < kHomeItemCount; ++i) {
                ZERO_CHECK(layoutIsClean(m, id + " home"));
                m.handleAction(PanelAction::Next);
            }
        }
        m.setTelemetry(scriptedTelemetry(2));
        // Browsers: every entry selected once.
        openMenu(m, HomeItem::Engine);
        for (std::size_t i = 0; i < m.engineIds().size(); ++i, m.handleAction(PanelAction::Next))
            ZERO_CHECK(layoutIsClean(m, id + " engine"));
        m.handleAction(PanelAction::Back);
        openMenu(m, HomeItem::Preset);
        for (std::size_t i = 0; i < m.presetPaths().size(); ++i, m.handleAction(PanelAction::Next))
            ZERO_CHECK(layoutIsClean(m, id + " preset " + std::to_string(i)));
        m.handleAction(PanelAction::Back);
        // SOUND: every page, every parameter, low / middle / high value, resting and editing.
        openMenu(m, HomeItem::Sound);
        for (std::size_t p = 0; p < m.pages().size(); ++p, m.handleAction(PanelAction::Next))
            ZERO_CHECK(layoutIsClean(m, id + " sound page " + m.pages()[p].title));
        for (float v : {0.0f, 0.03f, 0.5f, 0.77f, 1.0f}) {
            for (const auto& d : m.descriptors()) m.engine()->setParameter(d.id, v);
            m.handleAction(PanelAction::Select);
            std::size_t slots = 0;
            for (const ParamPage& p : m.pages()) slots += p.slots.size();
            for (std::size_t i = 0; i < slots; ++i) {
                const std::string where = id + " " + m.pages()[static_cast<std::size_t>(m.soundPage())].title + " / " +
                    m.pages()[static_cast<std::size_t>(m.soundPage())].slots[static_cast<std::size_t>(m.soundSlot())].label;
                ZERO_CHECK(layoutIsClean(m, where));
                m.handleAction(PanelAction::Select);
                ZERO_CHECK(m.editing());
                ZERO_CHECK(layoutIsClean(m, where + " (edit)"));
                m.handleAction(PanelAction::Select);
                m.handleAction(PanelAction::Next);
            }
            m.handleAction(PanelAction::Back);
        }
        m.handleAction(PanelAction::Back);
        openMenu(m, HomeItem::Macros);
        for (unsigned i = 0; i < m.macroCount(); ++i) {
            for (float v : {0.0f, 0.5f, 1.0f}) {
                m.engine()->setParameter(m.macroId(i), v);
                ZERO_CHECK(layoutIsClean(m, id + " macros " + m.macroName(i)));
            }
            m.handleAction(PanelAction::Next);
        }
        m.handleAction(PanelAction::Back);
        openMenu(m, HomeItem::Save);
        ZERO_CHECK(layoutIsClean(m, id + " save"));
        m.handleAction(PanelAction::Back);
    }
}

namespace {
// A sine engine under another name, for names no engine of this build has.
class Renamed final : public SynthEngine {
public:
    explicit Renamed(const char* name) : inner_(EngineRegistry::instance().create("sine")), info_(inner_->info()) {
        info_.id = "renamed";
        info_.name = name;
        inner_->initialize(44100.0, 256);
    }
    bool initialize(double sr, unsigned n) override { return inner_->initialize(sr, n); }
    void reset() override { inner_->reset(); }
    void noteOn(int n, float v, std::uint32_t o) override { inner_->noteOn(n, v, o); }
    void noteOff(int n, std::uint32_t o) override { inner_->noteOff(n, o); }
    void handleEvent(const MidiEvent& e) override { inner_->handleEvent(e); }
    void setParameter(ParameterId id, float v) override { inner_->setParameter(id, v); }
    float getParameter(ParameterId id) const override { return inner_->getParameter(id); }
    const std::vector<ParameterDescriptor>& parameterDescriptors() const override { return inner_->parameterDescriptors(); }
    const EngineInfo& info() const override { return info_; }
    void process(float* l, float* r, unsigned n) override { inner_->process(l, r, n); }
    unsigned activeVoiceCount() const override { return inner_->activeVoiceCount(); }

private:
    std::unique_ptr<SynthEngine> inner_;
    EngineInfo info_;
};
} // namespace

ZERO_TEST(PanelScreens, TheLongestNamesFitAtFullLoad) {
    EngineRegistry::instance().registerBuiltinEngines();
    TempRoot root;
    root.dirs = {root.path + "/renamed"};
    ::mkdir(root.dirs[0].c_str(), 0755);
    unsigned number = 0;
    for (const char* title : {"WWWWWWWWWWWWWWWW", "Quagga Jumpy gjq", "MMMM MMMM MMMM M", "A"}) {
        Preset p;
        p.name = title;
        p.engineId = "renamed";
        p.category = "STRINGS";
        std::string err;
        root.files.push_back(root.path + "/renamed/p" + std::to_string(++number) + ".json");
        ZERO_CHECK(writePresetFile(root.files.back(), p, err));
    }
    PanelTelemetry full = scriptedTelemetry(2);
    full.renderLoadPercent = 100;
    full.voicesActive = full.voicesCap = 16;
    full.generation = 500;
    for (const char* name : {"Brown Trombone", "Complex Oscillator", "WWWWWWWWWWWWWWWWWW", "Wavetable Morphing Workstation", "X"}) {
        for (bool user : {false, true}) {
            Renamed engine(name);
            PanelModel m(EngineRegistry::instance(), user ? ZERO_PRESETS_DIR : root.path);
            m.adoptExternalEngine(&engine);
            if (user) m.setUserPresetRoot(root.path);
            m.setTelemetry(full);
            ZERO_CHECK(m.presets().size() == 4);
            for (unsigned preset = 0; preset < 4; ++preset) {
                ZERO_CHECK(m.loadPreset(preset));
                const std::string where = std::string(name) + " / " + m.currentPresetName() + " / ";
                for (bool edited : {false, true}) {
                    if (edited) {
                        openMenu(m, HomeItem::Macros);
                        m.handleAction(PanelAction::Select);
                        m.handleAction(PanelAction::Next);
                        m.handleAction(PanelAction::Select);
                        m.handleAction(PanelAction::Back);
                        ZERO_CHECK(m.edited());
                    }
                    for (int i = 0; i < kHomeItemCount; ++i, m.handleAction(PanelAction::Next)) ZERO_CHECK(layoutIsClean(m, where + "home"));
                    for (HomeItem item : {HomeItem::Preset, HomeItem::Random, HomeItem::Sound, HomeItem::Macros, HomeItem::Save, HomeItem::Performance}) {
                        if (item == HomeItem::Preset && edited) continue; // entering it would load the preset
                        openMenu(m, item);
                        ZERO_CHECK(layoutIsClean(m, where + homeItemName(static_cast<int>(item))));
                        m.handleAction(PanelAction::Back);
                    }
                    m.setScreenState(ScreenState::Sleep);
                    ZERO_CHECK(layoutIsClean(m, where + "sleep"));
                    m.setScreenState(ScreenState::Awake);
                }
            }
        }
    }
}

ZERO_TEST(PanelScreens, PerformanceSettingsAndAlertsFitTheFrame) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("westcoast");
    openMenu(m, HomeItem::Performance);
    PanelTelemetry extreme = scriptedTelemetry(5);
    extreme.renderLoadPercent = 999;
    extreme.voicesActive = extreme.voicesCap = 16;
    extreme.xruns = extreme.lateBlocks = 9999;
    extreme.clips = 99999;
    extreme.worstBlockMs = 123.4f;
    extreme.peakDbfs = -59.0f;
    extreme.periodFrames = 1024;
    extreme.eventDrops = 123456;
    for (unsigned page = 0; page < 2; ++page) {
        for (unsigned step = 0; step < kScriptedTelemetryCount; ++step) {
            m.setTelemetry(scriptedTelemetry(step));
            ZERO_CHECK(layoutIsClean(m, "performance"));
        }
        extreme.generation += 100;
        m.setTelemetry(extreme);
        ZERO_CHECK(layoutIsClean(m, "performance, extreme numbers"));
        m.handleAction(PanelAction::Next);
    }
    m.handleAction(PanelAction::Back);
    ZERO_CHECK(layoutIsClean(m, "home, extreme numbers"));
    openMenu(m, HomeItem::Settings);
    for (int row = 0; row < kSettingsRowCount; ++row) {
        ZERO_CHECK(layoutIsClean(m, "settings"));
        if (row != static_cast<int>(SettingsRow::Flip) && row != static_cast<int>(SettingsRow::Encoder) &&
            row != static_cast<int>(SettingsRow::Back)) {
            m.handleAction(PanelAction::Select);
            for (int i = 0; i < 8; ++i) { ZERO_CHECK(layoutIsClean(m, "settings edit")); m.handleAction(PanelAction::Next); }
            m.handleAction(PanelAction::Back);
        }
        m.handleAction(PanelAction::Next);
    }
}

// ---- SOUND ------------------------------------------------------------------------

ZERO_TEST(PanelScreens, SoundWalksPagesThenParametersAndEditsLive) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("chorus_poly");
    std::vector<PanelCommand> sent;
    ParamMirror mirror;
    mirror.publishAll(*m.engine());
    m.setParamMirror(&mirror);
    m.setCommandSink([&](const PanelCommand& c) { sent.push_back(c); });
    std::uint64_t now = 1000;
    auto act = [&](PanelAction a) { m.tick(now += 400); m.handleAction(a); };

    openMenu(m, HomeItem::Sound);
    ZERO_CHECK(m.screen() == PanelScreen::Sound && m.soundSlot() < 0);
    act(PanelAction::Next);
    ZERO_CHECK(m.soundPage() == 1);
    act(PanelAction::Prev);
    act(PanelAction::Prev);
    ZERO_CHECK(m.soundPage() == static_cast<int>(m.pages().size()) - 1); // pages wrap
    act(PanelAction::Next);
    act(PanelAction::Select);
    ZERO_CHECK(m.soundPage() == 0 && m.soundSlot() == 0);
    // Turning on past the last parameter enters the next page, and back again.
    for (std::size_t i = 0; i < m.pages()[0].slots.size(); ++i) act(PanelAction::Next);
    ZERO_CHECK(m.soundPage() == 1 && m.soundSlot() == 0);
    act(PanelAction::Prev);
    ZERO_CHECK(m.soundPage() == 0 && m.soundSlot() == static_cast<int>(m.pages()[0].slots.size()) - 1);

    // Go to a continuous parameter of a filter page.
    while (m.pages()[static_cast<std::size_t>(m.soundPage())].slots[static_cast<std::size_t>(m.soundSlot())].role != ParamRole::Cutoff)
        act(PanelAction::Next);
    const unsigned index = m.pages()[static_cast<std::size_t>(m.soundPage())].slots[static_cast<std::size_t>(m.soundSlot())].index;
    const float before = m.paramValue(index);
    act(PanelAction::Select);
    ZERO_CHECK(m.editing() && sent.empty()); // entering changes nothing
    act(PanelAction::Next);
    act(PanelAction::Next);
    ZERO_CHECK(sent.size() == 2); // heard while turning
    ZERO_CHECK(sent[1].type == PanelCommand::Type::SetParam && sent[1].param == m.descriptors()[index].id);
    ZERO_CHECK_NEAR(sent[1].value, before + 2 * kFineStep, 1e-5f); // finer than any CC
    ZERO_CHECK(sent[1].value == m.paramValue(index));
    ZERO_CHECK(m.edited());
    act(PanelAction::Back); // undo
    ZERO_CHECK(!m.editing() && sent.size() == 3 && sent[2].value == before);
    ZERO_CHECK(!m.edited());
    // Keep this time; a fast spin covers ground.
    act(PanelAction::Select);
    for (int i = 0; i < 12; ++i) { m.tick(now += 10); m.handleAction(PanelAction::Prev); }
    ZERO_CHECK(before - m.editValue() > 0.2f || m.editValue() == 0.0f);
    act(PanelAction::Select);
    ZERO_CHECK(!m.editing() && m.edited());
    const float kept = sent.back().value;
    ZERO_CHECK(m.paramValue(index) == kept); // shown although the engine has not got it yet
    // The engine takes the value and the mirror reports it.
    m.engine()->setParameter(m.descriptors()[index].id, kept);
    mirror.publishAll(*m.engine());
    m.pollMirror();
    ZERO_CHECK(m.pollPending());
    ZERO_CHECK_NEAR(m.paramValue(index), kept, 1e-4f);
    act(PanelAction::Back);
    ZERO_CHECK(m.soundSlot() < 0 && m.screen() == PanelScreen::Sound);
    act(PanelAction::Back);
    ZERO_CHECK(m.screen() == PanelScreen::Home);
}

ZERO_TEST(PanelScreens, SoundTextScreensFitSixteenColumns) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
        m.selectEngine(id);
        openMenu(m, HomeItem::Sound);
        for (std::size_t p = 0; p < m.pages().size(); ++p) {
            const auto lines = m.renderLines();
            ZERO_CHECK(lines.size() == 8);
            for (const auto& l : lines) ZERO_CHECK(l.size() == 16);
            ZERO_CHECK(lines[0].find(std::to_string(p + 1) + "/") != std::string::npos);
            m.handleAction(PanelAction::Next);
        }
        m.handleAction(PanelAction::Select);
        ZERO_CHECK(m.renderLines()[1][0] == '>');
        m.handleAction(PanelAction::Select);
        ZERO_CHECK(m.renderLines()[1][0] == '*');
    }
}

// ---- macros and controllers --------------------------------------------------------

ZERO_TEST(PanelScreens, AControllerMovingAMacroShowsForAMomentOnHome) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("analog");
    ParamMirror mirror;
    m.setParamMirror(&mirror);
    m.setCommandSink([](const PanelCommand&) {});
    std::uint64_t now = 1000;
    auto loop = [&](int n) {
        for (int i = 0; i < n; ++i) { mirror.publishAll(*m.engine()); m.tick(now += 20); m.pollMirror(); m.pollPending(); }
    };
    loop(40);
    ZERO_CHECK(m.macroOverlay() == -1);
    m.engine()->setParameter(m.macroId(1), 0.83f); // what the audio thread does with a CC 22
    loop(1);
    ZERO_CHECK(m.macroOverlay() == 1);
    ZERO_CHECK_NEAR(m.macroValue(1), 0.83f, 1e-4f);
    ZERO_CHECK(m.edited()); // the sound is not the preset any more
    ZERO_CHECK(layoutIsClean(m, "macro overlay"));
    loop(80);
    ZERO_CHECK(m.macroOverlay() == -1); // gone after about a second
    // The panel's own edits and preset loads do not announce themselves.
    openMenu(m, HomeItem::Macros);
    m.handleAction(PanelAction::Select);
    m.handleAction(PanelAction::Next);
    m.engine()->setParameter(m.macroId(0), m.editValue());
    loop(3);
    ZERO_CHECK(m.macroOverlay() == -1);
    m.handleAction(PanelAction::Select);
    m.handleAction(PanelAction::Back);
    ZERO_CHECK(m.loadPreset(0));
    std::string err;
    std::ifstream f(m.presetPaths()[0]);
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    ZERO_CHECK(loadPresetIntoEngine(text, *m.engine(), err));
    loop(60);
    ZERO_CHECK(m.macroOverlay() == -1 && !m.edited());
}

ZERO_TEST(PanelScreens, UndoOnTheMacrosScreenRestoresTheEntryValue) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("westcoast");
    openMenu(m, HomeItem::Macros);
    const float entry = m.engine()->getParameter(21);
    m.handleAction(PanelAction::Select);
    for (int i = 0; i < 6; ++i) m.handleAction(PanelAction::Next);
    ZERO_CHECK(m.engine()->getParameter(21) > entry + 0.05f); // heard while turning, before the push
    m.handleAction(PanelAction::Back);
    ZERO_CHECK(m.engine()->getParameter(21) == entry);
}

// ---- presets ----------------------------------------------------------------------

ZERO_TEST(PanelScreens, LeavingThePresetBrowserBringsBackUnsavedEdits) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("westcoast");
    ZERO_CHECK(m.loadPreset(1));
    openMenu(m, HomeItem::Macros);
    m.handleAction(PanelAction::Select);
    for (int i = 0; i < 9; ++i) m.handleAction(PanelAction::Prev);
    m.handleAction(PanelAction::Select);
    m.handleAction(PanelAction::Back);
    ZERO_CHECK(m.edited());
    std::vector<float> mine;
    for (const auto& d : m.descriptors()) mine.push_back(m.engine()->getParameter(d.id));
    const std::string name = m.currentPresetName();
    openMenu(m, HomeItem::Preset);
    m.handleAction(PanelAction::Next);
    m.settlePreview();
    ZERO_CHECK(m.currentPresetName() != name && !m.edited());
    m.handleAction(PanelAction::Back);
    ZERO_CHECK(m.currentPresetName() == name && m.edited());
    for (std::size_t i = 0; i < mine.size(); ++i)
        ZERO_CHECK_NEAR(m.engine()->getParameter(m.descriptors()[i].id), mine[i], 1e-5f);
    // Push on the preset that is loaded: back to the stored sound.
    openMenu(m, HomeItem::Preset);
    m.handleAction(PanelAction::Select);
    ZERO_CHECK(!m.edited() && m.currentPresetName() == name);
    bool changed = false;
    for (std::size_t i = 0; i < mine.size(); ++i)
        changed = changed || std::fabs(m.engine()->getParameter(m.descriptors()[i].id) - mine[i]) > 0.01f;
    ZERO_CHECK(changed);
}

ZERO_TEST(PanelScreens, SaveReplaceAndDeleteAUserPreset) {
    EngineRegistry::instance().registerBuiltinEngines();
    TempRoot root;
    const std::string dir = root.path + "/state/presets"; // does not exist yet
    root.dirs = {dir + "/analog", dir, root.path + "/state"};
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("analog");
    const std::size_t factory = m.presetPaths().size();

    // Without a place to write, saving says so.
    openMenu(m, HomeItem::Save);
    m.handleAction(PanelAction::Select);
    ZERO_CHECK(!m.toast().empty() && m.toastIsError() && m.screen() == PanelScreen::Save);
    m.handleAction(PanelAction::Back);

    m.setUserPresetRoot(dir);
    ZERO_CHECK(m.presetPaths().size() == factory);
    m.engine()->setParameter(m.descriptors()[0].id, 0.5f);
    m.engine()->setParameter(m.descriptors()[5].id, 0.123f);
    std::vector<float> stored;
    for (const auto& d : m.descriptors()) stored.push_back(m.engine()->getParameter(d.id));
    openMenu(m, HomeItem::Save);
    ZERO_CHECK(m.saveRows().size() == 1);              // a factory preset can be neither replaced nor deleted
    ZERO_CHECK(m.saveRowTarget(SaveRow::New) == "USER 01");
    ZERO_CHECK(m.renderLines()[1].find("USER 01") != std::string::npos);
    m.handleAction(PanelAction::Select);
    const std::string file = dir + "/analog/user_01.json";
    root.files.push_back(file);
    ZERO_CHECK(exists(file) && !exists(file + ".tmp"));
    ZERO_CHECK(m.screen() == PanelScreen::Home && m.toast() == "SAVED USER 01");
    ZERO_CHECK(m.currentPresetName() == "USER 01" && m.currentPresetIsUser());
    ZERO_CHECK(m.presetPaths().size() == factory + 1 && m.presetIsUser(static_cast<unsigned>(factory)));
    ZERO_CHECK(!m.presetIsUser(0) && layoutIsClean(m, "home with a user preset"));

    // It is an ordinary preset file, valid for the daemon's --preset too.
    std::ifstream f(file);
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto other = EngineRegistry::instance().create("analog");
    other->initialize(44100.0, 256);
    std::string err;
    ZERO_CHECK(loadPresetIntoEngine(text, *other, err));
    for (std::size_t i = 0; i < stored.size(); ++i)
        ZERO_CHECK_NEAR(other->getParameter(m.descriptors()[i].id), stored[i], 1e-5f);

    // The preset browser starts on it and shows it like the others.
    openMenu(m, HomeItem::Preset);
    ZERO_CHECK(m.cursor() == static_cast<int>(factory));
    ZERO_CHECK(layoutIsClean(m, "user preset in the browser"));
    m.handleAction(PanelAction::Back);

    // Replace: asks first, NO is preselected.
    m.engine()->setParameter(m.descriptors()[5].id, 0.9f);
    openMenu(m, HomeItem::Save);
    ZERO_CHECK(m.saveRows().size() == 3 && m.saveRowTarget(SaveRow::New) == "USER 02");
    m.handleAction(PanelAction::Next);
    m.handleAction(PanelAction::Select);
    ZERO_CHECK(m.saveConfirming() && !m.saveConfirmYes());
    ZERO_CHECK(layoutIsClean(m, "confirm"));
    m.handleAction(PanelAction::Select); // NO
    ZERO_CHECK(!m.saveConfirming() && m.screen() == PanelScreen::Save);
    m.handleAction(PanelAction::Select);
    m.handleAction(PanelAction::Next); // YES
    m.handleAction(PanelAction::Select);
    ZERO_CHECK(m.screen() == PanelScreen::Home && m.presetPaths().size() == factory + 1);
    Preset p;
    std::ifstream f2(file);
    const std::string text2((std::istreambuf_iterator<char>(f2)), std::istreambuf_iterator<char>());
    ZERO_CHECK(presetFromJson(text2, p, err) && p.name == "USER 01");
    ZERO_CHECK_NEAR(p.parameters[m.descriptors()[5].id], m.engine()->getParameter(m.descriptors()[5].id), 1e-5f);

    // Falling asleep with the question open cancels it.
    openMenu(m, HomeItem::Save);
    m.handleAction(PanelAction::Prev); // DELETE, the last row
    m.handleAction(PanelAction::Select);
    m.handleAction(PanelAction::Next);
    ZERO_CHECK(m.saveConfirming() && m.saveConfirmYes());
    m.setScreenState(ScreenState::Sleep);
    ZERO_CHECK(!m.saveConfirming());
    m.setScreenState(ScreenState::Awake);
    // Delete, confirmed.
    m.handleAction(PanelAction::Select);
    m.handleAction(PanelAction::Next);
    m.handleAction(PanelAction::Select);
    ZERO_CHECK(!exists(file) && m.presetPaths().size() == factory);
    ZERO_CHECK(m.screen() == PanelScreen::Home && !m.currentPresetIsUser());
}

ZERO_TEST(PanelScreens, UserPresetFilesNeverTouchAnythingElse) {
    TempRoot root;
    std::string err;
    ZERO_CHECK(!deleteUserPreset(root.path, std::string(ZERO_PRESETS_DIR) + "/analog/warm_stab.json", err));
    ZERO_CHECK(!deleteUserPreset(root.path, root.path + "/../x.json", err));
    ZERO_CHECK(!deleteUserPreset("", "/x.json", err));
    ZERO_CHECK(exists(std::string(ZERO_PRESETS_DIR) + "/analog/warm_stab.json"));
    // A directory that cannot be created is an error, not a crash.
    Preset p;
    p.name = "USER 01";
    p.engineId = "analog";
    ZERO_CHECK(!writePresetFile("/proc/zero-os/user_01.json", p, err) && !err.empty());
    // Numbers are reused from the lowest gap.
    root.dirs = {root.path + "/analog"};
    UserPresetFile next;
    for (int i = 1; i <= 3; ++i) {
        ZERO_CHECK(nextUserPreset(root.path, "analog", next));
        ZERO_CHECK(writePresetFile(next.path, p, err));
        root.files.push_back(next.path);
    }
    ZERO_CHECK(next.name == "USER 03");
    ZERO_CHECK(deleteUserPreset(root.path, root.path + "/analog/user_02.json", err));
    ZERO_CHECK(nextUserPreset(root.path, "analog", next) && next.name == "USER 02");
}

ZERO_TEST(PanelScreens, ASavedSoundLoadsBackIdenticallyOnEveryEngine) {
    // Also where macros alias other parameters: what is saved is what plays.
    EngineRegistry::instance().registerBuiltinEngines();
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        TempRoot root;
        root.dirs = {root.path + "/" + id};
        root.files = {root.path + "/" + id + "/user_01.json"};
        PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
        ZERO_CHECK(m.selectEngine(id));
        m.setUserPresetRoot(root.path);
        if (m.presetPaths().size() > 2) m.loadPreset(2);
        openMenu(m, HomeItem::Macros);
        m.handleAction(PanelAction::Select);
        for (int i = 0; i < 7; ++i) m.handleAction(PanelAction::Next);
        m.handleAction(PanelAction::Select);
        m.handleAction(PanelAction::Back);
        std::vector<float> want;
        for (const auto& d : m.descriptors()) want.push_back(m.engine()->getParameter(d.id));
        openMenu(m, HomeItem::Save);
        m.handleAction(PanelAction::Select);
        ZERO_CHECK(m.currentPresetIsUser());
        const unsigned saved = static_cast<unsigned>(m.presetPaths().size()) - 1;
        for (const auto& d : m.descriptors()) m.engine()->setParameter(d.id, 0.31f);
        ZERO_CHECK(m.loadPreset(saved));
        bool same = true;
        for (std::size_t i = 0; i < want.size(); ++i)
            same = same && std::fabs(m.engine()->getParameter(m.descriptors()[i].id) - want[i]) < 1e-4f;
        if (!same) std::printf("  %s does not come back as saved\n", id.c_str());
        ZERO_CHECK(same);
    }
}

ZERO_TEST(PanelScreens, BrokenPresetFilesAreLeftOutOfTheList) {
    EngineRegistry::instance().registerBuiltinEngines();
    TempRoot root;
    root.dirs = {root.path + "/analog"};
    ZERO_CHECK(::mkdir((root.path + "/analog").c_str(), 0755) == 0);
    auto put = [&](const char* name, const std::string& text) {
        const std::string path = root.path + "/analog/" + name;
        std::ofstream(path) << text;
        root.files.push_back(path);
    };
    put("a_broken.json", "{ \"name\": ");
    put("b_other.json", "{\"version\":1,\"name\":\"Other\",\"engine\":\"fm\",\"parameters\":{}}");
    Preset p;
    p.name = "Good";
    p.engineId = "analog";
    put("c_good.json", presetToJson(p));
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("analog");
    const std::size_t factory = m.presetPaths().size();
    m.setUserPresetRoot(root.path);
    ZERO_CHECK(m.presetPaths().size() == factory + 1);
    ZERO_CHECK(m.presetTitle(static_cast<unsigned>(factory)) == "Good");
}

ZERO_TEST(PanelScreens, SavingWaitsUntilTheLiveValuesAreKnown) {
    // Right after an engine switch the mirror has not completed a pass yet:
    // rather refuse than store defaults under the name of what plays.
    EngineRegistry::instance().registerBuiltinEngines();
    TempRoot root;
    root.dirs = {root.path + "/analog"};
    root.files = {root.path + "/analog/user_01.json"};
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    m.selectEngine("analog");
    m.setUserPresetRoot(root.path);
    ParamMirror mirror;
    m.setParamMirror(&mirror);
    openMenu(m, HomeItem::Save);
    m.handleAction(PanelAction::Select);
    ZERO_CHECK(m.toast() == "NOT READY" && m.toastIsError() && !exists(root.files[0]));
    mirror.publishAll(*m.engine());
    m.pollMirror();
    m.handleAction(PanelAction::Select);
    ZERO_CHECK(exists(root.files[0]));
}

// ---- alerts -----------------------------------------------------------------------

ZERO_TEST(PanelScreens, HomeMentionsXrunsOnlyWhileTheyAreNews) {
    EngineRegistry::instance().registerBuiltinEngines();
    PanelModel m(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    std::uint64_t now = 1000;
    m.tick(now);
    PanelTelemetry t = scriptedTelemetry(2);
    m.setTelemetry(t);
    ZERO_CHECK(!m.xrunAlert());
    t.generation = 50;
    t.xruns = 3;
    m.setTelemetry(t);
    ZERO_CHECK(m.xrunAlert());
    m.tick(now += PanelModel::kAlertMs - 10);
    t.generation = 51; // same count: old news
    m.setTelemetry(t);
    ZERO_CHECK(m.xrunAlert());
    m.tick(now += 20);
    ZERO_CHECK(!m.xrunAlert());
    t.generation = 52;
    t.xruns = 0; // counters reset
    m.setTelemetry(t);
    t.generation = 53;
    t.xruns = 1;
    m.setTelemetry(t);
    ZERO_CHECK(m.xrunAlert());
}
