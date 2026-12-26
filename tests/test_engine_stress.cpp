// ZERO-OS — generic stress tests run against EVERY registered engine.
// Hostile-input sweep: parameter extremes (including NaN/inf), the whole MIDI
// range, voice floods, odd sample rates / block sizes, release behaviour and
// every factory preset. The checks are engine-agnostic: output must stay
// finite and bounded, reset() must silence the engine, and re-initialising
// must work. Engine-specific musical behaviour lives in the per-engine suites.
#include "core/engine_registry.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "stmlib/utils/random.h"

using namespace zero;

namespace {

// Hard ceiling for any sample. Engines are allowed to be hot, not explosive.
constexpr float kPeakLimit = 16.0f;

struct Stats {
    bool finite = true;
    float peak = 0.0f;
    double energy = 0.0;
    std::size_t frames = 0;
};

void accumulate(Stats& s, const std::vector<float>& l, const std::vector<float>& r, unsigned int n) {
    for (unsigned int i = 0; i < n; ++i) {
        for (float v : {l[i], r[i]}) {
            if (!std::isfinite(v)) { s.finite = false; continue; }
            s.peak = std::max(s.peak, std::fabs(v));
            s.energy += static_cast<double>(v) * v;
        }
    }
    s.frames += n;
}

// Render `frames` samples in blocks of `block`.
Stats render(SynthEngine& e, unsigned int frames, unsigned int block) {
    Stats s;
    std::vector<float> l(block, 0.0f), r(block, 0.0f);
    for (unsigned int done = 0; done < frames; done += block) {
        unsigned int n = std::min(block, frames - done);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e.process(l.data(), r.data(), n);
        accumulate(s, l, r, n);
    }
    return s;
}

MidiEvent ev(MidiEventType t, int d1, int d2, int ch = 0, std::uint32_t off = 0) {
    MidiEvent m;
    m.type = t;
    m.channel = static_cast<std::uint8_t>(ch);
    m.data1 = static_cast<std::uint8_t>(d1);
    m.data2 = static_cast<std::uint8_t>(d2);
    m.sampleOffset = off;
    return m;
}

std::vector<std::string> allEngines() {
    EngineRegistry::instance().registerBuiltinEngines();
    return EngineRegistry::instance().engineIds();
}

std::unique_ptr<SynthEngine> make(const std::string& id, double sr = 44100.0, unsigned int block = 256) {
    auto e = EngineRegistry::instance().create(id);
    if (e && !e->initialize(sr, block)) return nullptr;
    return e;
}

std::string readFile(const std::filesystem::path& p) {
    std::ifstream f(p);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

ParameterId e_firstParam(SynthEngine* e) { return e->parameterDescriptors().front().id; }

} // namespace

ZERO_TEST(EngineStress, RegistryHasEngines) {
    auto ids = allEngines();
    ZERO_CHECK(ids.size() >= 19);
    for (auto& id : ids) {
        auto e = make(id);
        if (!e) { std::printf("  engine '%s' failed to create/initialize\n", id.c_str()); }
        ZERO_CHECK(e != nullptr);
        if (!e) continue;
        ZERO_CHECK(e->info().id == id);
        ZERO_CHECK(!e->parameterDescriptors().empty());
        // Parameter ids must be unique inside an engine.
        std::vector<ParameterId> seen;
        for (auto& d : e->parameterDescriptors()) {
            if (std::find(seen.begin(), seen.end(), d.id) != seen.end()) {
                std::printf("  engine '%s': duplicate parameter id %d\n", id.c_str(), static_cast<int>(d.id));
                ZERO_CHECK(false);
            }
            seen.push_back(d.id);
        }
    }
}

ZERO_TEST(EngineStress, ParameterExtremesStayFiniteAndBounded) {
    for (auto& id : allEngines()) {
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        const auto descs = e->parameterDescriptors();
        const float vals[] = {0.0f, 1.0f, 0.5f};
        for (float v : vals) {
            e->reset();
            for (auto& d : descs) e->setParameter(d.id, v);
            // Every parameter pinned to the same extreme, then a chord.
            for (int n : {36, 48, 60, 72, 84}) e->noteOn(n, 1.0f, 0);
            Stats s = render(*e, 44100 / 2, 256);
            if (!s.finite || s.peak > kPeakLimit) {
                std::printf("  engine '%s' all-params=%.1f: finite=%d peak=%g\n", id.c_str(), v, s.finite, s.peak);
            }
            ZERO_CHECK(s.finite);
            ZERO_CHECK(s.peak <= kPeakLimit);
        }
    }
}

ZERO_TEST(EngineStress, SingleParameterSweepStaysFinite) {
    // One parameter at a time at both ends (others default): catches range
    // bugs that only one parameter triggers, which the all-pinned test masks.
    for (auto& id : allEngines()) {
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        const auto descs = e->parameterDescriptors();
        for (auto& d : descs) {
            for (float v : {0.0f, 1.0f}) {
                e->reset();
                for (auto& dd : descs) {
                    float def = (dd.max > dd.min) ? (dd.defaultValue - dd.min) / (dd.max - dd.min) : 0.0f;
                    e->setParameter(dd.id, std::clamp(def, 0.0f, 1.0f));
                }
                e->setParameter(d.id, v);
                e->noteOn(48, 1.0f, 0);
                e->noteOn(67, 0.8f, 0);
                Stats s = render(*e, 4096, 256);
                if (!s.finite || s.peak > kPeakLimit) {
                    std::printf("  engine '%s' param %d ('%s')=%.0f: finite=%d peak=%g\n", id.c_str(),
                                static_cast<int>(d.id), d.name.c_str(), v, s.finite, s.peak);
                }
                ZERO_CHECK(s.finite);
                ZERO_CHECK(s.peak <= kPeakLimit);
            }
        }
    }
}

ZERO_TEST(EngineStress, OutOfRangeAndNonFiniteParameterValues) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float bad[] = {-1.0f, 2.0f, -1e30f, 1e30f, nan, inf, -inf};
    for (auto& id : allEngines()) {
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        const auto descs = e->parameterDescriptors();
        for (float v : bad) {
            e->reset();
            for (auto& d : descs) e->setParameter(d.id, v);
            e->noteOn(60, 1.0f, 0);
            Stats s = render(*e, 4096, 256);
            if (!s.finite || s.peak > kPeakLimit) {
                std::printf("  engine '%s' value=%g: finite=%d peak=%g\n", id.c_str(), v, s.finite, s.peak);
            }
            ZERO_CHECK(s.finite);
            ZERO_CHECK(s.peak <= kPeakLimit);
            // Stored value must be readable and inside [0,1] (and not NaN).
            for (auto& d : descs) {
                float g = e->getParameter(d.id);
                if (!(g >= 0.0f && g <= 1.0f)) {
                    std::printf("  engine '%s' param %d stored %g after set(%g)\n", id.c_str(),
                                static_cast<int>(d.id), g, v);
                    ZERO_CHECK(false);
                    break;
                }
            }
        }
        // Unknown parameter ids must be ignored, not crash.
        e->setParameter(static_cast<ParameterId>(0x7FFF), 0.5f);
        (void)e->getParameter(static_cast<ParameterId>(0x7FFF));
    }
}

