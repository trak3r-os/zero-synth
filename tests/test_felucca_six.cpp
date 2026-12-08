// ZERO-OS — tests for the Felucca-Engines (MIT) LOFI / TRIO / NOISE / WHEEL
// ports, per docs/FM1_ENGINE_EXPANSION_HANDOFF.md §1. Covers registration,
// render+release, the 32-frame quantum vs arbitrary block sizes, two-instance
// isolation (incl. WHEEL's instance-local drawbar/rotor state), NOISE's
// deterministic seeded renders, WHEEL percussion single-trigger, LOFI's
// stepped envelope, macro CCs 21..24 on all six ports, worst-case chord
// headroom, high notes, pitch, and the factory preset bank.
#include "core/engine_registry.h"
#include "engines/felucca/felucca_port_engine.h"
#include "engines/felucca/felucca_bridge.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <fstream>
#include <sstream>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace zero;

namespace {

constexpr ParameterId E0 = 1, E1 = 2, E2 = 3, E3 = 4, E4 = 5, E5 = 6, E6 = 7, E7 = 8;
constexpr ParameterId ATK = 9, DEC = 10, SUS = 11, REL = 12, FTYPE = 13, VOL = 14;

const char* kNewIds[4] = {"lofi", "trio", "noise", "wheel"};

struct SixRender {
    std::vector<float> l;
    double energy = 0.0;
};

SixRender renderSix(SynthEngine& e, unsigned int block, unsigned int frames,
                    const std::vector<std::pair<unsigned long, MidiEvent>>& events) {
    SixRender r;
    r.l.assign(frames, 0.0f);
    std::vector<float> rr(block, 0.0f);
    std::size_t nextEv = 0;
    for (unsigned long off = 0; off < frames; off += block) {
        while (nextEv < events.size() && events[nextEv].first <= off)
            e.handleEvent(events[nextEv++].second);
        unsigned int n = static_cast<unsigned int>(std::min<unsigned long>(block, frames - off));
        std::fill(rr.begin(), rr.end(), 0.0f);
        e.process(r.l.data() + off, rr.data(), n);
        for (unsigned int i = 0; i < n; ++i) r.energy += r.l[off + i] * r.l[off + i];
    }
    return r;
}

double estimateFreq(const std::vector<float>& v, unsigned int begin, unsigned int end, double sr) {
    int crossings = 0;
    for (unsigned int i = begin + 1; i < end; ++i)
        if (v[i - 1] <= 0.0f && v[i] > 0.0f) ++crossings;
    return crossings * sr / static_cast<double>(end - begin);
}

std::unique_ptr<SynthEngine> makeSix(const char* id) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create(id);
    e->initialize(44100.0, 512);
    return e;
}

MidiEvent noteOn(int note, int vel) {
    return MidiEvent{MidiEventType::NoteOn, 0, static_cast<std::uint8_t>(note),
                     static_cast<std::uint8_t>(vel), 0, 0, {}};
}
MidiEvent noteOff(int note) {
    return MidiEvent{MidiEventType::NoteOff, 0, static_cast<std::uint8_t>(note), 0, 0, 0, {}};
}

// Macro id -> aliased EDIT param id, per engine (mirrors the adapter).
ParameterId macroTargetId(const char* id, ParameterId macro) {
    static const ParameterId map[4][4] = {
        {E7, E3, E4, E5}, // lofi:  TONE CRSH SWP VIB
        {E5, E6, E3, E0}, // trio:  CUT RES DTN WAVE
        {E2, E3, E1, E6}, // noise: FREQ RES COLR DRFT
        {E0, E4, E6, E7}, // wheel: REG PERC DRV ROTR
    };
    for (int i = 0; i < 4; ++i)
        if (std::string(kNewIds[i]) == id) return map[i][macro - 21];
    return 0;
}

} // namespace

