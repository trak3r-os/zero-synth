// ZERO-OS — tests for the drum kit engine (docs/FM1_ENGINE_EXPANSION_HANDOFF.md
// §2, drum): kick/snare/hat all sound, velocity drives level, one-shot
// decay, panic, bounded busy pattern, block-size independence, macro
// aliases and factory presets.
#include "core/engine_registry.h"
#include "engines/drum_engine.h"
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

std::unique_ptr<SynthEngine> makeDrum() {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create("drum");
    if (e) e->initialize(44100.0, 256);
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

ZERO_TEST(Drum, RegistrationAndKitSounds) {
    EngineRegistry::instance().registerBuiltinEngines();
    ZERO_CHECK(EngineRegistry::instance().has("drum"));
    auto e = makeDrum();
    ZERO_CHECK(e != nullptr);
    ZERO_CHECK(e->info().category == EngineCategory::Drums);
    e->setParameter(drum_param::kDecay, 0.95f); // fast decay for the one-shot check
    // kick (36) decays to silence; snare/hat keep a long noise-shell tail by
    // design (DaisySP SVF ring), so check they decay well below the strike.
    for (int note : {36, 38, 42}) {
        auto x = render(*e, 44100, 128, note);
        const float strike = peakOf(x, 0, 8000);
        ZERO_CHECK(strike > 1e-3f);
        const float tail = peakOf(x, 40000, x.size());
        if (note == 36) ZERO_CHECK(tail < 5e-3f);
        else ZERO_CHECK(tail < strike * 0.1f);
    }
}

ZERO_TEST(Drum, VelocityDrivesLevel) {
    auto soft = makeDrum();
    auto hard = makeDrum();
    auto xs = render(*soft, 8192, 128, 36, 0.2f);
    auto xh = render(*hard, 8192, 128, 36, 1.0f);
    ZERO_CHECK(peakOf(xh, 0, 4000) > peakOf(xs, 0, 4000) * 1.5f);
}

ZERO_TEST(Drum, PanicAndReaping) {
    auto e = makeDrum();
    e->noteOn(36, 1.0f);
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 5; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    e->reset();
    std::fill(l.begin(), l.end(), 0.0f);
    e->process(l.data(), r.data(), 128);
    ZERO_CHECK(peakOf(l, 0, l.size()) < 1e-6f);
    // voices reap after the one-shot decays (fast decay set)
    e->setParameter(drum_param::kDecay, 0.95f);
    render(*e, 132300, 128, 36); // 3 s kick: one-shot falls under the reaping floor
    for (int i = 0; i < 40; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    ZERO_CHECK(e->activeVoiceCount() == 0);
}

ZERO_TEST(Drum, BusyPatternBounded) {
    auto e = makeDrum();
    std::vector<float> l(256), r(256);
    float peak = 0.0f;
    const int seq[] = {36, 42, 38, 42, 36, 42, 38, 44};
    for (int rep = 0; rep < 8; ++rep)
        for (int n : seq) {
            e->noteOn(n, 1.0f);
            for (int b = 0; b < 8; ++b) {
                std::fill(l.begin(), l.end(), 0.0f);
                std::fill(r.begin(), r.end(), 0.0f);
                e->process(l.data(), r.data(), 256);
                for (float s : l) peak = std::max(peak, std::fabs(s));
            }
        }
    ZERO_CHECK(peak > 1e-3f && peak <= 1.0f);
}

ZERO_TEST(Drum, BlockSizeIndependence) {
    auto e1 = makeDrum();
    auto e2 = makeDrum();
    auto x1 = render(*e1, 256, 256, 36);
    auto x2 = render(*e2, 256, 32, 36);
    for (size_t i = 0; i < x1.size(); ++i) ZERO_CHECK_NEAR(x1[i], x2[i], 1e-6f);
}

ZERO_TEST(Drum, MacroAliasesTrackCanonicalParams) {
    auto e = makeDrum();
    e->setParameter(drum_param::kMacroDecay, 0.25f); // macro 23
    ZERO_CHECK_NEAR(e->getParameter(drum_param::kDecay), 0.25f, 1e-6f);
    e->setParameter(drum_param::kDecay, 0.75f);
    ZERO_CHECK_NEAR(e->getParameter(drum_param::kMacroDecay), 0.75f, 1e-6f);
}

ZERO_TEST(Drum, FactoryPresetsLoadAndRender) {
    const char* names[] = {"punchy_kit", "deep_kick", "tight_hat"};
    for (const char* n : names) {
        const std::string path = std::string(ZERO_PRESETS_DIR) + "/drum/" + n + ".json";
        const std::string text = readFile(path);
        ZERO_CHECK(!text.empty());
        auto e = makeDrum();
        std::string err;
        ZERO_CHECK(loadPresetIntoEngine(text, *e, err));
        auto x = render(*e, 22050, 128, 36);
        ZERO_CHECK(peakOf(x, 0, 8000) > 1e-3f);
    }
}