ZERO_TEST(EngineStress, FullMidiRangeIsSafe) {
    for (auto& id : allEngines()) {
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        Stats total;
        auto chunk = [&](unsigned int frames) {
            Stats s = render(*e, frames, 128);
            total.finite = total.finite && s.finite;
            total.peak = std::max(total.peak, s.peak);
        };
        // Every note, every velocity class, notes outliving the block.
        for (int n = 0; n < 128; ++n) {
            e->handleEvent(ev(MidiEventType::NoteOn, n, 1 + (n * 7) % 127, n % 16, static_cast<std::uint32_t>(n)));
            if (n % 8 == 7) chunk(128);
        }
        // Every CC at three values on a few channels while notes sound.
        for (int cc = 0; cc < 128; ++cc) {
            for (int v : {0, 64, 127}) e->handleEvent(ev(MidiEventType::ControlChange, cc, v, cc % 16));
            if (cc % 16 == 15) chunk(128);
        }
        // Pitch bend extremes.
        for (int pb : {-8192, 8191, 0, -8192, 8191}) {
            MidiEvent m;
            m.type = MidiEventType::PitchBend;
            m.pitchBend = pb;
            e->handleEvent(m);
            chunk(128);
        }
        e->handleEvent(ev(MidiEventType::ChannelPressure, 127, 0));
        e->handleEvent(ev(MidiEventType::ProgramChange, 127, 0));
        e->handleEvent(ev(MidiEventType::Clock, 0, 0));
        e->handleEvent(ev(MidiEventType::Start, 0, 0));
        e->handleEvent(ev(MidiEventType::Stop, 0, 0));
        e->handleEvent(ev(MidiEventType::Continue, 0, 0));
        e->handleEvent(ev(MidiEventType::SongPositionPointer, 1, 2));
        MidiEvent sx = ev(MidiEventType::SysEx, 0, 0);
        sx.sysex = {0x7D, 0x01, 0x02, 0x03};
        e->handleEvent(sx);
        e->handleEvent(ev(MidiEventType::Invalid, 0, 0));
        // Absurd sample offsets (far beyond any block), velocity 0 note-on, note-offs.
        e->handleEvent(ev(MidiEventType::NoteOn, 60, 100, 0, 0xFFFFFFFFu));
        e->handleEvent(ev(MidiEventType::NoteOn, 60, 0, 0, 100000));
        e->noteOn(0, 0.0f, 0);
        e->noteOn(127, 5.0f, 1u << 20);
        e->noteOn(60, -3.0f, 0);
        e->noteOff(200, 0);
        e->noteOff(-5, 0);
        chunk(4096);
        for (int n = 0; n < 128; ++n) e->noteOff(n, 0);
        chunk(4096);
        e->handleEvent(ev(MidiEventType::ControlChange, 123, 0)); // all notes off
        e->handleEvent(ev(MidiEventType::ControlChange, 120, 0)); // all sound off
        chunk(4096);
        if (!total.finite || total.peak > kPeakLimit) {
            std::printf("  engine '%s': finite=%d peak=%g\n", id.c_str(), total.finite, total.peak);
        }
        ZERO_CHECK(total.finite);
        ZERO_CHECK(total.peak <= kPeakLimit);
    }
}

