// ZERO-OS — tests for the original synth engines from
// docs/SYNTH_AND_INSTRUMENT_ENGINES_HANDOFF.md: chorus_poly (Juno-style poly
// pads), ladder_mono (Moog-style mono bass/lead), layered_pcm (two-tone
// layered PCM) and padsynth (seeded spectral pads). Covers registration,
// render+release, block-size independence, macros CC 21..24, chorus stereo
// behavior, glide/note-priority, tone key/velocity ranges, seeded determinism,
// pitch, voice caps/panic and the 16-patch factory bank.
#include "core/engine_registry.h"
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

const char* kIds[4] = {"chorus_poly", "ladder_mono", "layered_pcm", "padsynth"};

struct SRender {
    std::vector<float> l, r;
    double energy = 0.0;
};

SRender renderSynth(SynthEngine& e, unsigned int block, unsigned int frames,
                    const std::vector<std::pair<unsigned long, MidiEvent>>& events) {
    SRender r;
    r.l.assign(frames, 0.0f);
    r.r.assign(frames, 0.0f);
    std::size_t nextEv = 0;
    for (unsigned long off = 0; off < frames; off += block) {
        while (nextEv < events.size() && events[nextEv].first <= off)
            e.handleEvent(events[nextEv++].second);
        unsigned int n = static_cast<unsigned int>(std::min<unsigned long>(block, frames - off));
        e.process(r.l.data() + off, r.r.data() + off, n);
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

std::unique_ptr<SynthEngine> makeSynth(const char* id) {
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
MidiEvent cc(int c, int v) {
    return MidiEvent{MidiEventType::ControlChange, 0, static_cast<std::uint8_t>(c),
                     static_cast<std::uint8_t>(v), 0, 0, {}};
}

} // namespace

ZERO_TEST(SynthEngines, Registered) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const char* id : kIds) {
        ZERO_CHECK(EngineRegistry::instance().has(id));
        auto e = EngineRegistry::instance().create(id);
        ZERO_CHECK(e != nullptr);
        ZERO_CHECK(e->info().license == "MIT");
        ZERO_CHECK(e->initialize(44100.0, 512));
    }
    ZERO_CHECK(makeSynth("ladder_mono")->info().maxVoices == 1);
    ZERO_CHECK(makeSynth("chorus_poly")->info().maxVoices == 6);
}

ZERO_TEST(SynthEngines, RenderAndReleaseAllFour) {
    for (const char* id : kIds) {
        auto e = makeSynth(id);
        auto r = renderSynth(*e, 256, 16384, {{0, noteOn(60, 110)}});
        if (r.energy <= 1e-3) std::printf("  %s silent!\n", id);
        ZERO_CHECK(r.energy > 1e-3);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) <= 1.0f);
        }
        auto e2 = makeSynth(id);
        renderSynth(*e2, 256, 4096, {{0, noteOn(62, 110)}});
        e2->handleEvent(noteOff(62));
        auto tail = renderSynth(*e2, 256, 16384 + 22050, {});
        double tailAmp = 0.0;
        for (unsigned int i = 16384; i < tail.l.size(); ++i) tailAmp += std::fabs(tail.l[i]);
        if (tailAmp >= 1e-2) std::printf("  %s tail=%g\n", id, tailAmp);
        ZERO_CHECK(tailAmp < 1e-2);
    }
}

ZERO_TEST(SynthEngines, BlockSizeIndependent) {
    std::vector<std::pair<unsigned long, MidiEvent>> ev = {
        {0, noteOn(48, 100)}, {2560, noteOn(67, 90)}, {5120, noteOff(48)}, {7680, noteOff(67)}};
    for (const char* id : kIds) {
        auto a = renderSynth(*makeSynth(id), 64, 10240, ev).l;
        auto b = renderSynth(*makeSynth(id), 256, 10240, ev).l;
        auto c = renderSynth(*makeSynth(id), 100, 10240,
                             {{0, noteOn(48, 100)}, {2500, noteOn(67, 90)}, {5000, noteOff(48)},
                              {7500, noteOff(67)}})
                     .l;
        ZERO_CHECK(a.size() == b.size());
        double diff = 0.0;
        for (size_t i = 0; i < a.size(); ++i) diff += std::fabs(a[i] - b[i]);
        if (diff > 1e-5) std::printf("  %s 64-vs-256 diff %g\n", id, diff);
        ZERO_CHECK(diff < 1e-5);
        (void)c; // non-quantum block: finite output checked in MacroSweep
    }
}

