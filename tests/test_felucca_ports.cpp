// ZERO-OS — tests for the Felucca-Engines (MIT) ports: ANALOG and PHASE.
// Covers instance isolation, 32-frame quantum vs arbitrary block sizes,
// tuning/bend/velocity/release/panic, macro CCs, worst-case sum and
// preset handling per docs/FM1_ENGINE_PORTS_HANDOFF.md.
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

struct PortRender {
    std::vector<float> l;
    double energy = 0.0;
};

// Render `frames` with the given events (applied at block boundaries) and
// block size. Params are set before the first block.
PortRender renderPort(SynthEngine& e, unsigned int block, unsigned int frames,
                      const std::vector<std::pair<unsigned long, MidiEvent>>& events) {
    PortRender r;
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

std::unique_ptr<SynthEngine> makeEngine(const char* id) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create(id);
    e->initialize(44100.0, 512);
    return e;
}

// ANALOG sine at max cutoff: pure-ish tone for tuning tests.
void tunePatch(SynthEngine& e) {
    e.setParameter(E0, 3.0f / 6.0f); // WAVE = SIN (enum 3 of 0..6)
    e.setParameter(E4, 1.0f);        // CUT max
    e.setParameter(E5, 0.0f);        // RES min
    e.setParameter(E2, 0.0f);        // MIX = osc1 only
    e.setParameter(ATK, 0.0f);
    e.setParameter(DEC, 0.0f);
    e.setParameter(SUS, 1.0f);
    e.setParameter(REL, 0.2f);
}

} // namespace

ZERO_TEST(Felucca, Registered) {
    EngineRegistry::instance().registerBuiltinEngines();
    ZERO_CHECK(EngineRegistry::instance().has("analog"));
    ZERO_CHECK(EngineRegistry::instance().has("phase"));
}

ZERO_TEST(Felucca, ProducesAndReleasesBoth) {
    for (const char* id : {"analog", "phase"}) {
        auto e = makeEngine(id);
        auto r = renderPort(*e, 256, 16384, {{0, MidiEvent{MidiEventType::NoteOn, 0, 60, 110, 0, 0, {}}}});
        if (r.energy <= 1e-3) std::printf("  %s silent!\n", id);
        ZERO_CHECK(r.energy > 1e-3);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
        // Release to silence on a fresh instance: note off, skip the release
        // tail (~0.4 s), then the output must be silent.
        auto e2 = makeEngine(id);
        renderPort(*e2, 256, 4096, {{0, MidiEvent{MidiEventType::NoteOn, 0, 62, 110, 0, 0, {}}}});
        e2->handleEvent(MidiEvent{MidiEventType::NoteOff, 0, 62, 0, 0, 0, {}});
        auto tailR = renderPort(*e2, 256, 16384 + 17640, {});
        double tail = 0.0;
        for (unsigned int i = 16384; i < tailR.l.size(); ++i) tail += std::fabs(tailR.l[i]);
        ZERO_CHECK(tail < 1e-2);
    }
}