ZERO_TEST(EngineStress, VoiceFloodRespectsCapAndResetSilences) {
    for (auto& id : allEngines()) {
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        const unsigned int cap = e->info().maxVoices;
        // 256 simultaneous note-ons in the same block, all 128 keys twice.
        for (int rep = 0; rep < 2; ++rep)
            for (int n = 0; n < 128; ++n) e->noteOn(n, 1.0f, 0);
        Stats s = render(*e, 2048, 256);
        ZERO_CHECK(s.finite);
        ZERO_CHECK(s.peak <= kPeakLimit);
        if (e->activeVoiceCount() > cap) {
            std::printf("  engine '%s': %u active voices > maxVoices %u\n", id.c_str(), e->activeVoiceCount(), cap);
        }
        ZERO_CHECK(e->activeVoiceCount() <= cap);

        e->reset();
        ZERO_CHECK(e->activeVoiceCount() == 0);
        // After reset the very next block must be silent: no leaking tails.
        Stats z = render(*e, 4096, 256);
        if (z.peak > 1e-4f) {
            std::printf("  engine '%s': peak %g after reset()\n", id.c_str(), z.peak);
        }
        ZERO_CHECK(z.finite);
        ZERO_CHECK(z.peak <= 1e-4f);
    }
}

ZERO_TEST(EngineStress, SampleRateAndBlockSizeMatrix) {
    const double rates[] = {22050.0, 32000.0, 44100.0, 48000.0, 96000.0};
    const unsigned int blocks[] = {1, 7, 64, 480, 4096};
    for (auto& id : allEngines()) {
        for (double sr : rates) {
            for (unsigned int bs : blocks) {
                // initialize() must agree with the sample-rate range the engine
                // advertises in info(): never advertise what it refuses, never
                // accept what it declares unsupported.
                auto probe = EngineRegistry::instance().create(id);
                const bool declared = sr >= probe->info().minSampleRate && sr <= probe->info().maxSampleRate;
                const bool accepted = probe->initialize(sr, bs);
                if (declared != accepted) {
                    std::printf("  engine '%s' sr=%.0f: info() range [%.0f,%.0f] but initialize()=%d\n",
                                id.c_str(), sr, probe->info().minSampleRate, probe->info().maxSampleRate,
                                accepted);
                }
                ZERO_CHECK(declared == accepted);
                if (!accepted) continue;
                auto e = std::move(probe);
                e->noteOn(57, 0.9f, 0);
                // ~0.15 s, at least one full block.
                unsigned int frames = std::max<unsigned int>(bs, static_cast<unsigned int>(sr * 0.15));
                Stats s = render(*e, frames, bs);
                if (!s.finite || s.peak > kPeakLimit) {
                    std::printf("  engine '%s' sr=%.0f block=%u: finite=%d peak=%g\n", id.c_str(), sr, bs,
                                s.finite, s.peak);
                }
                ZERO_CHECK(s.finite);
                ZERO_CHECK(s.peak <= kPeakLimit);
            }
        }
    }
}

