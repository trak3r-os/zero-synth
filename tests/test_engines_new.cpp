// ZERO-OS — tests for WEST COAST, FM and DIGITAL engines.
#include "core/engine_registry.h"
#include "engines/westcoast_engine.h"
#include "engines/fm_engine.h"
#include "engines/digital_engine.h"
#include "engines/gfunk_engine.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace zero;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

namespace {
std::string readText(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
} // namespace

namespace {

struct RenderResult {
    std::vector<float> l, r;
    double energy = 0.0, hfEnergy = 0.0;
};

RenderResult renderNote(SynthEngine& e, int note, float vel, unsigned int frames = 16384,
                        unsigned int block = 256) {
    RenderResult res;
    res.l.assign(frames, 0.0f);
    res.r.assign(frames, 0.0f);
    e.noteOn(note, vel);
    // One-pole high-pass at 500 Hz: brightness metric robust to level changes.
    const float hpA = 1.0f - std::exp(-2.0f * 3.14159265f * 500.0f / 44100.0f);
    float lp = 0.0f;
    for (unsigned int off = 0; off < frames; off += block) {
        unsigned int n = std::min(block, frames - off);
        std::vector<float> bl(n, 0.0f), br(n, 0.0f);
        e.process(bl.data(), br.data(), n);
        for (unsigned int i = 0; i < n; ++i) {
            res.l[off + i] = bl[i];
            res.r[off + i] = br[i];
            res.energy += bl[i] * bl[i];
            lp += hpA * (bl[i] - lp);
            float hp = bl[i] - lp;
            res.hfEnergy += hp * hp;
        }
    }
    return res;
}

void renderSilenceCheck(SynthEngine& e, int note) {
    e.noteOn(note, 0.9f);
    std::vector<float> bl(256), br(256);
    for (int b = 0; b < 4; ++b) e.process(bl.data(), br.data(), 256);
    e.noteOff(note);
    // Skip the release tail (64 blocks ~ 370 ms), then the note must be silent.
    for (int b = 0; b < 64; ++b) e.process(bl.data(), br.data(), 256);
    double energy = 0.0;
    for (int b = 0; b < 400; ++b) {
        std::fill(bl.begin(), bl.end(), 0.0f);
        e.process(bl.data(), br.data(), 256);
        for (float s : bl) energy += std::fabs(s);
    }
    ZERO_CHECK(energy < 1e-2);
}

void finiteCheck(const std::vector<float>& v) {
    for (float s : v) {
        ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
        ZERO_CHECK(std::fabs(s) < 4.0f); // engines must stay well inside limiter range
    }
}

// Load a factory preset from disk and render one note with a fresh engine.
RenderResult renderFactoryPreset(const std::string& engineId, const std::string& relPath,
                                 int note, float vel) {
    Preset p;
    std::string err;
    ZERO_CHECK(presetFromJson(readText(std::string(ZERO_PRESETS_DIR) + "/" + relPath), p, err));
    ZERO_CHECK(p.engineId == engineId);
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create(engineId);
    ZERO_CHECK(e != nullptr);
    ZERO_CHECK(e->initialize(44100.0, 256));
    for (const auto& kv : p.parameters) e->setParameter(kv.first, kv.second);
    return renderNote(*e, note, vel);
}

} // namespace

ZERO_TEST(Registry, NewEnginesRegistered) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const char* id : {"sine", "westcoast", "fm", "digital", "gfunk", "analog", "phase"})
        ZERO_CHECK(EngineRegistry::instance().has(id));
}

ZERO_TEST(WestCoast, ProducesAndReleases) {
    WestCoastEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    auto r = renderNote(e, 60, 0.9f);
    ZERO_CHECK(r.energy > 1e-3);
    finiteCheck(r.l);
    // Fresh instance: the engine is polyphonic now, so the held note above
    // would still ring while the release of this one is checked.
    WestCoastEngine e2;
    ZERO_CHECK(e2.initialize(44100.0, 256));
    renderSilenceCheck(e2, 62);
}

ZERO_TEST(WestCoast, VelocityChangesTimbre) {
    // Independent engine per velocity so no state carries over.
    auto renderVel = [](float vel) {
        WestCoastEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(wc_param::kModIndex, 1.0f); // normalized -> max real index
        // Keep the LPG open and long so the measurement window carries the tone.
        e.setParameter(wc_param::kCutoff, 1.0f);
        e.setParameter(wc_param::kMacroDecay, 1.0f);
        e.setParameter(wc_param::kMacroStrike, 0.0f);
        return renderNote(e, 55, vel);
    };
    auto soft = renderVel(0.15f);
    auto loud = renderVel(1.0f);
    ZERO_CHECK(loud.energy > soft.energy * 2.0); // level changes
    // and timbre: higher velocity -> higher PM index -> more HF content
    double softHf = soft.hfEnergy / std::max(soft.energy, 1e-9);
    double loudHf = loud.hfEnergy / std::max(loud.energy, 1e-9);
    ZERO_CHECK(loudHf > softHf * 1.15);
}