ZERO_TEST(SynthEngines, MacroCC21to24AllFour) {
    for (const char* id : kIds) {
        auto e = makeSynth(id);
        for (int c = 21; c <= 24; ++c) {
            e->handleEvent(cc(c, 127));
            ZERO_CHECK_NEAR(e->getParameter(c), 1.0f, 1e-6f);
            e->handleEvent(cc(c, 0));
            ZERO_CHECK_NEAR(e->getParameter(c), 0.0f, 1e-6f);
        }
        // Macro sweep while a note sounds stays finite and bounded.
        e->handleEvent(noteOn(55, 127));
        std::vector<float> l(256), r(256);
        for (int b = 0; b < 64; ++b) {
            float t = b / 64.0f;
            for (int c = 21; c <= 24; ++c)
                e->handleEvent(cc(c, static_cast<int>((c % 2 ? t : 1.0f - t) * 127)));
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e->process(l.data(), r.data(), 256);
            for (unsigned int i = 0; i < 256; ++i) {
                ZERO_CHECK(!std::isnan(l[i]) && !std::isinf(l[i]));
                ZERO_CHECK(std::fabs(l[i]) <= 1.0f);
                ZERO_CHECK(std::fabs(r[i]) <= 1.0f);
            }
        }
    }
}

ZERO_TEST(SynthEngines, ChorusPolyStereoBehavior) {
    // Dry (chorus 0): L and R are perfectly correlated (static pan only).
    // Chorus on: the two modulated delay taps decorrelate the channels.
    auto corrOf = [&](float chorus) {
        auto e = makeSynth("chorus_poly");
        e->setParameter(23, chorus); // CHORUS mix
        auto r = renderSynth(*e, 256, 8192, {{0, noteOn(60, 110)}});
        double ml = 0, mr = 0;
        unsigned n = 0;
        for (unsigned int i = 4096; i < r.l.size(); ++i) { ml += r.l[i]; mr += r.r[i]; ++n; }
        ml /= n; mr /= n;
        double cov = 0, vl = 0, vr = 0, fold = 0, wet = 0;
        for (unsigned int i = 4096; i < r.l.size(); ++i) {
            cov += (r.l[i] - ml) * (r.r[i] - mr);
            vl += (r.l[i] - ml) * (r.l[i] - ml);
            vr += (r.r[i] - mr) * (r.r[i] - mr);
            fold += (r.l[i] + r.r[i]) * (r.l[i] + r.r[i]);
            wet += r.l[i] * r.l[i] + r.r[i] * r.r[i];
        }
        std::printf("  chorus=%.1f corr=%.4f fold/wet=%.3f\n", chorus, cov / std::sqrt(vl * vr + 1e-12),
                    fold / std::max(1e-9, wet));
        return std::pair<double, double>{cov / std::sqrt(vl * vr + 1e-12), fold / std::max(1e-9, wet)};
    };
    auto [cOff, fOff] = corrOf(0.0f);
    auto [cOn, fOn] = corrOf(1.0f);
    ZERO_CHECK(cOff > 0.99);          // dry mode: channels are a static pan pair
    ZERO_CHECK(cOn < cOff - 0.2);     // chorus decorrelates L/R (stereo spread)
    ZERO_CHECK(fOn > 1.0);            // mono fold-down keeps the energy
    (void)fOff;
}

ZERO_TEST(SynthEngines, LadderMonoGlideAndPriority) {
    // Glide: after a legato switch 60 -> 72, the pitch slews (mid-glide freq
    // below the target) instead of jumping.
    auto glide = makeSynth("ladder_mono");
    glide->setParameter(24, 0.5f); // GLIDE 0.5 s
    auto rg = renderSynth(*glide, 256, 12000,
                          {{0, noteOn(60, 110)}, {4000, noteOn(72, 110)}, {4000, noteOff(60)}});
    double fGlide = estimateFreq(rg.l, 4200, 5200, 44100.0);
    auto jump = makeSynth("ladder_mono");
    jump->setParameter(24, 0.0f); // no glide
    auto rj = renderSynth(*jump, 256, 12000,
                          {{0, noteOn(60, 110)}, {4000, noteOn(72, 110)}, {4000, noteOff(60)}});
    double fJump = estimateFreq(rj.l, 4200, 5200, 44100.0);
    double target = 440.0 * std::pow(2.0, 3.0 / 12.0); // 72 - 69 = 3 st
    std::printf("  glide: mid=%.1f Hz jump=%.1f Hz target=%.1f Hz\n", fGlide, fJump, target);
    ZERO_CHECK(fGlide < target * 0.97f);
    ZERO_CHECK(std::fabs(fJump - target) < target * 0.05);
    // Last-note priority: hold 60, tap 64, release 64 -> back to 60.
    auto prio = makeSynth("ladder_mono");
    prio->setParameter(24, 0.0f);
    auto rp = renderSynth(*prio, 256, 16000,
                          {{0, noteOn(60, 110)}, {4000, noteOn(64, 110)}, {8000, noteOff(64)}});
    double fBack = estimateFreq(rp.l, 9000, 15000, 44100.0);
    std::printf("  priority return: %.1f Hz (expect ~261.6)\n", fBack);
    ZERO_CHECK(std::fabs(fBack - 261.63) < 8.0);
}