ZERO_TEST(Felucca, TwoInstancesIsolated) {
    // Two independent instances, different patches and notes, interleaved
    // calls: each must match its own isolated reference render exactly.
    auto mk = [](int waveA, int waveP) {
        auto a = makeEngine("analog");
        a->setParameter(E0, waveA / 6.0f);
        a->setParameter(E4, 0.8f);
        auto p = makeEngine("phase");
        p->setParameter(E0, waveP / 7.0f);
        p->setParameter(E2, 0.7f);
        return std::make_pair(std::move(a), std::move(p));
    };
    auto a1 = makeEngine("analog");
    a1->setParameter(E0, 0.0f); // saw
    a1->setParameter(E4, 0.9f);
    auto p1 = makeEngine("phase");
    p1->setParameter(E0, 3.0f / 7.0f); // DSIN
    p1->setParameter(E7, 0.5f);

    auto refA = makeEngine("analog");
    refA->setParameter(E0, 0.0f);
    refA->setParameter(E4, 0.9f);
    auto refP = makeEngine("phase");
    refP->setParameter(E0, 3.0f / 7.0f);
    refP->setParameter(E7, 0.5f);

    std::vector<std::pair<unsigned long, MidiEvent>> evA = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 45, 120, 0, 0, {}}},
        {1600, MidiEvent{MidiEventType::NoteOn, 0, 57, 100, 0, 0, {}}},
    };
    std::vector<std::pair<unsigned long, MidiEvent>> evP = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 64, 90, 0, 0, {}}},
    };
    // interleaved: 256-frame steps, both engines advanced in the same loop
    std::vector<float> interA, interP;
    {
        std::vector<float> l(256), r(256);
        std::size_t na = 0, np = 0;
        for (unsigned long off = 0; off < 6400; off += 256) {
            while (na < evA.size() && evA[na].first <= off) a1->handleEvent(evA[na++].second);
            while (np < evP.size() && evP[np].first <= off) p1->handleEvent(evP[np++].second);
            std::fill(l.begin(), l.end(), 0.0f);
            a1->process(l.data(), r.data(), 256);
            for (float s : l) interA.push_back(s);
            std::fill(l.begin(), l.end(), 0.0f);
            p1->process(l.data(), r.data(), 256);
            for (float s : l) interP.push_back(s);
        }
    }
    auto ra = renderPort(*refA, 256, 6400, evA);
    auto rp = renderPort(*refP, 256, 6400, evP);
    ZERO_CHECK(interA.size() == ra.l.size());
    double diffA = 0.0, diffP = 0.0;
    for (size_t i = 0; i < ra.l.size(); ++i) diffA += std::fabs(interA[i] - ra.l[i]);
    for (size_t i = 0; i < rp.l.size(); ++i) diffP += std::fabs(interP[i] - rp.l[i]);
    ZERO_CHECK(diffA < 1e-5);
    ZERO_CHECK(diffP < 1e-5);
}

ZERO_TEST(Felucca, BlockSizesMatchQuantum) {
    // Events at multiples of 256 (block-quantized by design); renders at
    // 32/64/128/256 must be sample-identical because the bridge buffers
    // partial chunks to the 32-frame quantum.
    std::vector<std::pair<unsigned long, MidiEvent>> events = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 48, 110, 0, 0, {}}},
        {2560, MidiEvent{MidiEventType::NoteOn, 0, 55, 110, 0, 0, {}}},
        {5120, MidiEvent{MidiEventType::NoteOff, 0, 48, 0, 0, 0, {}}},
        {7680, MidiEvent{MidiEventType::NoteOff, 0, 55, 0, 0, 0, {}}},
    };
    auto renderWith = [&](unsigned int block) {
        auto e = makeEngine("analog");
        e->setParameter(E4, 0.85f);
        return renderPort(*e, block, 10240, events).l;
    };
    auto r32 = renderWith(32);
    for (unsigned int b : {64u, 128u, 256u}) {
        auto rb = renderWith(b);
        ZERO_CHECK(rb.size() == r32.size());
        double diff = 0.0;
        for (size_t i = 0; i < r32.size(); ++i) diff += std::fabs(r32[i] - rb[i]);
        if (diff > 1e-5) std::printf("  block %u diff %g\n", b, diff);
        ZERO_CHECK(diff < 1e-5);
    }
    // A non-multiple-of-32 block with a single note from frame 0: identical
    // sample stream too (partial chunks buffered inside the bridge).
    std::vector<std::pair<unsigned long, MidiEvent>> single = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 48, 110, 0, 0, {}}},
    };
    auto renderSingle = [&](unsigned int block) {
        auto e = makeEngine("analog");
        e->setParameter(E4, 0.85f);
        return renderPort(*e, block, 6400, single).l;
    };
    auto s32 = renderSingle(32);
    for (unsigned int b : {100u, 256u}) {
        auto sb = renderSingle(b);
        ZERO_CHECK(sb.size() == s32.size());
        double diff = 0.0;
        for (size_t i = 0; i < s32.size(); ++i) diff += std::fabs(s32[i] - sb[i]);
        ZERO_CHECK(diff < 1e-5);
    }
}

ZERO_TEST(Felucca, AnalogA440AndBend) {
    auto freqWithBend = [](std::int32_t bend) {
        auto e = makeEngine("analog");
        tunePatch(*e);
        return renderPort(*e, 256, 22050,
                          {{0, MidiEvent{MidiEventType::NoteOn, 0, 69, 110, 0, 0, {}}},
                           {2205, MidiEvent{MidiEventType::PitchBend, 0, 0, 0, bend, 0, {}}}})
            .l;
    };
    auto v0 = freqWithBend(0);
    ZERO_CHECK_NEAR(estimateFreq(v0, 13230, 22050, 44100.0), 440.0, 8.0);
    auto vp = freqWithBend(8191);
    ZERO_CHECK_NEAR(estimateFreq(vp, 13230, 22050, 44100.0), 440.0 * std::pow(2.0, 2.0 / 12.0), 10.0);
    auto vn = freqWithBend(-8192);
    ZERO_CHECK_NEAR(estimateFreq(vn, 13230, 22050, 44100.0), 440.0 * std::pow(2.0, -2.0 / 12.0), 10.0);
}