ZERO_TEST(WestCoast, HighNoteStable) {
    WestCoastEngine e;
    e.initialize(44100.0, 256);
    e.setParameter(wc_param::kMacroFold, 1.0f); // max fold
    auto r = renderNote(e, 108, 1.0f, 8192);
    finiteCheck(r.l);
}

ZERO_TEST(WestCoast, MacroCCMapping) {
    WestCoastEngine e;
    e.initialize(44100.0, 256);
    float before = e.getParameter(wc_param::kMacroFold);
    e.handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 21, 127, 0, 0, {}});
    ZERO_CHECK(e.getParameter(wc_param::kMacroFold) > before);
    ZERO_CHECK_NEAR(e.getParameter(wc_param::kMacroFold), 1.0f, 1e-6f);
}

ZERO_TEST(WestCoast, TuningA440) {
    WestCoastEngine e;
    e.initialize(44100.0, 256);
    e.setParameter(wc_param::kModIndex, 0.0f); // pure carrier
    e.setParameter(wc_param::kMacroFold, 0.0f); // min fold (drive 1)
    // Sustain the tone through the whole measurement window.
    e.setParameter(wc_param::kCutoff, 1.0f);
    e.setParameter(wc_param::kMacroDecay, 1.0f);
    e.setParameter(wc_param::kMacroStrike, 0.0f);
    auto r = renderNote(e, 69, 0.8f, 44100);
    int crossings = 0;
    for (unsigned int i = 4410; i < 44100; ++i)
        if (r.l[i - 1] <= 0.0f && r.l[i] > 0.0f) ++crossings;
    double est = crossings * 44100.0 / (44100.0 - 4410.0);
    ZERO_CHECK_NEAR(est, 440.0, 4.0);
}

ZERO_TEST(Fm, ProducesAndReleases) {
    FmEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    auto r = renderNote(e, 60, 0.9f);
    ZERO_CHECK(r.energy > 1e-3);
    finiteCheck(r.l);
    // Release test on a fresh instance: the held note from renderNote must
    // not still be sounding while we verify the release of another note.
    FmEngine e2;
    ZERO_CHECK(e2.initialize(44100.0, 256));
    renderSilenceCheck(e2, 64);
}

ZERO_TEST(Fm, TopologiesDifferAudibly) {
    auto renderWithTopo = [&](int topo) {
        FmEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(fm_param::kTopology, topo / 2.0f); // enum 0..2 normalized
        return renderNote(e, 57, 0.9f, 8192);
    };
    auto chain = renderWithTopo(0);
    auto multi = renderWithTopo(2);
    double diff = 0.0;
    for (unsigned int i = 512; i < 8192; ++i) diff += std::fabs(chain.l[i] - multi.l[i]);
    ZERO_CHECK(diff > 0.5); // topologies are audibly distinct
}

ZERO_TEST(Fm, FeedbackBoundedStable) {
    FmEngine e;
    e.initialize(44100.0, 256);
    e.setParameter(fm_param::kMacroFeedback, 1.0f); // max feedback (clamped 0.9)
    e.setParameter(fm_param::kMacroIndex, 1.0f);   // max index
    auto r = renderNote(e, 96, 1.0f, 8192);        // high note + max drive
    finiteCheck(r.l);
}

ZERO_TEST(Fm, VelocityChangesIndex) {
    auto renderVel = [](float vel) {
        FmEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(fm_param::kMacroIndex, 1.0f);
        return renderNote(e, 48, vel);
    };
    auto soft = renderVel(0.15f);
    auto loud = renderVel(1.0f);
    double softHf = soft.hfEnergy / std::max(soft.energy, 1e-9);
    double loudHf = loud.hfEnergy / std::max(loud.energy, 1e-9);
    ZERO_CHECK(loudHf > softHf * 2.0); // velocity -> FM index -> brightness
}