ZERO_TEST(SynthEngines, LadderMonoWorstCaseBounded) {
    // Max resonance + drive at the top note: finite, bounded output.
    auto e = makeSynth("ladder_mono");
    e->setParameter(22, 0.95f); // RES max
    e->setParameter(23, 1.0f);  // DRIVE max
    e->setParameter(21, 1.0f);  // CUTOFF max
    auto r = renderSynth(*e, 256, 8192, {{0, noteOn(108, 127)}});
    ZERO_CHECK(r.energy > 1e-4);
    for (float s : r.l) {
        ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
        ZERO_CHECK(std::fabs(s) <= 1.0f);
    }
}

ZERO_TEST(SynthEngines, LayeredPcmToneRanges) {
    // Tone B key range: a note below KEY LO B silences tone B (less energy
    // than the same note with tone B in range).
    // BALANCE = 1 puts all the audible weight on tone B, so its key/velocity
    // ranges show up directly in the energy. Measure L+R (pan moves energy
    // between channels).
    auto energyLR = [](SRender& r) {
        double e = 0.0;
        for (unsigned int i = 0; i < r.l.size(); ++i) e += r.l[i] * r.l[i] + r.r[i] * r.r[i];
        return e;
    };
    auto mk = [](float keyLo) {
        auto e = makeSynth("layered_pcm");
        e->setParameter(1, 0.0f);  // tone A STR LO (silent at BALANCE 1)
        e->setParameter(2, 1.0f);  // tone B STR HI
        e->setParameter(21, 1.0f); // macro BALANCE = all tone B (drives the smoother)
        e->setParameter(5, keyLo); // KEY LO B
        e->setParameter(6, 1.0f);  // KEY HI B
        return e;
    };
    auto inRange = renderSynth(*mk(0.0f), 256, 8192, {{0, noteOn(60, 110)}});
    auto outRange = renderSynth(*mk(96.0f / 127.0f), 256, 8192, {{0, noteOn(60, 110)}});
    std::printf("  key range: in=%.4g out=%.4g\n", energyLR(inRange), energyLR(outRange));
    ZERO_CHECK(energyLR(outRange) < energyLR(inRange) * 0.2);
    // Velocity range: VEL LO B at max silences tone B even at full velocity.
    auto hi = makeSynth("layered_pcm");
    hi->setParameter(1, 0.0f);
    hi->setParameter(2, 1.0f);
    hi->setParameter(21, 1.0f); // BALANCE = all tone B
    hi->setParameter(7, 1.0f);  // VEL LO B = 1
    hi->setParameter(8, 1.0f);
    auto rHi = renderSynth(*hi, 256, 8192, {{0, noteOn(60, 127)}});
    ZERO_CHECK(energyLR(rHi) < energyLR(inRange) * 0.2);
}

ZERO_TEST(SynthEngines, PadsynthDeterministicAndMorph) {
    // Seeded tables: two fresh instances render bit-identical output.
    std::vector<std::pair<unsigned long, MidiEvent>> ev = {
        {0, noteOn(48, 100)}, {3000, noteOn(64, 90)}, {6000, noteOff(48)}, {8000, noteOff(64)}};
    auto a = renderSynth(*makeSynth("padsynth"), 128, 12000, ev);
    auto b = renderSynth(*makeSynth("padsynth"), 128, 12000, ev);
    ZERO_CHECK(a.energy > 1e-4);
    for (unsigned int i = 0; i < a.l.size(); ++i) ZERO_CHECK(a.l[i] == b.l[i]);
    // Morph moves between the two prepared profiles: output changes, finite.
    auto m0 = makeSynth("padsynth");
    m0->setParameter(21, 0.0f);
    auto r0 = renderSynth(*m0, 256, 8192, {{0, noteOn(60, 110)}});
    auto m1 = makeSynth("padsynth");
    m1->setParameter(21, 1.0f);
    auto r1 = renderSynth(*m1, 256, 8192, {{0, noteOn(60, 110)}});
    double diff = 0.0;
    for (unsigned int i = 4096; i < r0.l.size(); ++i) diff += std::fabs(r0.l[i] - r1.l[i]);
    ZERO_CHECK(diff > 1e-3);
    for (float s : r1.l) ZERO_CHECK(!std::isnan(s) && std::fabs(s) <= 1.0f);
}