ZERO_TEST(Felucca, VelocityAndPanic) {
    auto renderVel = [](float vel) {
        auto e = makeEngine("analog");
        return renderPort(*e, 256, 8192, {{0, MidiEvent{MidiEventType::NoteOn, 0, 50,
                                                          static_cast<std::uint8_t>(vel * 127), 0, 0, {}}}});
    };
    auto soft = renderVel(0.15f);
    auto loud = renderVel(1.0f);
    ZERO_CHECK(loud.energy > soft.energy * 4.0);
    // Panic: CC 120 must silence immediately.
    auto e = makeEngine("phase");
    renderPort(*e, 256, 1024, {{0, MidiEvent{MidiEventType::NoteOn, 0, 60, 110, 0, 0, {}}}});
    e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 120, 0, 0, 0, {}});
    auto tail = renderPort(*e, 256, 4096, {});
    double sum = 0.0;
    for (float s : tail.l) sum += std::fabs(s);
    ZERO_CHECK(sum < 1e-3);
    ZERO_CHECK(e->activeVoiceCount() == 0);
}

ZERO_TEST(Felucca, MacroCC21to24BothEngines) {
    // ANALOG macros: 21 CUT(E4) 22 RES(E5) 23 DRV(E6) 24 MIX(E2)
    {
        auto e = makeEngine("analog");
        e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 21, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e->getParameter(E4), 1.0f, 1e-6f);
        e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 22, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e->getParameter(E5), 1.0f, 1e-6f);
        e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 23, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e->getParameter(E6), 1.0f, 1e-6f);
        e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 24, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e->getParameter(E2), 1.0f, 1e-6f);
    }
    // PHASE macros: 21 DCW(E2) 22 FOLD(E7) 23 WAVE2(E1) 24 DTN(E4)
    {
        auto e = makeEngine("phase");
        e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 21, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e->getParameter(E2), 1.0f, 1e-6f);
        e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 22, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e->getParameter(E7), 1.0f, 1e-6f);
        e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 24, 127, 0, 0, {}});
        ZERO_CHECK_NEAR(e->getParameter(E4), 1.0f, 1e-6f);
    }
}

ZERO_TEST(Felucca, MacroSweepStaysFinite) {
    for (const char* id : {"analog", "phase"}) {
        auto e = makeEngine(id);
        e->handleEvent(MidiEvent{MidiEventType::NoteOn, 0, 55, 127, 0, 0, {}});
        std::vector<float> l(256), r(256);
        for (int b = 0; b < 64; ++b) {
            float t = b / 64.0f;
            for (int cc = 21; cc <= 24; ++cc)
                e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0, static_cast<std::uint8_t>(cc),
                                         static_cast<std::uint8_t>((cc % 2 ? t : 1.0f - t) * 127), 0, 0, {}});
            std::fill(l.begin(), l.end(), 0.0f);
            e->process(l.data(), r.data(), 256);
            for (float s : l) {
                ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
                ZERO_CHECK(std::fabs(s) < 4.0f);
            }
        }
    }
}

ZERO_TEST(Felucca, WorstCaseChordNoRails) {
    // Full 8-voice chord at max drive/resonance/cutoff sweeps: no sample at
    // the 16-bit rails.
    for (const char* id : {"analog", "phase"}) {
        auto e = makeEngine(id);
        e->setParameter(E5, 1.0f); // RES max
        e->setParameter(E6, 1.0f); // DRV/SUB max
        std::vector<std::pair<unsigned long, MidiEvent>> on;
        for (int n = 0; n < 8; ++n)
            on.push_back({0, MidiEvent{MidiEventType::NoteOn, 0, static_cast<std::uint8_t>(36 + n * 7),
                                       127, 0, 0, {}}});
        auto r = renderPort(*e, 256, 44100, on);
        unsigned long rails = 0;
        for (float s : r.l)
            if (std::fabs(s) >= 0.99995f) ++rails;
        if (rails) std::printf("  %s rails=%lu\n", id, rails);
        ZERO_CHECK(rails == 0);
        for (float s : r.l) ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
    }
}