ZERO_TEST(EngineStress, ReinitializeAndZeroFrameProcess) {
    for (auto& id : allEngines()) {
        auto e = make(id, 44100.0, 256);
        if (!e) { ZERO_CHECK(false); continue; }
        e->noteOn(60, 1.0f, 0);
        render(*e, 1024, 256);
        // process(…, 0) must be a harmless no-op.
        float l = 0.25f, r = 0.25f;
        e->process(&l, &r, 0);
        ZERO_CHECK(l == 0.25f && r == 0.25f);
        // Re-initialise at another rate with sounding notes: must not crash and
        // must start clean.
        const double sr2 = (48000.0 >= e->info().minSampleRate && 48000.0 <= e->info().maxSampleRate)
                               ? 48000.0 : 44100.0;
        ZERO_CHECK(e->initialize(sr2, 128));
        e->noteOn(64, 1.0f, 0);
        Stats s = render(*e, 4096, 128);
        ZERO_CHECK(s.finite);
        ZERO_CHECK(s.peak <= kPeakLimit);
    }
}

ZERO_TEST(EngineStress, NoteOnProducesSoundAndReleaseDecays) {
    // Drums and one-shot samplers may legitimately be silent for pitched
    // notes only in odd cases; every engine must at least make sound on a
    // mid note and must come back to (near) silence after note-off + time.
    for (auto& id : allEngines()) {
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        e->noteOn(48, 1.0f, 0);
        Stats on = render(*e, 44100 / 2, 256);
        if (on.energy <= 0.0) std::printf("  engine '%s': silent on note-on (default patch)\n", id.c_str());
        ZERO_CHECK(on.energy > 0.0);
        e->noteOff(48, 0);
        // Release: the voice must be freed within 40 s (long-ringing physical
        // models are reaped at -84 dBFS, not instantly), and the last second
        // before that must be inaudible. Idle engines return early, so this is
        // cheap for everything that frees its voices.
        unsigned int secs = 0;
        // Voice count 0 must also mean "silent": a count that drops while the
        // tail is still audible misleads the UI and any CPU policy.
        Stats chunk;
        while (secs < 40) {
            chunk = render(*e, 44100, 512);
            ++secs;
            if (e->activeVoiceCount() == 0 && chunk.peak <= 1e-3f) break;
            if (e->activeVoiceCount() == 0 && chunk.peak > 1e-3f) {
                // Count already 0: the NEXT block must already be quiet.
                Stats next = render(*e, 4096, 256);
                if (next.peak > 1e-3f)
                    std::printf("  engine '%s': activeVoiceCount()==0 but still audible (peak %g)\n", id.c_str(),
                                next.peak);
                ZERO_CHECK(next.peak <= 1e-3f);
                break;
            }
        }
        Stats tail = render(*e, 4096, 256);
        if (tail.peak > 1e-3f || e->activeVoiceCount() != 0) {
            std::printf("  engine '%s': after %u s release peak=%g voices=%u\n", id.c_str(), secs, tail.peak,
                        e->activeVoiceCount());
        }
        ZERO_CHECK(tail.peak <= 1e-3f);
        ZERO_CHECK(e->activeVoiceCount() == 0);
    }
}