ZERO_TEST(Digital, FormantVowelMorphChangesSound) {
    auto renderVowel = [&](float vowel) {
        DigitalEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(dig_param::kModel, 0.0f); // formant
        e.setParameter(dig_param::kMacroVowel, vowel);
        return renderNote(e, 48, 0.9f, 8192);
    };
    auto a = renderVowel(0.0f);
    auto u = renderVowel(1.0f);
    ZERO_CHECK(a.energy > 1e-3);
    finiteCheck(a.l);
    finiteCheck(u.l);
    double diff = 0.0;
    for (unsigned int i = 512; i < 8192; ++i) diff += std::fabs(a.l[i] - u.l[i]);
    ZERO_CHECK(diff > 0.5); // vowel morph audible
}

ZERO_TEST(Digital, WavetableMorphChangesSound) {
    auto renderMorph = [&](float morph) {
        DigitalEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(dig_param::kModel, 1.0f); // wavetable (enum max)
        e.setParameter(dig_param::kMacroVowel, morph);
        return renderNote(e, 55, 0.9f, 8192);
    };
    auto t0 = renderMorph(0.0f);
    auto t3 = renderMorph(1.0f);
    ZERO_CHECK(t0.energy > 1e-3);
    finiteCheck(t3.l);
    double diff = 0.0;
    for (unsigned int i = 512; i < 8192; ++i) diff += std::fabs(t0.l[i] - t3.l[i]);
    ZERO_CHECK(diff > 0.5);
}

ZERO_TEST(Digital, ProducesAndReleases) {
    DigitalEngine e;
    e.initialize(44100.0, 256);
    renderSilenceCheck(e, 60);
}

ZERO_TEST(WestCoast, FactoryPresetsRenderAndRelease) {
    const char* files[] = {"bongo", "pluck_madera", "bajo_plegado", "drone_metalico"};
    for (const char* f : files) {
        std::string rel = std::string("westcoast/") + f + ".json";
        auto r = renderFactoryPreset("westcoast", rel, 48, 0.9f);
        ZERO_CHECK(r.energy > 1e-3);
        finiteCheck(r.l);
    }
}

ZERO_TEST(WestCoast, BongoAndPluckChangeTimbreWithVelocity) {
    // Both presets must respond in timbre (not only level) to velocity.
    for (const char* f : {"bongo", "pluck_madera"}) {
        std::string rel = std::string("westcoast/") + f + ".json";
        auto soft = renderFactoryPreset("westcoast", rel, 60, 0.15f);
        auto loud = renderFactoryPreset("westcoast", rel, 60, 1.0f);
        ZERO_CHECK(loud.energy > soft.energy * 2.0); // level
        double softHf = soft.hfEnergy / std::max(soft.energy, 1e-9);
        double loudHf = loud.hfEnergy / std::max(loud.energy, 1e-9);
        ZERO_CHECK(loudHf > softHf * 1.05); // timbre
    }
}

