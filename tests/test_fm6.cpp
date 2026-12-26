// ZERO-OS — tests for the FM6 engine (docs/FM1_NEXT_PORTS_HANDOFF.md §2):
// registration with >32 descriptors and parameter ids above 65535, A440 pitch,
// pitch bend, note-off release, sustain CC64, panic, two-instance isolation,
// block-size independence, bounded output on a max chord, macro aliases and
// the factory preset files.
#include "core/engine_registry.h"
#include "engines/fm6_engine.h"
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

std::unique_ptr<SynthEngine> makeFm6() {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create("fm6");
    if (e) e->initialize(44100.0, 256);
    return e;
}

// Render `frames` total samples in blocks of `block`, applying noteOn first.
std::vector<float> renderNote(SynthEngine& e, int note, float vel, unsigned int frames,
                              unsigned int block, int bend = 0) {
    std::vector<float> out(frames, 0.0f);
    e.noteOn(note, vel);
    if (bend) {
        MidiEvent ev; ev.type = MidiEventType::PitchBend; ev.pitchBend = bend;
        e.handleEvent(ev);
    }
    std::vector<float> l(block), r(block);
    for (unsigned int off = 0; off < frames; off += block) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e.process(l.data(), r.data(), block);
        for (unsigned int i = 0; i < block && off + i < frames; ++i) out[off + i] = l[i];
    }
    return out;
}

// Dominant frequency via zero crossings over [start, end).
double measureFreq(const std::vector<float>& x, unsigned int start, unsigned int end) {
    unsigned int crossings = 0;
    for (unsigned int i = start + 1; i < end && i < x.size(); ++i)
        if ((x[i - 1] < 0.0f) != (x[i] < 0.0f)) crossings++;
    const double secs = (end - start) / 44100.0;
    return crossings / 2.0 / secs;
}

float peakOf(const std::vector<float>& x, unsigned int start) {
    float p = 0.0f;
    for (unsigned int i = start; i < x.size(); ++i) p = std::max(p, std::fabs(x[i]));
    return p;
}