ZERO_TEST(EngineStress, ParameterReadbackRoundTrip) {
    for (auto& id : allEngines()) {
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        for (auto& d : e->parameterDescriptors()) {
            for (float v : {0.0f, 0.25f, 1.0f}) {
                e->setParameter(d.id, v);
                float g = e->getParameter(d.id);
                // Enumerated parameters may snap to the nearest option.
                float tol = (d.type == ParameterType::Continuous) ? 1e-4f : 0.5f;
                if (std::fabs(g - v) > tol) {
                    std::printf("  engine '%s' param %d ('%s'): set %.2f got %.4f\n", id.c_str(),
                                static_cast<int>(d.id), d.name.c_str(), v, g);
                    ZERO_CHECK(false);
                }
            }
        }
    }
}

ZERO_TEST(EngineStress, EveryFactoryPresetLoadsAndRendersCleanly) {
    namespace fs = std::filesystem;
    const fs::path root = ZERO_PRESETS_DIR;
    ZERO_CHECK(fs::exists(root));
    int count = 0;
    unsigned item = 0;
    for (auto& id : allEngines()) {
        fs::path dir = root / id;
        if (!fs::exists(dir)) continue;
        std::vector<fs::path> files;
        for (auto& ent : fs::directory_iterator(dir))
            if (ent.path().extension() == ".json") files.push_back(ent.path());
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            if (!zero::test::shardOwns(item++)) { ++count; continue; }
            // Load each one into the engine it names, whatever its folder.
            Preset parsed;
            std::string perr;
            const std::string text = readFile(f);
            if (!presetFromJson(text, parsed, perr)) {
                std::printf("  preset %s does not parse: %s\n", f.string().c_str(), perr.c_str());
                ZERO_CHECK(false);
                continue;
            }
            auto e = make(parsed.engineId);
            if (!e) {
                std::printf("  preset %s names unknown engine '%s'\n", f.string().c_str(), parsed.engineId.c_str());
                ZERO_CHECK(false);
                continue;
            }
            std::string err;
            bool ok = loadPresetIntoEngine(text, *e, err);
            if (!ok) std::printf("  preset %s rejected: %s\n", f.string().c_str(), err.c_str());
            ZERO_CHECK(ok);
            ++count;
            e->noteOn(48, 0.9f, 0);
            e->noteOn(55, 0.7f, 0);
            e->noteOn(60, 1.0f, 0);
            Stats s = render(*e, 44100, 256);
            e->noteOff(48, 0);
            e->noteOff(55, 0);
            e->noteOff(60, 0);
            Stats r = render(*e, 44100, 256);
            if (!s.finite || !r.finite || s.peak > kPeakLimit || r.peak > kPeakLimit || s.energy <= 0.0) {
                std::printf("  preset %s: finite=%d/%d peak=%g/%g energy=%g\n", f.string().c_str(), s.finite,
                            r.finite, s.peak, r.peak, s.energy);
            }
            ZERO_CHECK(s.finite && r.finite);
            ZERO_CHECK(s.peak <= kPeakLimit && r.peak <= kPeakLimit);
            ZERO_CHECK(s.energy > 0.0);
        }
    }
    ZERO_CHECK(count >= 30);
    std::printf("  %d factory presets rendered\n", count);
}