ZERO_TEST(Felucca, HighNoteStable) {
    for (const char* id : {"analog", "phase"}) {
        auto e = makeEngine(id);
        e->setParameter(E7, 1.0f); // FOLD max (phase) / KTR max (analog)
        auto r = renderPort(*e, 256, 8192, {{0, MidiEvent{MidiEventType::NoteOn, 0, 108, 127, 0, 0, {}}}});
        ZERO_CHECK(r.energy > 1e-4);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
}

ZERO_TEST(Felucca, MacroAliasOneCanonicalValue) {
    // Direct writes and CCs at endpoints and an intermediate value must keep
    // the macro id and its EDIT target at the same normalized value, in both
    // directions, for both engines.
    struct Map { const char* id; ParameterId macro; ParameterId target; };
    const Map maps[] = {
        {"analog", 21, E4}, {"analog", 22, E5}, {"analog", 23, E6}, {"analog", 24, E2},
        {"phase", 21, E2}, {"phase", 22, E7}, {"phase", 23, E1}, {"phase", 24, E4},
    };
    for (const auto& m : maps) {
        auto e = makeEngine(m.id);
        for (float v : {0.0f, 0.37f, 1.0f}) {
            e->setParameter(m.macro, v); // direct macro write
            ZERO_CHECK_NEAR(e->getParameter(m.macro), v, 1e-6f);
            ZERO_CHECK_NEAR(e->getParameter(m.target), v, 1e-6f);
            e->setParameter(m.target, 1.0f - v); // direct target write
            ZERO_CHECK_NEAR(e->getParameter(m.macro), 1.0f - v, 1e-6f);
            ZERO_CHECK_NEAR(e->getParameter(m.target), 1.0f - v, 1e-6f);
            // CC writes the macro and must not leave it stale.
            int ccVal = static_cast<int>(v * 127.0f);
            e->handleEvent(MidiEvent{MidiEventType::ControlChange, 0,
                                     static_cast<std::uint8_t>(m.macro),
                                     static_cast<std::uint8_t>(ccVal), 0, 0, {}});
            ZERO_CHECK_NEAR(e->getParameter(m.macro), ccVal / 127.0f, 1e-6f);
            ZERO_CHECK_NEAR(e->getParameter(m.target), ccVal / 127.0f, 1e-6f);
        }
    }
}

ZERO_TEST(Felucca, MacroAliasPresetConflictEditWins) {
    // v1 preset containing both ids of an alias pair: the EDIT target (lower,
    // canonical id) takes precedence, preserving the shipped patches' values.
    auto e = makeEngine("analog");
    Preset p;
    p.version = 1;
    p.name = "conflict";
    p.engineId = "analog";
    p.parameters[E4] = 0.1f;  // EDIT target
    p.parameters[21] = 0.9f;  // macro alias, conflicting
    std::string err;
    ZERO_CHECK(loadPresetIntoEngine(presetToJson(p), *e, err));
    ZERO_CHECK_NEAR(e->getParameter(E4), 0.1f, 1e-6f);
    ZERO_CHECK_NEAR(e->getParameter(21), 0.1f, 1e-6f);
    // Round-trip of a consistent preset keeps both sides equal.
    e->setParameter(22, 0.42f);
    Preset q;
    q.version = 1;
    q.name = "rt";
    q.engineId = "analog";
    for (const auto& d : e->parameterDescriptors()) q.parameters[d.id] = e->getParameter(d.id);
    std::string text = presetToJson(q);
    auto e2 = makeEngine("analog");
    ZERO_CHECK(loadPresetIntoEngine(text, *e2, err));
    ZERO_CHECK_NEAR(e2->getParameter(22), 0.42f, 1e-6f);
    ZERO_CHECK_NEAR(e2->getParameter(E5), 0.42f, 1e-6f);
}

ZERO_TEST(Felucca, MacroWriteChangesOutput) {
    // A measurable output difference between macro endpoints on a held note.
    auto renderWith = [](float cut) {
        auto e = makeEngine("analog");
        tunePatch(*e);
        e->setParameter(21, cut); // CUT macro -> E4
        return renderPort(*e, 256, 16384,
                          {{0, MidiEvent{MidiEventType::NoteOn, 0, 60, 110, 0, 0, {}}}});
    };
    auto lo = renderWith(0.0f);
    auto hi = renderWith(1.0f);
    // Cutoff at minimum must be measurably darker (less high-frequency energy).
    double hiFreqLo = 0.0, hiFreqHi = 0.0;
    for (size_t i = 4097; i < lo.l.size(); ++i) {
        hiFreqLo += (lo.l[i] - lo.l[i - 1]) * (lo.l[i] - lo.l[i - 1]);
        hiFreqHi += (hi.l[i] - hi.l[i - 1]) * (hi.l[i] - hi.l[i - 1]);
    }
    ZERO_CHECK(hiFreqHi > hiFreqLo * 1.5);
}

ZERO_TEST(Felucca, DecayControlIsAudible) {
    // Same held note, SUS at zero. DEC maps like ATK/REL (higher = longer):
    // DEC=0 reaches sustain in about one 32-frame block (silent late in the
    // render), DEC=1 (127) takes 509 blocks and is still sounding.
    auto renderDec = [](float dec) {
        auto e = makeEngine("analog");
        tunePatch(*e);
        e->setParameter(SUS, 0.0f);
        e->setParameter(DEC, dec);
        return renderPort(*e, 256, 16384,
                          {{0, MidiEvent{MidiEventType::NoteOn, 0, 60, 110, 0, 0, {}}}});
    };
    auto fast = renderDec(0.0f);
    auto slow = renderDec(1.0f);
    double lateSlow = 0.0, lateFast = 0.0;
    for (size_t i = 8192; i < slow.l.size(); ++i) {
        lateSlow += slow.l[i] * slow.l[i];
        lateFast += fast.l[i] * fast.l[i];
    }
    ZERO_CHECK(lateSlow > lateFast * 100.0);
    // And the two settings must not render identically.
    double diff = 0.0;
    for (size_t i = 0; i < slow.l.size(); ++i) diff += std::fabs(slow.l[i] - fast.l[i]);
    ZERO_CHECK(diff > 1e-2);
}

ZERO_TEST(Felucca, PresetRoundTripAndEngineValidation) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const char* id : {"analog", "phase"}) {
        auto e = EngineRegistry::instance().create(id);
        e->initialize(44100.0, 256);
        Preset p;
        p.name = std::string(id) + " test";
        p.engineId = id;
        for (const auto& d : e->parameterDescriptors()) p.parameters[d.id] = e->getParameter(d.id);
        std::string text = presetToJson(p);
        Preset q;
        std::string err;
        ZERO_CHECK(presetFromJson(text, q, err));
        ZERO_CHECK(q.engineId == id);
        // Engine-id mismatch is refused.
        auto other = EngineRegistry::instance().create(std::string(id) == "analog" ? "phase" : "analog");
        other->initialize(44100.0, 256);
        ZERO_CHECK(!loadPresetIntoEngine(text, *other, err));
        ZERO_CHECK(loadPresetIntoEngine(text, *e, err));
    }
}