std::string readFile(const std::string& path) {
    std::ifstream f(path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

ZERO_TEST(Fm6, RegistrationAndDescriptors) {
    EngineRegistry::instance().registerBuiltinEngines();
    ZERO_CHECK(EngineRegistry::instance().has("fm6"));
    auto e = makeFm6();
    ZERO_CHECK(e != nullptr);
    ZERO_CHECK(e->info().id == "fm6");
    ZERO_CHECK(e->info().maxVoices == 10);
    // More than 32 parameters, and ids above 65535 (32-bit ParameterId space).
    ZERO_CHECK(e->parameterDescriptors().size() > 32);
    ParameterId maxId = 0;
    for (const auto& d : e->parameterDescriptors()) maxId = std::max(maxId, d.id);
    ZERO_CHECK(maxId > 65535);
    // The vendored core is 44.1 kHz only.
    auto e2 = EngineRegistry::instance().create("fm6");
    ZERO_CHECK(!e2->initialize(48000.0, 256));
}

ZERO_TEST(Fm6, A440Pitch) {
    auto e = makeFm6();
    auto x = renderNote(*e, 69, 1.0f, 44100, 128);
    const double f = measureFreq(x, 4410, 40000);
    ZERO_CHECK_NEAR(f, 440.0, 440.0 * 0.01);
}

ZERO_TEST(Fm6, PitchBendTwoSemitones) {
    auto e = makeFm6();
    auto x = renderNote(*e, 69, 1.0f, 44100, 128, 8191);
    const double f = measureFreq(x, 4410, 40000);
    ZERO_CHECK_NEAR(f, 440.0 * std::pow(2.0, 2.0 / 12.0), 440.0 * std::pow(2.0, 2.0 / 12.0) * 0.02);
}

ZERO_TEST(Fm6, NoteOffReleasesToSilence) {
    auto e = makeFm6();
    e->noteOn(69, 1.0f);
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 20; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    e->noteOff(69);
    std::vector<float> tail(44100, 0.0f);
    for (unsigned int off = 0; off < tail.size(); off += 128) {
        std::fill(l.begin(), l.end(), 0.0f);
        e->process(l.data(), r.data(), 128);
        for (unsigned int i = 0; i < 128 && off + i < tail.size(); ++i) tail[off + i] = l[i];
    }
    ZERO_CHECK(peakOf(tail, 40000) < 1e-3f);
    ZERO_CHECK(e->activeVoiceCount() == 0);
}

ZERO_TEST(Fm6, SustainPedalHoldsThenReleases) {
    auto e = makeFm6();
    MidiEvent cc; cc.type = MidiEventType::ControlChange; cc.data1 = 64; cc.data2 = 127;
    e->handleEvent(cc);
    e->noteOn(69, 1.0f);
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 10; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    e->noteOff(69);
    for (int i = 0; i < 10; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    // Still sounding under the pedal.
    std::fill(l.begin(), l.end(), 0.0f);
    e->process(l.data(), r.data(), 128);
    float held = 0.0f;
    for (float s : l) held = std::max(held, std::fabs(s));
    ZERO_CHECK(held > 1e-3f);
    // Pedal up: releases to silence.
    cc.data2 = 0;
    e->handleEvent(cc);
    std::vector<float> tail(22050, 0.0f);
    for (unsigned int off = 0; off < tail.size(); off += 128) {
        std::fill(l.begin(), l.end(), 0.0f);
        e->process(l.data(), r.data(), 128);
        for (unsigned int i = 0; i < 128 && off + i < tail.size(); ++i) tail[off + i] = l[i];
    }
    ZERO_CHECK(peakOf(tail, 20000) < 1e-3f);
}

ZERO_TEST(Fm6, PanicSilencesImmediately) {
    auto e = makeFm6();
    e->noteOn(69, 1.0f);
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 5; ++i) { std::fill(l.begin(), l.end(), 0.0f); e->process(l.data(), r.data(), 128); }
    e->reset();
    std::fill(l.begin(), l.end(), 0.0f);
    e->process(l.data(), r.data(), 128);
    for (float s : l) ZERO_CHECK(std::fabs(s) < 1e-6f);
    ZERO_CHECK(e->activeVoiceCount() == 0);
}

ZERO_TEST(Fm6, TwoInstancesAreIndependent) {
    auto a = makeFm6();
    auto b = makeFm6();
    ZERO_CHECK(a && b);
    // Algorithm 31 makes every operator a carrier, so op 0's ratio sets pitch.
    a->setParameter(fm6_param::kAlg, 1.0f); // ALG 32 (index 31)
    b->setParameter(fm6_param::kAlg, 1.0f);
    for (int op = 1; op < 6; ++op) { // only op 0 sounds; the default patch uses all six
        a->setParameter(fm6_param::opParam(op, fm6_param::kOpLevel), 0.0f);
        b->setParameter(fm6_param::opParam(op, fm6_param::kOpLevel), 0.0f);
    }
    const float norm1 = (1.0f - 0.5f) / (16.0f - 0.5f);
    const float norm2 = (2.0f - 0.5f) / (16.0f - 0.5f);
    a->setParameter(fm6_param::opParam(0, fm6_param::kOpRatio), norm1); // 1.0x
    b->setParameter(fm6_param::opParam(0, fm6_param::kOpRatio), norm2); // 2.0x
    auto xa = renderNote(*a, 69, 1.0f, 22050, 128);
    auto xb = renderNote(*b, 69, 1.0f, 22050, 128);
    const double fa = measureFreq(xa, 4410, 20000);
    const double fb = measureFreq(xb, 4410, 20000);
    ZERO_CHECK_NEAR(fa, 440.0, 5.0);
    ZERO_CHECK_NEAR(fb, 880.0, 10.0); // ratio 2.0 doubles the pitch
    // Interleaved rendering keeps them independent.
    a->noteOn(60, 1.0f);
    b->noteOn(60, 1.0f);
    std::vector<float> la(64), ra(64), lb(64), rb(64);
    for (int i = 0; i < 10; ++i) {
        std::fill(la.begin(), la.end(), 0.0f); std::fill(ra.begin(), ra.end(), 0.0f);
        std::fill(lb.begin(), lb.end(), 0.0f); std::fill(rb.begin(), rb.end(), 0.0f);
        a->process(la.data(), ra.data(), 64);
        b->process(lb.data(), rb.data(), 64);
    }
    ZERO_CHECK(peakOf(la, 0) > 1e-3f && peakOf(lb, 0) > 1e-3f);
}

ZERO_TEST(Fm6, OperatorRatiosAreExact) {
    // The vendored coarse table is linear (0.5, 1, 2, 3...), not powers of two.
    for (const float ratio : {0.5f, 1.0f, 3.0f, 4.0f, 5.4f, 8.0f, 12.0f, 16.0f}) {
        auto e = makeFm6();
        ZERO_CHECK(e);
        e->setParameter(fm6_param::kAlg, 1.0f); // ALG 32: every operator is a carrier
        for (int op = 1; op < 6; ++op) e->setParameter(fm6_param::opParam(op, fm6_param::kOpLevel), 0.0f);
        e->setParameter(fm6_param::opParam(0, fm6_param::kOpRatio), (ratio - 0.5f) / (16.0f - 0.5f));
        const auto x = renderNote(*e, 57, 1.0f, 22050, 128);
        const double f = measureFreq(x, 4410, 20000);
        ZERO_CHECK_NEAR(f, 220.0 * ratio, 3.0 + 220.0 * ratio * 0.002); // counting periods resolves about 3 Hz
    }
}

ZERO_TEST(Fm6, BlockSizeIndependence) {
    auto e1 = makeFm6();
    auto e2 = makeFm6();
    // 256 frames (the max block size) rendered as one block vs 8 x 32.
    auto x1 = renderNote(*e1, 69, 1.0f, 256, 256);
    auto x2 = renderNote(*e2, 69, 1.0f, 256, 32);
    ZERO_CHECK(x1.size() == x2.size());
    for (size_t i = 0; i < x1.size(); ++i) ZERO_CHECK_NEAR(x1[i], x2[i], 1e-6f);
}

ZERO_TEST(Fm6, MaxChordStaysBounded) {
    auto e = makeFm6();
    for (int n = 60; n < 66; ++n) e->noteOn(n, 1.0f);
    std::vector<float> l(256), r(256);
    float peak = 0.0f;
    for (int i = 0; i < 40; ++i) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e->process(l.data(), r.data(), 256);
        for (float s : l) peak = std::max(peak, std::fabs(s));
    }
    ZERO_CHECK(peak > 1e-3f);   // audible
    ZERO_CHECK(peak <= 1.0f);   // no clipping at the source
}

ZERO_TEST(Fm6, MacroAliasesTrackCanonicalParams) {
    auto e = makeFm6();
    e->setParameter(fm6_param::kMacroFeedback, 0.5f); // macro 23
    ZERO_CHECK_NEAR(e->getParameter(fm6_param::kFeedback), 0.5f, 1e-6f);
    e->setParameter(fm6_param::kFeedback, 0.25f);
    ZERO_CHECK_NEAR(e->getParameter(fm6_param::kMacroFeedback), 0.25f, 1e-6f);
    // CC 21..24 route through setParameter like the other engines.
    MidiEvent cc; cc.type = MidiEventType::ControlChange; cc.data1 = 24; cc.data2 = 127;
    e->handleEvent(cc);
    ZERO_CHECK_NEAR(e->getParameter(fm6_param::kLfoDepth), 1.0f, 1e-6f);
}

ZERO_TEST(Fm6, FactoryPresetsLoadAndRender) {
    const char* names[] = {"electric_piano", "inharmonic_bell", "percussive_bass"};
    for (const char* n : names) {
        const std::string path = std::string(ZERO_PRESETS_DIR) + "/fm6/" + n + ".json";
        const std::string text = readFile(path);
        ZERO_CHECK(!text.empty());
        auto e = makeFm6();
        std::string err;
        ZERO_CHECK(loadPresetIntoEngine(text, *e, err));
        auto x = renderNote(*e, 60, 1.0f, 22050, 128);
        ZERO_CHECK(peakOf(x, 2000) > 1e-3f); // the patch is audible
    }
}