ZERO_TEST(EngineStress, TwoInstancesAreIndependent) {
    // Static state shared between instances would make two engines of the
    // same id interfere. Render A alone, then A while B plays something else.
    for (auto& id : allEngines()) {
        auto a1 = make(id);
        auto a2 = make(id);
        auto b = make(id);
        if (!a1 || !a2 || !b) { ZERO_CHECK(false); continue; }
        a1->noteOn(52, 0.8f, 0);
        a2->noteOn(52, 0.8f, 0);
        std::vector<float> l1(256), r1(256), l2(256), r2(256), lb(256), rb(256);
        double diff = 0.0;
        for (int blk = 0; blk < 40; ++blk) {
            if (blk == 3) b->noteOn(70, 1.0f, 0);
            if (blk == 10) b->setParameter(e_firstParam(b.get()), 1.0f);
            // Process-global RNGs (stmlib::Random in Plaits, libc rand() in the
            // DaisySP drums) are shared by design; reseed before each call so
            // the comparison tests per-instance state, not noise sequences.
            auto seed = [] { stmlib::Random::Seed(99); std::srand(99); };
            seed();
            a1->process(l1.data(), r1.data(), 256);
            seed();
            a2->process(l2.data(), r2.data(), 256);
            seed();
            b->process(lb.data(), rb.data(), 256);
            for (int i = 0; i < 256; ++i) diff += std::fabs(l1[i] - l2[i]) + std::fabs(r1[i] - r2[i]);
        }
        if (diff > 0.0) std::printf("  engine '%s': two identical instances diverged by %g\n", id.c_str(), diff);
        ZERO_CHECK(diff == 0.0);
    }
}

ZERO_TEST(EngineStress, OutputIsIndependentOfHostBlockSize) {
    // One held note must render the same samples whether the host asks for 1,
    // 7, 64 or 480 frames at a time (Plaits renders in 12-sample quanta, the
    // Felucca/physical ports in their own; a leftover-quantum bug shows here).
    auto run = [](const std::string& id, unsigned int bs) {
        auto e = make(id, 44100.0, 4096);
        std::vector<float> out(8192, 0.0f);
        if (!e) return out;
        stmlib::Random::Seed(5);
        std::srand(5);
        e->noteOn(48, 0.9f, 0);
        std::vector<float> l(bs), r(bs);
        for (unsigned int o = 0; o < out.size(); o += bs) {
            unsigned int n = std::min<unsigned int>(bs, static_cast<unsigned int>(out.size()) - o);
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e->process(l.data(), r.data(), n);
            for (unsigned int i = 0; i < n; ++i) out[o + i] = l[i];
        }
        return out;
    };
    for (auto& id : allEngines()) {
        const auto ref = run(id, 4096);
        double refAbs = 0.0;
        for (float v : ref) refAbs += std::fabs(v);
        for (unsigned int bs : {1u, 7u, 64u, 480u}) {
            const auto x = run(id, bs);
            double d = 0.0;
            for (std::size_t i = 0; i < ref.size(); ++i) d += std::fabs(ref[i] - x[i]);
            if (d > 1e-4 * refAbs + 1e-6)
                std::printf("  engine '%s': block %u differs from block 4096 (rel %.3g)\n", id.c_str(), bs,
                            d / (refAbs + 1e-12));
            ZERO_CHECK(d <= 1e-4 * refAbs + 1e-6);
        }
    }
}

ZERO_TEST(EngineStress, SettingSentWithTheFirstNoteBelongsToIt) {
    // A preset change or a tracker step sends its values in the same block as
    // the note. On a silent engine they must count from the first sample, as if
    // they had arrived a block earlier, not slide in while the note starts.
    for (auto& id : allEngines()) {
        const auto probe = make(id, 44100.0, 128);
        if (!probe) continue;
        for (const auto& d : probe->parameterDescriptors()) {
            const float value = probe->getParameter(d.id) > 0.5f ? 0.1f : 0.9f;
            std::vector<float> out[2];
            for (int late = 0; late < 2; ++late) {
                auto e = make(id, 44100.0, 128);
                stmlib::Random::Seed(5);
                std::srand(5);
                std::array<float, 128> l{}, r{};
                if (!late) e->setParameter(d.id, value);
                e->process(l.data(), r.data(), 128);
                if (late) e->setParameter(d.id, value);
                e->noteOn(36, 0.8f, 0);
                for (int b = 0; b < 8; ++b) {
                    l.fill(0.0f);
                    r.fill(0.0f);
                    e->process(l.data(), r.data(), 128);
                    out[late].insert(out[late].end(), l.begin(), l.end());
                    out[late].insert(out[late].end(), r.begin(), r.end());
                }
            }
            double diff = 0.0;
            for (std::size_t i = 0; i < out[0].size(); ++i) diff += std::fabs(out[0][i] - out[1][i]);
            if (diff > 1e-4)
                std::printf("  engine '%s': %s (%u) reaches the first note late (%g)\n", id.c_str(), d.name.c_str(),
                            static_cast<unsigned>(d.id), diff);
            ZERO_CHECK(diff <= 1e-4);
        }
    }
}