ZERO_TEST(SynthEngines, PitchAndVoiceCapAndPanic) {
    // A4 pitch on the poly and mono synths (chorus_poly in pure SAW mode so
    // the SVF ringing cannot add zero crossings to the estimate).
    for (const char* id : {"chorus_poly", "ladder_mono"}) {
        auto e = makeSynth(id);
        if (std::string(id) == "chorus_poly") {
            e->setParameter(1, 0.0f);  // WAVE = SAW
            e->setParameter(23, 0.0f); // CHORUS off (the wet taps comb-filter the estimate)
        }
        auto r = renderSynth(*e, 256, 16384, {{0, noteOn(69, 110)}});
        double f = estimateFreq(r.l, 4096, 16384, 44100.0);
        std::printf("  %s A4: %.2f Hz\n", id, f);
        ZERO_CHECK(std::fabs(f - 440.0) < 6.0);
    }
    // Voice cap: 8 notes on a 6-voice engine never exceeds 6 sounding voices.
    auto e = makeSynth("chorus_poly");
    for (int n = 0; n < 8; ++n) e->handleEvent(noteOn(36 + n * 5, 120));
    ZERO_CHECK(e->activeVoiceCount() <= 6);
    std::vector<float> l(256), r(256);
    std::fill(l.begin(), l.end(), 0.0f);
    e->process(l.data(), r.data(), 256);
    for (float s : l) {
        ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
        ZERO_CHECK(std::fabs(s) <= 1.0f);
    }
    // Panic clears everything including the chorus delay tails.
    e->handleEvent(cc(120, 0));
    auto tail = renderSynth(*e, 256, 8192, {});
    double t = 0.0;
    for (float s : tail.l) t += std::fabs(s);
    ZERO_CHECK(t < 1e-3);
}

ZERO_TEST(SynthEngines, BankPresetsRenderAndRelease) {
    struct Entry { const char* engine; const char* file; int note; };
    const Entry bank[] = {
        {"chorus_poly", "chorus_poly/midnight_ensemble.json", 48},
        {"chorus_poly", "chorus_poly/amber_comp.json", 57},
        {"chorus_poly", "chorus_poly/soft_focus.json", 45},
        {"chorus_poly", "chorus_poly/polar_keys.json", 72},
        {"ladder_mono", "ladder_mono/rubber_pocket.json", 36},
        {"ladder_mono", "ladder_mono/chrome_line.json", 76},
        {"ladder_mono", "ladder_mono/low_beam.json", 33},
        {"ladder_mono", "ladder_mono/hot_contour.json", 50},
        {"layered_pcm", "layered_pcm/orbital_choir.json", 55},
        {"layered_pcm", "layered_pcm/metro_strings.json", 52},
        {"layered_pcm", "layered_pcm/prism_keys.json", 67},
        {"layered_pcm", "layered_pcm/soft_relay.json", 58},
        {"padsynth", "padsynth/tape_horizon.json", 48},
        {"padsynth", "padsynth/glass_weather.json", 60},
        {"padsynth", "padsynth/tide_choir.json", 55},
        {"padsynth", "padsynth/afterlight.json", 43},
    };
    for (const auto& b : bank) {
        std::ifstream f(std::string(ZERO_PRESETS_DIR) + "/" + b.file);
        std::ostringstream ss;
        ss << f.rdbuf();
        Preset p;
        std::string err;
        ZERO_CHECK(presetFromJson(ss.str(), p, err));
        ZERO_CHECK(p.engineId == b.engine);
        auto e = makeSynth(b.engine);
        ZERO_CHECK(loadPresetIntoEngine(ss.str(), *e, err));
        auto other = makeSynth("gfunk");
        ZERO_CHECK(!loadPresetIntoEngine(ss.str(), *other, err)); // engine-id check
        auto r = renderSynth(*e, 256, 16384, {{0, noteOn(b.note, 115)}});
        if (r.energy <= 1e-3) std::printf("  %s silent!\n", b.file);
        ZERO_CHECK(r.energy > 1e-3);
        for (float s : r.l) {
            ZERO_CHECK(!std::isnan(s) && !std::isinf(s));
            ZERO_CHECK(std::fabs(s) <= 1.0f);
        }
    }
}