ZERO_TEST(FeluccaSix, Registered) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const char* id : kNewIds) ZERO_CHECK(EngineRegistry::instance().has(id));
    // Display metadata comes from the upstream engine table.
    auto w = makeSix("wheel");
    ZERO_CHECK(w->info().name.find("WHEEL") != std::string::npos);
    ZERO_CHECK(w->info().license == "MIT");
}

ZERO_TEST(FeluccaSix, RenderAndReleaseAllFour) {
    for (const char* id : kNewIds) {
        auto e = makeSix(id);
        auto r = renderSix(*e, 256, 16384, {{0, noteOn(60, 110)}});
        if (r.energy <= 1e-3) std::printf("  %s silent!\n", id);
        ZERO_CHECK(r.energy > 1e-3);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
        // Release to silence on a fresh instance.
        auto e2 = makeSix(id);
        renderSix(*e2, 256, 4096, {{0, noteOn(62, 110)}});
        e2->handleEvent(noteOff(62));
        auto tail = renderSix(*e2, 256, 16384 + 17640, {});
        double tailAmp = 0.0;
        for (unsigned int i = 16384; i < tail.l.size(); ++i) tailAmp += std::fabs(tail.l[i]);
        if (tailAmp >= 1e-2) std::printf("  %s tail=%g\n", id, tailAmp);
        ZERO_CHECK(tailAmp < 1e-2);
    }
}

ZERO_TEST(FeluccaSix, BlockSizesMatchQuantum) {
    // Events at multiples of 256 (block-quantized by design); renders at
    // 32/64/128/256 must be sample-identical because the bridge buffers
    // partial chunks to the 32-frame quantum.
    std::vector<std::pair<unsigned long, MidiEvent>> ev = {
        {0, noteOn(48, 100)}, {2560, noteOn(67, 90)}, {5120, noteOff(48)}, {7680, noteOff(67)}};
    for (const char* id : kNewIds) {
        auto renderWith = [&](unsigned int block) {
            return renderSix(*makeSix(id), block, 10240, ev).l;
        };
        auto r32 = renderWith(32);
        for (unsigned int b : {64u, 128u, 256u}) {
            auto rb = renderWith(b);
            ZERO_CHECK(rb.size() == r32.size());
            double diff = 0.0;
            for (size_t i = 0; i < r32.size(); ++i) diff += std::fabs(r32[i] - rb[i]);
            if (diff > 1e-5) std::printf("  %s block %u diff %g\n", id, b, diff);
            ZERO_CHECK(diff < 1e-5);
        }
        // A non-multiple-of-32 block with a single note from frame 0: the same
        // sample stream too (partial chunks buffered inside the bridge).
        std::vector<std::pair<unsigned long, MidiEvent>> single = {{0, noteOn(48, 110)}};
        auto renderSingle = [&](unsigned int block) {
            return renderSix(*makeSix(id), block, 6400, single).l;
        };
        auto s32 = renderSingle(32);
        for (unsigned int b : {100u, 256u}) {
            auto sb = renderSingle(b);
            ZERO_CHECK(sb.size() == s32.size());
            double diff = 0.0;
            for (size_t i = 0; i < s32.size(); ++i) diff += std::fabs(s32[i] - sb[i]);
            if (diff > 1e-5) std::printf("  %s single block %u diff %g\n", id, b, diff);
            ZERO_CHECK(diff < 1e-5);
        }
    }
}

