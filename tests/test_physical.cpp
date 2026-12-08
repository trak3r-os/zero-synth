// ZERO-OS — tests for the physical-modeling engine
// (docs/FM1_NEXT_PORTS_HANDOFF.md §3): registration, pitch via
// autocorrelation, strike-to-silence, velocity-to-timbre, decay extremes,
// fast retrigger, panic, two-instance isolation, block-size independence,
// bounded chord, macro aliases and the factory presets.
#include "core/engine_registry.h"
#include "engines/physical_engine.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace zero;

namespace {

std::unique_ptr<SynthEngine> makePhys(int model = 0) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create("physical");
    if (e) {
        e->initialize(44100.0, 256);
        if (model) e->setParameter(phys_param::kModel, model / 2.0f);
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

// Dominant period via autocorrelation over [start, start+len): the smallest
// lag whose score reaches 90% of the maximum (avoids locking onto integer
// multiples of the true period on decaying signals).
double autocorrFreq(const std::vector<float>& x, unsigned int start, unsigned int len) {
    const int minLag = 44100 / 1000, maxLag = 44100 / 80; // 80..1000 Hz: f0 lives here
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

ZERO_TEST(Physical, RegistrationAndModels) {
    EngineRegistry::instance().registerBuiltinEngines();
    ZERO_CHECK(EngineRegistry::instance().has("physical"));
    auto e = makePhys();
    ZERO_CHECK(e != nullptr);
    ZERO_CHECK(e->info().category == EngineCategory::Physical);
    ZERO_CHECK(e->info().maxVoices == 6);
    for (int m = 0; m < 3; ++m) {
        auto em = makePhys(m);
        ZERO_CHECK(em != nullptr);
        auto x = render(*em, 22050, 128, 60);
        ZERO_CHECK(peakOf(x, 2000, x.size()) > 1e-3f); // each model sounds
    }
    auto e2 = EngineRegistry::instance().create("physical");
    ZERO_CHECK(!e2->initialize(48000.0, 256)); // 44.1 kHz only
}

ZERO_TEST(Physical, PitchFollowsNote) {
    // Autocorrelation on a low-structure modal bar; an octave up must double
    // the measured frequency (robust to the bar's slight stiffness sharpness).
    auto e = makePhys(0);
    e->setParameter(phys_param::kStructure, 0.0f);
    e->setParameter(phys_param::kBrightness, 0.15f);
    auto x69 = render(*e, 22050, 128, 69);
    const double f69 = autocorrFreq(x69, 4410, 8192);
    // The bar's NthHarmonicCompensation detunes f0 up to land the 3rd mode on
    // the harmonic series, so allow a wide absolute window; the octave ratio
    // below is the real invariant.
    ZERO_CHECK_NEAR(f69, 440.0, 440.0 * 0.12);
    auto e2 = makePhys(0);
    e2->setParameter(phys_param::kStructure, 0.0f);
    e2->setParameter(phys_param::kBrightness, 0.15f);
    auto x81 = render(*e2, 22050, 128, 81);
    const double f81 = autocorrFreq(x81, 4410, 8192);
    ZERO_CHECK_NEAR(f81 / f69, 2.0, 0.06);
}

ZERO_TEST(Physical, StrikeToSilenceAndVoiceReaping) {
    auto e = makePhys(0);
    e->setParameter(phys_param::kDecay, 1.0f); // fastest decay
    auto x = render(*e, 88200, 128, 60); // 2 s struck, no pedal
    ZERO_CHECK(peakOf(x, 2000, 20000) > 1e-3f); // the strike sounds
    ZERO_CHECK(peakOf(x, 80000, x.size()) < 1e-3f); // then rings out
    // The bridge reaps the voice once below the floor.
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 40; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    ZERO_CHECK(e->activeVoiceCount() == 0);
}

ZERO_TEST(Physical, VelocityToTimbre) {
    auto soft = makePhys(0);
    auto hard = makePhys(0);
    soft->setParameter(phys_param::kAccent, 0.0f); // velocity drives the accent alone
    hard->setParameter(phys_param::kAccent, 0.0f);
    auto xs = render(*soft, 22050, 128, 60, 0.15f);
    auto xh = render(*hard, 22050, 128, 60, 1.0f);
    // A hard strike is louder and brighter (more high-frequency energy).
    const float ps = peakOf(xs, 2000, 20000), ph = peakOf(xh, 2000, 20000);
    ZERO_CHECK(ph > ps * 1.2f);
    auto hf = [](const std::vector<float>& x) {
        double e = 0.0;
        for (unsigned int i = 4410; i + 1 < 20000; ++i) {
            const double d = x[i + 1] - x[i];
            e += d * d;
        }
        return e;
    };
    ZERO_CHECK(hf(xh) > hf(xs));
}

ZERO_TEST(Physical, DecayExtremesBounded) {
    // DECAY 0 (longest ring) still decays and stays bounded; DECAY 1 is short.
    auto e = makePhys(0);
    e->setParameter(phys_param::kDecay, 0.0f);
    auto x = render(*e, 44100, 128, 60);
    float peak = peakOf(x, 0, x.size());
    ZERO_CHECK(peak > 1e-3f && peak <= 1.0f);
    auto e2 = makePhys(0);
    e2->setParameter(phys_param::kDecay, 1.0f);
    auto x2 = render(*e2, 44100, 128, 60);
    ZERO_CHECK(peakOf(x2, 40000, x2.size()) < peakOf(x, 40000, x.size()));
}

ZERO_TEST(Physical, FastRetriggerAndPanic) {
    auto e = makePhys(0);
    for (int i = 0; i < 8; ++i) e->noteOn(60 + (i % 3), 1.0f);
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 10; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    ZERO_CHECK(peakOf(l, 0, l.size()) > 1e-3f);
    e->reset();
    std::fill(l.begin(), l.end(), 0.0f);
    e->process(l.data(), r.data(), 128);
    ZERO_CHECK(peakOf(l, 0, l.size()) < 1e-6f);
    ZERO_CHECK(e->activeVoiceCount() == 0);
}

ZERO_TEST(Physical, TwoInstancesIndependent) {
    auto a = makePhys(0);
    auto b = makePhys(0);
    a->setParameter(phys_param::kBrightness, 0.1f);
    b->setParameter(phys_param::kBrightness, 1.0f);
    auto xa = render(*a, 22050, 128, 60);
    auto xb = render(*b, 22050, 128, 60);
    ZERO_CHECK(peakOf(xb, 2000, 20000) != peakOf(xa, 2000, 20000));
    // Interleaved rendering keeps both sounding.
    a->noteOn(64, 1.0f);
    b->noteOn(64, 1.0f);
    std::vector<float> la(64), ra(64), lb(64), rb(64);
    for (int i = 0; i < 10; ++i) {
        std::fill(la.begin(), la.end(), 0.f); std::fill(ra.begin(), ra.end(), 0.f);
        std::fill(lb.begin(), lb.end(), 0.f); std::fill(rb.begin(), rb.end(), 0.f);
        a->process(la.data(), ra.data(), 64);
        b->process(lb.data(), rb.data(), 64);
    }
    ZERO_CHECK(peakOf(la, 0, la.size()) > 1e-3f && peakOf(lb, 0, lb.size()) > 1e-3f);
}

ZERO_TEST(Physical, BlockSizeIndependence) {
    auto e1 = makePhys(0);
    auto e2 = makePhys(0);
    auto x1 = render(*e1, 256, 256, 69);
    auto x2 = render(*e2, 256, 32, 69);
    for (size_t i = 0; i < x1.size(); ++i) ZERO_CHECK_NEAR(x1[i], x2[i], 1e-6f);
}

ZERO_TEST(Physical, MaxChordBounded) {
    auto e = makePhys(0);
    for (int n = 60; n < 66; ++n) e->noteOn(n, 1.0f);
    auto x = render(*e, 22050, 128);
    ZERO_CHECK(peakOf(x, 0, x.size()) > 1e-3f);
    ZERO_CHECK(peakOf(x, 0, x.size()) <= 1.0f);
}

ZERO_TEST(Physical, MacroAliasesTrackCanonicalParams) {
    auto e = makePhys(0);
    e->setParameter(phys_param::kMacroDecay, 0.25f); // macro 22
    ZERO_CHECK_NEAR(e->getParameter(phys_param::kDecay), 0.25f, 1e-6f);
    e->setParameter(phys_param::kDecay, 0.75f);
    ZERO_CHECK_NEAR(e->getParameter(phys_param::kMacroDecay), 0.75f, 1e-6f);
}

ZERO_TEST(Physical, FactoryPresetsLoadAndRender) {
    const char* names[] = {"modal_tine", "kalimba", "bright_mallet"};
    for (const char* n : names) {
        const std::string path = std::string(ZERO_PRESETS_DIR) + "/physical/" + n + ".json";
        const std::string text = readFile(path);
        ZERO_CHECK(!text.empty());
        auto e = makePhys();
        std::string err;
        ZERO_CHECK(loadPresetIntoEngine(text, *e, err));
        auto x = render(*e, 22050, 128, 60);
        ZERO_CHECK(peakOf(x, 2000, x.size()) > 1e-3f);
    }
}