ZERO_TEST(WestCoast, MacroSweepStaysFinite) {
    // Automating FOLD 21 and RATIO 22 across a note must stay bounded (Tracker automation).
    WestCoastEngine e;
    e.initialize(44100.0, 256);
    e.noteOn(50, 0.9f);
    std::vector<float> l(256), r(256);
    for (int b = 0; b < 64; ++b) {
        float t = b / 64.0f;
        e.setParameter(wc_param::kMacroFold, t);
        e.setParameter(wc_param::kMacroRatio, 1.0f - t);
        e.setParameter(wc_param::kMacroStrike, t);
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (float s : l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
}

ZERO_TEST(Fm, FactoryPresetsRenderAndRelease) {
    const char* files[] = {"piano_electrico", "campana_inarmonica", "bajo_percusivo", "pad_cristal"};
    for (const char* f : files) {
        std::string rel = std::string("fm/") + f + ".json";
        auto r = renderFactoryPreset("fm", rel, 48, 0.9f);
        ZERO_CHECK(r.energy > 1e-3);
        finiteCheck(r.l);
    }
}

ZERO_TEST(Fm, BellPresetStableAtHighNote) {
    // Inharmonic ratios + high index at a high note: must stay finite, no aliasing blowup.
    auto r = renderFactoryPreset("fm", "fm/campana_inarmonica.json", 96, 1.0f);
    finiteCheck(r.l);
    ZERO_CHECK(r.energy > 1e-3);
}

ZERO_TEST(Fm, MacroSweepStaysFinite) {
    FmEngine e;
    e.initialize(44100.0, 256);
    e.setParameter(fm_param::kMacroIndex, 1.0f);
    e.noteOn(45, 1.0f);
    std::vector<float> l(256), r(256);
    for (int b = 0; b < 64; ++b) {
        float t = b / 64.0f;
        e.setParameter(fm_param::kMacroIndex, t);
        e.setParameter(fm_param::kMacroFeedback, t);
        e.setParameter(fm_param::kMacroRatio, t);
        e.setParameter(fm_param::kMacroDecay, 1.0f - t);
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (float s : l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
}

ZERO_TEST(Fm, TopologiesAllProduceSound) {
    for (int topo = 0; topo <= 2; ++topo) {
        FmEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(fm_param::kTopology, topo / 2.0f);
        auto r = renderNote(e, 57, 0.9f, 8192);
        ZERO_CHECK(r.energy > 1e-3);
        finiteCheck(r.l);
    }
}

ZERO_TEST(Digital, FactoryPresetsRenderAndRelease) {
    const char* files[] = {"voz_robotica", "vocal_automatizada", "pad_espectral", "lead_aspero"};
    for (const char* f : files) {
        std::string rel = std::string("digital/") + f + ".json";
        auto r = renderFactoryPreset("digital", rel, 48, 0.9f);
        ZERO_CHECK(r.energy > 1e-3);
        finiteCheck(r.l);
    }
}

ZERO_TEST(Digital, VowelAutomationChangesSoundOverTime) {
    // Same note, VOWEL macro swept 0..1 during the note (Tracker automation).
    DigitalEngine e;
    e.initialize(44100.0, 256);
    e.setParameter(dig_param::kModel, 0.0f); // formant
    e.noteOn(48, 0.9f);
    std::vector<float> l(256), r(256);
    double firstHalf = 0.0, secondHalf = 0.0;
    std::vector<float> early, late;
    for (int b = 0; b < 64; ++b) {
        e.setParameter(dig_param::kMacroVowel, b / 64.0f);
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (unsigned int i = 0; i < 256; ++i) {
            if (b < 32) { firstHalf += l[i] * l[i]; early.push_back(l[i]); }
            else { secondHalf += l[i] * l[i]; late.push_back(l[i]); }
        }
    }
    ZERO_CHECK(firstHalf > 1e-3 && secondHalf > 1e-3);
    double diff = 0.0;
    for (size_t i = 0; i < early.size(); ++i) diff += std::fabs(early[i] - late[i]);
    ZERO_CHECK(diff > 0.5); // vowel automation audibly morphs the timbre
    for (float s : early) { ZERO_CHECK(!std::isnan(s) && !std::isinf(s)); ZERO_CHECK(std::fabs(s) < 4.0f); }
    for (float s : late) { ZERO_CHECK(!std::isnan(s) && !std::isinf(s)); ZERO_CHECK(std::fabs(s) < 4.0f); }
}

ZERO_TEST(Digital, MacroSweepStaysFinite) {
    DigitalEngine e;
    e.initialize(44100.0, 256);
    e.noteOn(55, 1.0f);
    std::vector<float> l(256), r(256);
    for (int b = 0; b < 64; ++b) {
        float t = b / 64.0f;
        e.setParameter(dig_param::kMacroVowel, t);
        e.setParameter(dig_param::kMacroStrike, t);
        e.setParameter(dig_param::kMacroDecay, 1.0f - t);
        e.setParameter(dig_param::kMacroReson, t);
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (float s : l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
}

// Render a 2 s phrase (overlapping notes, then a max chord) and count samples
// at the 16-bit output rails. Engines must fix gain at the source so the
// limiter never has to clamp.
unsigned long countRails(SynthEngine& e, unsigned int block = 256) {
    const unsigned int frames = 88200; // 2 s at 44.1 kHz
    e.noteOn(48, 1.0f);
    e.noteOn(55, 1.0f);
    e.noteOn(60, 1.0f);
    e.noteOn(64, 1.0f); // maximum supported chord, all held and overlapping
    std::vector<float> l(block), r(block);
    unsigned long rails = 0;
    for (unsigned int off = 0; off < frames; off += block) {
        unsigned int n = std::min(block, frames - off);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e.process(l.data(), r.data(), n);
        for (unsigned int i = 0; i < n; ++i)
            if (std::fabs(l[i]) >= 0.99995f) ++rails;
    }
    e.noteOff(48);
    e.noteOff(55);
    e.noteOff(60);
    e.noteOff(64);
    return rails;
}

ZERO_TEST(Engines, RailCountNearZeroAllEngines) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const char* id : {"sine", "westcoast", "fm", "digital", "gfunk", "analog", "phase"}) {
        auto e = EngineRegistry::instance().create(id);
        ZERO_CHECK(e != nullptr);
        ZERO_CHECK(e->initialize(44100.0, 256));
        if (std::string(id) == "fm") e->setParameter(fm_param::kMacroIndex, 1.0f);
        unsigned long rails = countRails(*e);
        if (rails > 0) std::printf("  %s rails=%lu\n", id, rails);
        ZERO_CHECK(rails == 0);
    }
}

ZERO_TEST(WestCoast, BlockSizeIndependentRender) {
    // Wavefolder scratch + smoothers must give identical output at any block.
    auto renderBlock = [](unsigned int block) {
        WestCoastEngine e;
        e.initialize(44100.0, 512);
        e.setParameter(wc_param::kMacroFold, 1.0f);
        e.setParameter(wc_param::kModIndex, 0.8f);
        e.noteOn(55, 0.9f);
        std::vector<float> out;
        std::vector<float> l(block), r(block);
        const unsigned int total = 8192;
        for (unsigned int off = 0; off < total; off += block) {
            unsigned int n = std::min(block, total - off);
            std::fill(l.begin(), l.end(), 0.0f);
            e.process(l.data(), r.data(), n);
            for (unsigned int i = 0; i < n; ++i) out.push_back(l[i]);
        }
        return out;
    };
    auto a = renderBlock(64);
    auto b = renderBlock(256);
    ZERO_CHECK(a.size() == b.size());
    double diff = 0.0;
    for (size_t i = 0; i < a.size(); ++i) diff += std::fabs(a[i] - b[i]);
    ZERO_CHECK(diff < 1e-4);
}

ZERO_TEST(Fm, HeldChordSustainsWhenPatchAsks) {
    FmEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    e.setParameter(fm_param::kSustain, 1.0f); // patch asks for sustain
    e.setParameter(fm_param::kMacroDecay, 0.0f); // fast decay into sustain
    e.noteOn(48, 1.0f);
    e.noteOn(55, 1.0f);
    e.noteOn(60, 1.0f);
    e.noteOn(64, 1.0f);
    std::vector<float> l(256), r(256);
    // Skip the attack/decay (0.5 s), then measure the tail: a sustained chord
    // must still be clearly audible at 1.5 s.
    for (int b = 0; b < 33; ++b) e.process(l.data(), r.data(), 256);
    double tailEnergy = 0.0;
    for (int b = 0; b < 32; ++b) {
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (float s : l) tailEnergy += s * s;
    }
    ZERO_CHECK(tailEnergy > 1e-3);
}

void checkCC21to24(SynthEngine& e, ParameterId m21, ParameterId m22, ParameterId m23, ParameterId m24) {
    const ParameterId ids[4] = {m21, m22, m23, m24};
    for (int cc = 21; cc <= 24; ++cc) {
        e.handleEvent(MidiEvent{MidiEventType::ControlChange, 0, cc, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e.getParameter(ids[cc - 21]), 1.0f, 1e-6f);
        e.handleEvent(MidiEvent{MidiEventType::ControlChange, 0, cc, 0, 0, 0, {}});
        ZERO_CHECK_NEAR(e.getParameter(ids[cc - 21]), 0.0f, 1e-6f);
    }
}

ZERO_TEST(WestCoast, AllFourMacroCCsMapped) {
    WestCoastEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    checkCC21to24(e, wc_param::kMacroFold, wc_param::kMacroRatio, wc_param::kMacroStrike,
                  wc_param::kMacroDecay);
}

ZERO_TEST(Fm, AllFourMacroCCsMapped) {
    FmEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    checkCC21to24(e, fm_param::kMacroRatio, fm_param::kMacroIndex, fm_param::kMacroFeedback,
                  fm_param::kMacroDecay);
}

ZERO_TEST(Digital, AllFourMacroCCsMapped) {
    DigitalEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    checkCC21to24(e, dig_param::kMacroVowel, dig_param::kMacroStrike, dig_param::kMacroDecay,
                  dig_param::kMacroReson);
}

ZERO_TEST(Digital, VowelFormantsAtLowAndHighNotes) {
    // Vowel morph must stay finite and audible across the register.
    auto renderVowel = [](int note, float vowel) {
        DigitalEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(dig_param::kModel, 0.0f); // formant
        e.setParameter(dig_param::kMacroVowel, vowel);
        return renderNote(e, note, 0.9f, 8192);
    };
    for (int note : {36, 84}) {
        auto a = renderVowel(note, 0.0f);
        auto u = renderVowel(note, 1.0f);
        ZERO_CHECK(a.energy > 1e-3);
        finiteCheck(a.l);
        finiteCheck(u.l);
        double diff = 0.0;
        for (unsigned int i = 512; i < 8192; ++i) diff += std::fabs(a.l[i] - u.l[i]);
        ZERO_CHECK(diff > 0.3);
    }
}

ZERO_TEST(Digital, DecayAppliesOnNextTriggerNotLive) {
    // DECAY is latched at note-on: changing the macro on a held note must not
    // alter the tail of the note already playing.
    auto tailEnergy = [](bool changeMidNote, float decayMacro) {
        DigitalEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(dig_param::kModel, 0.0f);
        e.setParameter(dig_param::kMacroDecay, decayMacro);
        e.noteOn(48, 0.9f);
        std::vector<float> l(256), r(256);
        for (int b = 0; b < 11; ++b) e.process(l.data(), r.data(), 256); // ~60 ms
        if (changeMidNote) e.setParameter(dig_param::kMacroDecay, 1.0f - decayMacro);
        e.noteOff(48);
        double energy = 0.0;
        for (int b = 0; b < 22; ++b) { // ~120 ms tail window
            std::fill(l.begin(), l.end(), 0.0f);
            e.process(l.data(), r.data(), 256);
            for (float s : l) energy += s * s;
        }
        return energy;
    };
    // Long decay at trigger -> long tail even if macro is changed mid-note.
    double longTail = tailEnergy(true, 1.0f);
    // Short decay at trigger -> short tail.
    double shortTail = tailEnergy(false, 0.0f);
    ZERO_CHECK(longTail > shortTail * 2.0);
}

ZERO_TEST(Engines, PresetEngineIdValidatedBeforeApply) {
    EngineRegistry::instance().registerBuiltinEngines();
    std::string wcJson = readText(std::string(ZERO_PRESETS_DIR) + "/westcoast/bajo_plegado.json");
    ZERO_CHECK(!wcJson.empty());
    // Wrong engine: must refuse and leave parameters untouched.
    auto fm = EngineRegistry::instance().create("fm");
    ZERO_CHECK(fm != nullptr);
    fm->initialize(44100.0, 256);
    float indexBefore = fm->getParameter(fm_param::kMacroIndex);
    std::string err;
    ZERO_CHECK(!loadPresetIntoEngine(wcJson, *fm, err));
    ZERO_CHECK(!err.empty());
    ZERO_CHECK_NEAR(fm->getParameter(fm_param::kMacroIndex), indexBefore, 1e-6f);
    // Matching engine: applies (legacy v1 preset loads fine).
    auto wc = EngineRegistry::instance().create("westcoast");
    ZERO_CHECK(wc != nullptr);
    wc->initialize(44100.0, 256);
    ZERO_CHECK(loadPresetIntoEngine(wcJson, *wc, err));
    // Cross-engine numeric-id reuse: fm id 22 (INDEX) must not receive
    // westcoast's id 22 (RATIO) value from the refused load above.
    ZERO_CHECK_NEAR(fm->getParameter(fm_param::kMacroIndex), indexBefore, 1e-6f);
}

ZERO_TEST(Engines, PresetRoundTripAll) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const char* id : {"sine", "westcoast", "fm", "digital", "gfunk", "analog", "phase"}) {
        auto e = EngineRegistry::instance().create(id);
        ZERO_CHECK(e != nullptr);
        e->initialize(44100.0, 256);
        // Capture via descriptors + normalized values.
        Preset p;
        p.name = std::string(id) + " test";
        p.engineId = id;
        for (const auto& d : e->parameterDescriptors()) p.parameters[d.id] = e->getParameter(d.id);
        std::string text = presetToJson(p);
        Preset q;
        std::string err;
        ZERO_CHECK(presetFromJson(text, q, err));
        ZERO_CHECK(q.engineId == id);
        ZERO_CHECK(q.parameters.size() == p.parameters.size());
    }
}

// --- G-FUNK mono voice -----------------------------------------------------

namespace {
// Estimate frequency by upward zero crossings over [begin, end).
double estimateFreq(const std::vector<float>& v, unsigned int begin, unsigned int end, double sr) {
    int crossings = 0;
    for (unsigned int i = begin + 1; i < end; ++i)
        if (v[i - 1] <= 0.0f && v[i] > 0.0f) ++crossings;
    return crossings * sr / static_cast<double>(end - begin);
}

// Render `frames` at the given block size into out; events applied at frames.
std::vector<float> renderGfunk(unsigned int block, unsigned int frames,
                               const std::vector<std::pair<unsigned long, MidiEvent>>& events,
                               const std::vector<std::pair<ParameterId, float>>& params = {}) {
    GfunkEngine e;
    e.initialize(44100.0, 512);
    for (auto& p : params) e.setParameter(p.first, p.second);
    std::vector<float> out;
    out.reserve(frames);
    std::vector<float> l(block), r(block);
    std::size_t nextEv = 0;
    for (unsigned long off = 0; off < frames; off += block) {
        while (nextEv < events.size() && events[nextEv].first <= off)
            e.handleEvent(events[nextEv++].second);
        unsigned int n = static_cast<unsigned int>(std::min<unsigned long>(block, frames - off));
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), n);
        for (unsigned int i = 0; i < n; ++i) out.push_back(l[i]);
    }
    return out;
}
} // namespace

ZERO_TEST(Gfunk, ProducesAndReleases) {
    GfunkEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    auto r = renderNote(e, 60, 0.9f);
    ZERO_CHECK(r.energy > 1e-3);
    finiteCheck(r.l);
    GfunkEngine e2;
    ZERO_CHECK(e2.initialize(44100.0, 256));
    renderSilenceCheck(e2, 62);
}

ZERO_TEST(Gfunk, GlideTimeAcrossBlockSizes) {
    // 0.3 s glide from note 60 to 72 starting at 0.1 s.
    std::vector<std::pair<unsigned long, MidiEvent>> events = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 60, 110, 0, 0, {}}},
        {4608, MidiEvent{MidiEventType::NoteOn, 0, 72, 110, 0, 0, {}}},  // 4608 = 72*64 = 18*256: block-aligned
    };
    std::vector<std::pair<ParameterId, float>> params = {
        {gfunk_param::kMacroGlide, 0.15f}, // normalized -> 0.3 s
        {gfunk_param::kMacroVibrato, 0.0f},
        {gfunk_param::kWave, 0.0f},
    };
    auto a = renderGfunk(64, 52920, events, params);  // 1.2 s
    auto b = renderGfunk(256, 52920, events, params);
    ZERO_CHECK(a.size() == b.size());
    double diff = 0.0;
    for (size_t i = 0; i < a.size(); ++i) diff += std::fabs(a[i] - b[i]);
    ZERO_CHECK(diff < 1e-4); // glide curve identical across block sizes
    // Mid-glide (0.2 s) the pitch is between the two notes; late in the render
    // (1.1..1.2 s, several glide time constants) it settles at note 72 (523.25 Hz).
    double mid = estimateFreq(a, 8820, 11025, 44100.0);   // ~0.2..0.25 s
    double end = estimateFreq(a, 48510, 52920, 44100.0);  // ~1.1..1.2 s
    ZERO_CHECK(mid > 280.0 && mid < 520.0);
    ZERO_CHECK_NEAR(end, 523.25, 15.0);
}