ZERO_TEST(FeluccaSix, TwoInstancesIsolated) {
    // WHEEL keeps drawbar/rotor state per instance: two wheels with different
    // registrations must not influence each other.
    auto w1 = makeSix("wheel");
    auto w2 = makeSix("wheel");
    w1->setParameter(E0, 1.0f);  // REG = FULL
    w2->setParameter(E0, 0.0f);  // REG = FLUTE
    std::vector<std::pair<unsigned long, MidiEvent>> ev = {{0, noteOn(60, 110)}};
    auto r1 = renderSix(*w1, 256, 16384, ev);
    auto r2 = renderSix(*w2, 256, 16384, ev);
    ZERO_CHECK(r1.energy > 1e-3 && r2.energy > 1e-3);
    bool differ = false;
    for (unsigned int i = 0; i < r1.l.size(); ++i)
        if (r1.l[i] != r2.l[i]) { differ = true; break; }
    ZERO_CHECK(differ);
    // Each instance alone matches a fresh reference render.
    auto ref1 = renderSix(*makeSix("wheel"), 256, 16384, [] {
        auto e = makeSix("wheel");
        e->setParameter(E0, 1.0f);
        return std::vector<std::pair<unsigned long, MidiEvent>>{{0, noteOn(60, 110)}};
    }());
    auto e1 = makeSix("wheel");
    e1->setParameter(E0, 1.0f);
    auto ref = renderSix(*e1, 256, 16384, {{0, noteOn(60, 110)}});
    for (unsigned int i = 0; i < r1.l.size(); ++i) ZERO_CHECK(r1.l[i] == ref.l[i]);
    // NOISE with different modes stays independent.
    auto n1 = makeSix("noise");
    auto n2 = makeSix("noise");
    n1->setParameter(E0, 0.0f); // ANLG
    n2->setParameter(E0, 1.0f); // DUST
    auto rn1 = renderSix(*n1, 256, 8192, {{0, noteOn(60, 110)}});
    auto rn2 = renderSix(*n2, 256, 8192, {{0, noteOn(60, 110)}});
    bool ndiffer = false;
    for (unsigned int i = 0; i < rn1.l.size(); ++i)
        if (rn1.l[i] != rn2.l[i]) { ndiffer = true; break; }
    ZERO_CHECK(ndiffer);
    (void)ref1;
}

ZERO_TEST(FeluccaSix, NoiseDeterministicSeeded) {
    // Same events from two fresh instances: bit-identical output (the seed is
    // the per-instance voice-age counter).
    std::vector<std::pair<unsigned long, MidiEvent>> ev = {
        {0, noteOn(55, 100)}, {3000, noteOn(70, 90)}, {6000, noteOff(55)}, {8000, noteOff(70)}};
    auto a = renderSix(*makeSix("noise"), 128, 12000, ev);
    auto b = renderSix(*makeSix("noise"), 128, 12000, ev);
    ZERO_CHECK(a.energy > 1e-4);
    for (unsigned int i = 0; i < a.l.size(); ++i) ZERO_CHECK(a.l[i] == b.l[i]);
}

ZERO_TEST(FeluccaSix, WheelPercussionSingleTrigger) {
    // PERC strikes only on a note that starts while no other key is held.
    // Compare the added energy of a legato second note (no re-strike) with a
    // re-struck second note (first key released first): the re-struck render
    // must carry clearly more energy in the window after the second note-on.
    auto base = makeSix("wheel");
    base->setParameter(E0, 15.0f / 15.0f); // REG FULL
    base->setParameter(E4, 2.0f / 6.0f);   // PERC = 3RD
    base->setParameter(E5, 0.0f);          // CLICK off
    base->setParameter(E6, 0.0f);          // DRV off
    base->setParameter(E7, 0.0f);          // ROTR off
    auto p = renderSix(*base, 256, 20000, {{0, noteOn(60, 110)}, {19000, noteOff(60)}});

    auto q = makeSix("wheel");
    q->setParameter(E0, 1.0f);
    q->setParameter(E4, 2.0f / 6.0f);
    q->setParameter(E5, 0.0f);
    q->setParameter(E6, 0.0f);
    q->setParameter(E7, 0.0f);
    // Legato: 67 starts while 60 is still held -> no new percussion strike.
    auto leg = renderSix(*q, 256, 20000,
                         {{0, noteOn(60, 110)}, {2560, noteOn(67, 110)}, {19000, noteOff(60)},
                          {19000, noteOff(67)}});

    auto r = makeSix("wheel");
    r->setParameter(E0, 1.0f);
    r->setParameter(E4, 2.0f / 6.0f);
    r->setParameter(E5, 0.0f);
    r->setParameter(E6, 0.0f);
    r->setParameter(E7, 0.0f);
    // Re-trigger: 60 released before 67 starts -> percussion strikes again.
    auto re = renderSix(*r, 256, 20000,
                        {{0, noteOn(60, 110)}, {2560, noteOff(60)}, {2560, noteOn(67, 110)},
                         {19000, noteOff(67)}});

    auto windowEnergy = [](const std::vector<float>& v, unsigned int a, unsigned int b) {
        double e = 0.0;
        for (unsigned int i = a; i < b && i < v.size(); ++i) e += v[i] * v[i];
        return e;
    };
    double eLeg = 0.0, eRe = 0.0;
    for (unsigned int i = 2560; i < 12000; ++i) {
        double dl = leg.l[i] - p.l[i];
        double dr = re.l[i] - p.l[i];
        eLeg += dl * dl;
        eRe += dr * dr;
    }
    std::printf("  perc window energy: legato=%.4g restruck=%.4g\n", eLeg, eRe);
    ZERO_CHECK(eLeg > 1e-4);          // the second voice sounds
    ZERO_CHECK(eRe > eLeg * 1.3);     // the re-strike adds the percussion burst
    (void)windowEnergy;
}