ZERO_TEST(EngineStress, NoDcOffsetOnDefaultPatchesAndFactoryPresets) {
    // A pulse that is not 50 % (chorus_poly default PWM = 5 %) or a wavefolded
    // asymmetric morph (digital/pad_espectral) leaves DC in the output: it
    // eats headroom and thumps through the envelope on every note.
    namespace fs = std::filesystem;
    auto meanOf = [](SynthEngine& e) {
        e.noteOn(48, 0.9f, 0);
        e.noteOn(60, 0.9f, 0);
        render(e, 44100, 256); // settle (envelopes, DC blocker)
        std::vector<float> l(256), r(256);
        double sum = 0.0;
        unsigned long n = 0;
        for (int b = 0; b < 344; ++b) { // 2 s
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e.process(l.data(), r.data(), 256);
            for (int i = 0; i < 256; ++i) { sum += l[i] + r[i]; n += 2; }
        }
        return sum / static_cast<double>(n);
    };
    unsigned item = 0;
    for (auto& id : allEngines()) {
        if (!zero::test::shardOwns(item++)) continue;
        auto e = make(id);
        if (!e) { ZERO_CHECK(false); continue; }
        double dc = meanOf(*e);
        if (std::fabs(dc) > 0.03) std::printf("  engine '%s' default patch: DC %.4f\n", id.c_str(), dc);
        ZERO_CHECK(std::fabs(dc) <= 0.03);
    }
    const fs::path root = ZERO_PRESETS_DIR;
    std::vector<fs::path> all; // sorted: every shard must see the same order
    for (auto& f : fs::recursive_directory_iterator(root))
        if (f.path().extension() == ".json") all.push_back(f.path());
    std::sort(all.begin(), all.end());
    {
        for (auto& f : all) {
            if (!zero::test::shardOwns(item++)) continue;
            const std::string text = readFile(f);
            Preset p;
            std::string err;
            if (!presetFromJson(text, p, err)) continue;
            auto e = make(p.engineId);
            if (!e || !loadPresetIntoEngine(text, *e, err)) continue;
            double dc = meanOf(*e);
            if (std::fabs(dc) > 0.03) std::printf("  preset %s: DC %.4f\n", f.string().c_str(), dc);
            ZERO_CHECK(std::fabs(dc) <= 0.03);
        }
    }
}

ZERO_TEST(EngineStress, OverlappingNotesReleasedInAnyOrderFreeAllVoices) {
    // Press A, press B, release A (not the newest), release B: no voice slot may
    // stay stuck (mono/last-note engines used to ignore the release of A).
    for (auto& id : allEngines()) {
        for (int order = 0; order < 2; ++order) {
            auto e = make(id);
            if (!e) { ZERO_CHECK(false); continue; }
            e->noteOn(60, 0.9f, 0);
            render(*e, 4096, 256);
            e->noteOn(64, 0.9f, 0);
            render(*e, 4096, 256);
            e->noteOff(order == 0 ? 60 : 64, 0);
            render(*e, 4096, 256);
            e->noteOff(order == 0 ? 64 : 60, 0);
            unsigned int secs = 0;
            while (secs < 40 && e->activeVoiceCount() != 0) {
                render(*e, 44100, 512);
                ++secs;
            }
            if (e->activeVoiceCount() != 0)
                std::printf("  engine '%s' (release order %d): %u voice(s) stuck after %u s\n", id.c_str(), order,
                            e->activeVoiceCount(), secs);
            ZERO_CHECK(e->activeVoiceCount() == 0);
        }
    }
}