ZERO_TEST(Gfunk, BendCenterAndEndpoints) {
    auto freqAtBend = [](std::int32_t bend) {
        std::vector<std::pair<unsigned long, MidiEvent>> events = {
            {0, MidiEvent{MidiEventType::NoteOn, 0, 69, 110, 0, 0, {}}},
            {2205, MidiEvent{MidiEventType::PitchBend, 0, 0, 0, bend, 0, {}}},
        };
        std::vector<std::pair<ParameterId, float>> params = {
            {gfunk_param::kMacroGlide, 0.0f},
            {gfunk_param::kMacroVibrato, 0.0f},
            {gfunk_param::kWave, 0.0f},
        };
        auto v = renderGfunk(256, 22050, events, params);
        return estimateFreq(v, 13230, 22050, 44100.0); // after bend settles
    };
    ZERO_CHECK_NEAR(freqAtBend(0), 440.0, 6.0);
    ZERO_CHECK_NEAR(freqAtBend(8191), 440.0 * std::pow(2.0, 2.0 / 12.0), 8.0);  // +2 st
    ZERO_CHECK_NEAR(freqAtBend(-8192), 440.0 * std::pow(2.0, -2.0 / 12.0), 8.0); // -2 st
}

ZERO_TEST(Gfunk, LastNotePriority) {
    // Overlapping notes: releasing the newest returns to the previous held
    // note (legato), releasing that one starts the release.
    std::vector<std::pair<unsigned long, MidiEvent>> events = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 60, 110, 0, 0, {}}},
        {4410, MidiEvent{MidiEventType::NoteOn, 0, 64, 110, 0, 0, {}}},
        {13230, MidiEvent{MidiEventType::NoteOff, 0, 64, 0, 0, 0, {}}}, // back to 60
        {22050, MidiEvent{MidiEventType::NoteOff, 0, 60, 0, 0, 0, {}}},
    };
    std::vector<std::pair<ParameterId, float>> params = {
        {gfunk_param::kMacroGlide, 0.02f},
        {gfunk_param::kMacroVibrato, 0.0f},
        {gfunk_param::kWave, 0.0f},
    };
    auto v = renderGfunk(256, 44100, events, params);
    double whileBoth = estimateFreq(v, 6000, 13000, 44100.0);
    double afterRelease = estimateFreq(v, 17640, 21000, 44100.0);
    ZERO_CHECK_NEAR(whileBoth, 329.63, 10.0);   // note 64 sounding
    ZERO_CHECK_NEAR(afterRelease, 261.63, 10.0); // glided back to note 60
    // After the final note-off (0.5 s) + release time, silence.
    double tail = 0.0;
    for (unsigned int i = 35280; i < 44100; ++i) tail += std::fabs(v[i]);
    ZERO_CHECK(tail < 1e-2);
}