ZERO_TEST(FeluccaSix, LofiSteppedEnvelopeDecays) {
    // CHIP = STEP with a one-shot decay (CRSH/4 = D7): the held note's late
    // window is far quieter than with CRSH = 0 (CONST) — the stepped envelope,
    // not the ADSR, shapes the amplitude.
    auto mk = [](float crsh) {
        auto e = makeSix("lofi");
        e->setParameter(E0, 1.0f);      // CHIP = STEP
        e->setParameter(E1, 0.0f);      // WAVE = PLS
        e->setParameter(E3, crsh);      // CRSH = the envelope
        e->setParameter(ATK, 0.0f);
        e->setParameter(SUS, 1.0f);
        e->setParameter(REL, 0.5f);
        return e;
    };
    auto ev = std::vector<std::pair<unsigned long, MidiEvent>>{{0, noteOn(60, 110)}};
    auto con = renderSix(*mk(0.0f), 256, 44100, ev);
    auto dec = renderSix(*mk(34.0f / 127.0f), 256, 44100, ev);
    double eCon = 0.0, eDec = 0.0;
    for (unsigned int i = 30000; i < 44100; ++i) {
        eCon += con.l[i] * con.l[i];
        eDec += dec.l[i] * dec.l[i];
    }
    std::printf("  lofi step env late energy: const=%.4g decay=%.4g\n", eCon, eDec);
    ZERO_CHECK(eCon > 1e-3);
    ZERO_CHECK(eDec < eCon / 100.0);
}

ZERO_TEST(FeluccaSix, MacroCC21to24AllSix) {
    const char* all[6] = {"analog", "phase", "lofi", "trio", "noise", "wheel"};
    for (const char* id : all) {
        auto e = makeSix(id);
        for (int cc = 21; cc <= 24; ++cc) {
            e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, static_cast<std::uint8_t>(cc),
                                     127, 0, 0, {}});
            ParameterId target = (cc >= 21 && cc <= 24 && std::string(id) != "analog" &&
                                  std::string(id) != "phase")
                                     ? macroTargetId(id, cc)
                                     : 0;
            if (target) ZERO_CHECK_NEAR(e->getParameter(target), 1.0f, 1e-6f);
            // The macro id itself reads back the same canonical value.
            ZERO_CHECK_NEAR(e->getParameter(cc), 1.0f, 1e-6f);
            e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, static_cast<std::uint8_t>(cc),
                                     0, 0, 0, {}});
            ZERO_CHECK_NEAR(e->getParameter(cc), 0.0f, 1e-6f);
        }
        // Audible + finite with all macros swept while a note sounds.
        e->handleEvent(noteOn(55, 127));
        std::vector<float> l(256), rr(256);
        for (int b = 0; b < 64; ++b) {
            float t = b / 64.0f;
            for (int cc = 21; cc <= 24; ++cc)
                e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, static_cast<std::uint8_t>(cc),
                                         static_cast<std::uint8_t>((cc % 2 ? t : 1.0f - t) * 127), 0, 0,
                                         {}});
            std::fill(l.begin(), l.end(), 0.0f);
            e->process(l.data(), rr.data(), 256);
            for (float s : l) {
                ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
                ZERO_CHECK(std::fabs(s) < 4.0f);
            }
        }
    }
}

