// ZERO-OS — tests for the Plaits-model engine (docs/FM1_ENGINE_EXPANSION_HANDOFF.md
// §2, Windsynth/GATOR models): registration, all three models sound, pitch
// ratio, note-off release, panic, two-instance isolation, block-size
// independence, bounded chord, macro aliases and factory presets.
#include "core/engine_registry.h"
#include "engines/plaits_engine.h"
#include "presets/preset.h"
#include "stmlib/utils/random.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace zero;

namespace {

std::unique_ptr<SynthEngine> makePlaits(int model = 0) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create("plaits");
    if (e) {
        e->initialize(44100.0, 256);
        e->setParameter(plaits_param::kModel, model / 2.0f);
    }
    return e;
}

std::vector<float> render(SynthEngine& e, unsigned int frames, unsigned int block, int note = -1,
                          float vel = 1.0f) {
    std::vector<float> out(frames, 0.0f);
    if (note >= 0) e.noteOn(note, vel);
    std::vector<float> l(block), r(block);
    for (unsigned int off = 0; off < frames; off += block) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e.process(l.data(), r.data(), block);
        for (unsigned int i = 0; i < block && off + i < frames; ++i) out[off + i] = l[i];
    }
    return out;
}

double autocorrFreq(const std::vector<float>& x, unsigned int start, unsigned int len) {
    const int minLag = 44100 / 1000, maxLag = 44100 / 80;
    std::vector<double> score(maxLag + 1, 0.0);
    double best = 0.0;
    for (int lag = minLag; lag <= maxLag; ++lag) {
        double s = 0.0;
        for (unsigned int i = 0; i < len && start + i + lag < x.size(); ++i)
            s += x[start + i] * x[start + i + lag];
        score[lag] = s;
        if (s > best) best = s;
    }
    for (int lag = minLag; lag <= maxLag; ++lag)
        if (score[lag] >= 0.9 * best) return 44100.0 / lag;
    return 0.0;
}

float peakOf(const std::vector<float>& x, unsigned int start, unsigned int end) {
    float p = 0.0f;
    for (unsigned int i = start; i < end && i < x.size(); ++i) p = std::max(p, std::fabs(x[i]));
    return p;
}

std::string readFile(const std::string& path) {
    std::ifstream f(path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

ZERO_TEST(Plaits, RegistrationAndModelsSound) {
    EngineRegistry::instance().registerBuiltinEngines();
    ZERO_CHECK(EngineRegistry::instance().has("plaits"));
    for (int m = 0; m < 3; ++m) {
        auto e = makePlaits(m);
        ZERO_CHECK(e != nullptr);
        auto x = render(*e, 22050, 128, 60);
        ZERO_CHECK(peakOf(x, 2000, x.size()) > 1e-3f);
    }
    auto e2 = EngineRegistry::instance().create("plaits");
    ZERO_CHECK(!e2->initialize(48000.0, 256)); // 44.1 kHz only
}

ZERO_TEST(Plaits, StringPitchOctaveRatio) {
    auto e = makePlaits(0); // STRING
    auto x69 = render(*e, 22050, 128, 69);
    const double f69 = autocorrFreq(x69, 2000, 8192);
    auto e2 = makePlaits(0);
    auto x81 = render(*e2, 22050, 128, 81);
    const double f81 = autocorrFreq(x81, 2000, 8192);
    ZERO_CHECK(f69 > 300.0 && f69 < 600.0);
    ZERO_CHECK_NEAR(f81 / f69, 2.0, 0.08);
}

ZERO_TEST(Plaits, NoteOffReleaseAndPanic) {
    auto e = makePlaits(2); // PARTICLE: sustained, our envelope releases it
    e->noteOn(60, 1.0f);
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 10; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    e->noteOff(60);
    auto tail = render(*e, 44100, 128);
    ZERO_CHECK(peakOf(tail, 40000, tail.size()) < 5e-3f);
    e->noteOn(60, 1.0f);
    for (int i = 0; i < 5; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    e->reset();
    std::fill(l.begin(), l.end(), 0.0f);
    e->process(l.data(), r.data(), 128);
    ZERO_CHECK(peakOf(l, 0, l.size()) < 1e-6f);
}

ZERO_TEST(Plaits, TwoInstancesIndependent) {
    auto a = makePlaits(0);
    auto b = makePlaits(1);
    a->setParameter(plaits_param::kTimbre, 0.1f);
    b->setParameter(plaits_param::kTimbre, 0.9f);
    auto xa = render(*a, 22050, 128, 60);
    auto xb = render(*b, 22050, 128, 60);
    ZERO_CHECK(peakOf(xa, 2000, 20000) > 1e-3f && peakOf(xb, 2000, 20000) > 1e-3f);
    ZERO_CHECK(peakOf(xa, 2000, 20000) != peakOf(xb, 2000, 20000));
}

ZERO_TEST(Plaits, BlockSizeIndependence) {
    // The string exciter draws from stmlib's global RNG; reseed so both
    // instances are deterministic, then one 240-frame call must equal
    // twenty 12-frame calls.
    auto e1 = makePlaits(0);
    auto e2 = makePlaits(0);
    stmlib::Random::Seed(1234);
    auto x1 = render(*e1, 240, 240, 69);
    stmlib::Random::Seed(1234);
    auto x2 = render(*e2, 240, 12, 69);
    for (size_t i = 0; i < x1.size(); ++i) ZERO_CHECK_NEAR(x1[i], x2[i], 1e-6f);
}

ZERO_TEST(Plaits, MaxChordBounded) {
    auto e = makePlaits(1);
    for (int n = 60; n < 66; ++n) e->noteOn(n, 1.0f);
    auto x = render(*e, 22050, 128);
    const float p = peakOf(x, 0, x.size());
    ZERO_CHECK(p > 1e-3f && p <= 1.0f);
}

ZERO_TEST(Plaits, MacroAliasesTrackCanonicalParams) {
    auto e = makePlaits(0);
    e->setParameter(plaits_param::kMacroTimbre, 0.3f); // macro 21
    ZERO_CHECK_NEAR(e->getParameter(plaits_param::kTimbre), 0.3f, 1e-6f);
    e->setParameter(plaits_param::kTimbre, 0.8f);
    ZERO_CHECK_NEAR(e->getParameter(plaits_param::kMacroTimbre), 0.8f, 1e-6f);
}

ZERO_TEST(Plaits, FactoryPresetsLoadAndRender) {
    const char* names[] = {"string_pluck", "modal_bell", "particle_cloud"};
    for (const char* n : names) {
        const std::string path = std::string(ZERO_PRESETS_DIR) + "/plaits/" + n + ".json";
        const std::string text = readFile(path);
        ZERO_CHECK(!text.empty());
        auto e = makePlaits();
        std::string err;
        ZERO_CHECK(loadPresetIntoEngine(text, *e, err));
        auto x = render(*e, 22050, 128, 60);
        ZERO_CHECK(peakOf(x, 2000, x.size()) > 1e-3f);
    }
}