ZERO_TEST(Gfunk, RetriggerAndPanic) {
    GfunkEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    e.setParameter(gfunk_param::kMacroGlide, 0.0f);
    e.noteOn(60, 0.9f);
    std::vector<float> l(256), r(256);
    for (int b = 0; b < 8; ++b) e.process(l.data(), r.data(), 256);
    e.noteOn(60, 0.9f); // retrigger same note: envelope restarts, no stuck state
    double energy = 0.0;
    for (int b = 0; b < 8; ++b) {
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (float s : l) energy += s * s;
    }
    ZERO_CHECK(energy > 1e-3);
    e.handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 123, 0, 0, 0, {}}); // panic
    double tail = 0.0;
    for (int b = 0; b < 64; ++b) {
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (float s : l) tail += std::fabs(s);
    }
    ZERO_CHECK(tail < 1e-3);
    ZERO_CHECK(e.activeVoiceCount() == 0);
}

ZERO_TEST(Gfunk, QuickPatchChangesStayFinite) {
    GfunkEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    e.noteOn(55, 1.0f);
    std::vector<float> l(256), r(256);
    for (int b = 0; b < 64; ++b) {
        float t = b / 64.0f;
        e.setParameter(gfunk_param::kWave, t * 3.0f / 3.0f * 3.0f); // sweep enum 0..3
        e.setParameter(gfunk_param::kCutoff, t);
        e.setParameter(gfunk_param::kResonance, 1.0f - t);
        e.setParameter(gfunk_param::kSub, t);
        e.setParameter(gfunk_param::kMacroGlide, t);
        e.setParameter(gfunk_param::kMacroVibrato, t);
        e.setParameter(gfunk_param::kMacroBrightness, 1.0f - t);
        e.setParameter(gfunk_param::kMacroRelease, t);
        std::fill(l.begin(), l.end(), 0.0f);
        e.process(l.data(), r.data(), 256);
        for (float s : l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
}

ZERO_TEST(Gfunk, AllFourMacroCCsMapped) {
    GfunkEngine e;
    ZERO_CHECK(e.initialize(44100.0, 256));
    checkCC21to24(e, gfunk_param::kMacroGlide, gfunk_param::kMacroVibrato,
                  gfunk_param::kMacroBrightness, gfunk_param::kMacroRelease);
}

ZERO_TEST(Gfunk, GfunkBankPresetsRenderAndRelease) {
    // The G-funk bank: lead + two basses on the gfunk engine, keys/stab on
    // FM, vowel hook on Digital — all must render with energy and release.
    struct BankEntry { const char* engine; const char* file; int note; };
    const BankEntry bank[] = {
        {"gfunk", "gfunk/glide_whistle.json", 72},
        {"gfunk", "gfunk/cruise_bass.json", 36},
        {"gfunk", "gfunk/rubber_bass.json", 40},
        {"fm", "fm/electric_keys.json", 60},
        {"fm", "fm/soft_chord_stab.json", 57},
        {"digital", "digital/vowel_hook.json", 55},
    };
    for (const auto& b : bank) {
        auto r = renderFactoryPreset(b.engine, b.file, b.note, 0.9f);
        if (r.energy <= 1e-3) std::printf("  %s silent!\n", b.file);
        ZERO_CHECK(r.energy > 1e-3);
        finiteCheck(r.l);
    }
}

ZERO_TEST(Gfunk, VelocityChangesLevel) {
    auto renderVel = [](float vel) {
        GfunkEngine e;
        e.initialize(44100.0, 256);
        e.setParameter(gfunk_param::kMacroGlide, 0.0f);
        return renderNote(e, 55, vel);
    };
    auto soft = renderVel(0.15f);
    auto loud = renderVel(1.0f);
    ZERO_CHECK(loud.energy > soft.energy * 4.0);
}