ZERO_TEST(FeluccaSix, WorstCaseChordNoRails) {
    for (const char* id : kNewIds) {
        auto e = makeSix(id);
        // Push the resonant/drive-ish params to max where they exist.
        e->setParameter(E5, 1.0f);
        e->setParameter(E6, 1.0f);
        e->setParameter(E7, 1.0f);
        std::vector<std::pair<unsigned long, MidiEvent>> on;
        for (int n = 0; n < 8; ++n)
            on.push_back({0, noteOn(36 + n * 7, 127)});
        auto r = renderSix(*e, 256, 44100, on);
        unsigned long rails = 0;
        for (float s : r.l)
            if (std::fabs(s) >= 0.99995f) ++rails;
        if (rails) std::printf("  %s rails=%lu\n", id, rails);
        ZERO_CHECK(rails == 0);
        for (float s : r.l) ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
    }
}

ZERO_TEST(FeluccaSix, HighNoteStableAndTrioA440) {
    for (const char* id : kNewIds) {
        auto e = makeSix(id);
        e->setParameter(E7, 1.0f);
        auto r = renderSix(*e, 256, 8192, {{0, noteOn(108, 127)}});
        ZERO_CHECK(r.energy > 1e-4);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
    // Pitch: TRIO at A4 tracks 440 Hz (SYNC3 wave; the zero-crossing estimate
    // is clean on it — the raw 3-saw sum rings across zero after the SVF).
    auto t = makeSix("trio");
    t->setParameter(E0, 10.0f / 15.0f); // WAVE = SYNC3
    auto r = renderSix(*t, 256, 16384, {{0, noteOn(69, 110)}});
    double f = estimateFreq(r.l, 4096, 16384, 44100.0);
    std::printf("  trio A4 measured %.2f Hz\n", f);
    ZERO_CHECK(std::fabs(f - 440.0) < 4.0);
}

ZERO_TEST(FeluccaSix, BankPresetsRenderAndRelease) {
    struct Entry { const char* engine; const char* file; int note; };
    const Entry bank[] = {
        {"lofi", "lofi/chip_bass.json", 36},   {"lofi", "lofi/broken_lead.json", 72},
        {"trio", "trio/funk_brass.json", 57},  {"trio", "trio/sync_bass.json", 36},
        {"trio", "trio/ring_lead.json", 76},   {"noise", "noise/dust_hit.json", 48},
        {"noise", "noise/metal_buzz.json", 60},{"wheel", "wheel/dry_organ.json", 48},
        {"wheel", "wheel/funk_comping.json", 55},{"wheel", "wheel/rotary_gospel.json", 60},
    };
    for (const auto& b : bank) {
        std::ifstream f(std::string(ZERO_PRESETS_DIR) + "/" + b.file);
        std::ostringstream ss;
        ss << f.rdbuf();
        Preset p;
        std::string err;
        ZERO_CHECK(presetFromJson(ss.str(), p, err));
        ZERO_CHECK(p.engineId == b.engine);
        auto e = makeSix(b.engine);
        ZERO_CHECK(loadPresetIntoEngine(ss.str(), *e, err));
        // A preset for another engine must be refused.
        auto other = makeSix("analog");
        ZERO_CHECK(!loadPresetIntoEngine(ss.str(), *other, err));
        auto r = renderSix(*e, 256, 16384, {{0, noteOn(b.note, 115)}});
        if (r.energy <= 1e-3) std::printf("  %s silent!\n", b.file);
        ZERO_CHECK(r.energy > 1e-3);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
}