ZERO_TEST(Felucca, PortBankPresetsRenderAndRelease) {
    struct Entry { const char* engine; const char* file; int note; };
    const Entry bank[] = {
        {"analog", "analog/warm_stab.json", 57},
        {"analog", "analog/pwm_brass.json", 60},
        {"analog", "analog/sync_bass.json", 36},
        {"phase", "phase/glass_keys.json", 64},
        {"phase", "phase/moving_lead.json", 72},
        {"phase", "phase/metal_stab.json", 55},
    };
    for (const auto& b : bank) {
        std::ifstream f(std::string(ZERO_PRESETS_DIR) + "/" + b.file);
        std::ostringstream ss;
        ss << f.rdbuf();
        Preset p;
        std::string err;
        ZERO_CHECK(presetFromJson(ss.str(), p, err));
        ZERO_CHECK(p.engineId == b.engine);
        auto e = makeEngine(b.engine);
        ZERO_CHECK(loadPresetIntoEngine(ss.str(), *e, err));
        auto r = renderPort(*e, 256, 16384,
                            {{0, MidiEvent{MidiEventType::NoteOn, 0, static_cast<std::uint8_t>(b.note),
                                           115, 0, 0, {}}}});
        if (r.energy <= 1e-3) std::printf("  %s silent!\n", b.file);
        ZERO_CHECK(r.energy > 1e-3);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) < 4.0f);
        }
    }
}
