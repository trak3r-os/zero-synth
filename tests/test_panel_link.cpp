// ZERO-OS — tests for everything that crosses between the panel thread and
// the audio thread: edits and patches, value mirror, scope tap, and the
// channel that bundles them. The last test runs all threads at once; build
// with ThreadSanitizer to make it count (docs/TESTING.md).
#include "app/panel_channel.h"
#include "audio/scope_tap.h"
#include "core/engine_command_queue.h"
#include "core/engine_registry.h"
#include "core/param_mirror.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <dirent.h>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace zero;
using namespace zero::ui;

#ifndef ZERO_PRESETS_DIR
#define ZERO_PRESETS_DIR "presets"
#endif

namespace {

// Records what reaches it. `count` parameters with ids 1000, 1001, ...
class RecordingEngine final : public SynthEngine {
public:
    explicit RecordingEngine(unsigned count = 8) {
        info_.id = "recording";
        info_.name = "RECORDING";
        for (unsigned i = 0; i < count; ++i) {
            ParameterDescriptor d;
            d.id = 1000 + i;
            d.name = "P" + std::to_string(i);
            descriptors_.push_back(d);
        }
        values_.assign(count, 0.0f);
        writes.reserve(4096);
    }
    bool initialize(double, unsigned int) override { return true; }
    void reset() override {}
    void noteOn(int, float, std::uint32_t) override {}
    void noteOff(int, std::uint32_t) override {}
    void handleEvent(const MidiEvent&) override {}
    void setParameter(ParameterId id, float v) override {
        if (writes.size() < writes.capacity()) writes.emplace_back(id, v);
        if (id >= 1000 && id - 1000 < values_.size()) values_[id - 1000] = v;
    }
    float getParameter(ParameterId id) const override {
        return id >= 1000 && id - 1000 < values_.size() ? values_[id - 1000] : 0.0f;
    }
    const std::vector<ParameterDescriptor>& parameterDescriptors() const override { return descriptors_; }
    const EngineInfo& info() const override { return info_; }
    void process(float* l, float* r, unsigned int n) override {
        for (unsigned i = 0; i < n; ++i) {
            phase_ += 440.0f / 44100.0f;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            l[i] = r[i] = 0.5f * std::sin(6.2831853f * phase_);
        }
    }
    unsigned int activeVoiceCount() const override { return 0; }

    std::vector<std::pair<ParameterId, float>> writes;

private:
    EngineInfo info_;
    std::vector<ParameterDescriptor> descriptors_;
    std::vector<float> values_;
    float phase_ = 0.0f;
};

std::string readText(const std::string& path) {
    std::ifstream f(path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::vector<std::string> presetFiles(const std::string& engineId) {
    std::vector<std::string> out;
    const std::string dir = std::string(ZERO_PRESETS_DIR) + "/" + engineId;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0) out.push_back(dir + "/" + n);
        }
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

ZERO_TEST(PanelLink, EditsArriveInOrderWithFullResolutionAndAnyId) {
    RecordingEngine e;
    EngineCommandQueue q;
    q.setParameter(&e, 1000, 0.123456f);
    q.setParameter(&e, 0x30001, 0.5f); // ids are not limited to a small table
    q.setParameter(&e, 1000, 0.123457f);
    ZERO_CHECK(e.writes.empty()); // nothing happens before the audio thread asks
    ZERO_CHECK(q.apply(e) == 3);
    ZERO_CHECK(e.writes.size() == 3);
    ZERO_CHECK(e.writes[0].first == 1000 && e.writes[0].second == 0.123456f);
    ZERO_CHECK(e.writes[1].first == 0x30001);
    ZERO_CHECK(e.writes[2].second == 0.123457f);
    ZERO_CHECK(q.apply(e) == 0);
}

ZERO_TEST(PanelLink, StalledAudioNeverLosesTheLastValueOfATurn) {
    // The USB host stops streaming: nobody drains the queue while the knob is
    // turned far beyond the capacity of the ring, on several parameters.
    RecordingEngine e;
    EngineCommandQueue q;
    for (int turn = 0; turn < 2000; ++turn) {
        const unsigned p = static_cast<unsigned>(turn % 5);
        q.setParameter(&e, 1000 + p, static_cast<float>(turn) / 2000.0f);
        if (turn % 7 == 0) q.flush(); // the panel loop keeps trying
    }
    ZERO_CHECK(q.holding());
    // Audio comes back; the panel loop and the blocks alternate.
    for (int i = 0; i < 50; ++i) { q.apply(e); q.flush(); }
    ZERO_CHECK(!q.holding());
    for (unsigned p = 0; p < 5; ++p)
        ZERO_CHECK(e.getParameter(1000 + p) == static_cast<float>(1995 + p) / 2000.0f);
}

ZERO_TEST(PanelLink, WorkPerBlockIsBounded) {
    RecordingEngine e;
    EngineCommandQueue q;
    for (int i = 0; i < 200; ++i) q.setParameter(&e, 1000, 0.5f);
    ZERO_CHECK(q.apply(e) == EngineCommandQueue::kMaxPerCall);
    PatchValues patch;
    patch.add(1001, 0.25f);
    EngineCommandQueue q2;
    q2.loadPatch(&e, patch);
    q2.loadPatch(&e, patch);
    ZERO_CHECK(q2.apply(e) == 1); // one patch per block
    ZERO_CHECK(q2.apply(e) == 1);
}

ZERO_TEST(PanelLink, PatchesAndEditsKeepTheirOrder) {
    RecordingEngine e;
    EngineCommandQueue q;
    PatchValues patch;
    for (unsigned i = 0; i < 8; ++i) patch.add(1000 + i, 0.25f);
    q.setParameter(&e, 1000, 0.9f); // before the preset: overwritten by it
    q.loadPatch(&e, patch);
    q.setParameter(&e, 1001, 0.7f); // after the preset: survives it
    while (q.apply(e) > 0) {}
    ZERO_CHECK(e.getParameter(1000) == 0.25f);
    ZERO_CHECK(e.getParameter(1001) == 0.7f);
    ZERO_CHECK(e.getParameter(1007) == 0.25f);

    // More presets than buffers while the audio thread stalls: the last one wins.
    for (int k = 0; k < 10; ++k) {
        PatchValues p;
        for (unsigned i = 0; i < 8; ++i) p.add(1000 + i, 0.1f * static_cast<float>(k));
        q.loadPatch(&e, p);
    }
    q.setParameter(&e, 1003, 0.33f);
    for (int i = 0; i < 20; ++i) { q.apply(e); q.flush(); }
    ZERO_CHECK_NEAR(e.getParameter(1000), 0.9f, 1e-6f);
    ZERO_CHECK_NEAR(e.getParameter(1003), 0.33f, 1e-6f);
}

ZERO_TEST(PanelLink, CommandsForAnotherEngineAreDroppedNotApplied) {
    RecordingEngine a, b;
    EngineCommandQueue q;
    PatchValues patch;
    patch.add(1000, 1.0f);
    q.setParameter(&a, 1000, 0.5f);
    q.loadPatch(&a, patch);
    ZERO_CHECK(q.apply(b) == 2); // the audio thread already renders b
    ZERO_CHECK(b.writes.empty());
    ZERO_CHECK(q.staleCommands() == 2);
    // The patch buffer went back to the pool all the same.
    for (int i = 0; i < 10; ++i) { q.loadPatch(&b, patch); q.apply(b); }
    ZERO_CHECK(!q.holding() && b.writes.size() == 10);
    // Edits held back for an engine that is gone never reach the next one.
    for (int i = 0; i < 400; ++i) q.setParameter(&a, 1000, 0.5f);
    ZERO_CHECK(q.holding());
    q.retarget(&b);
    ZERO_CHECK(!q.holding());
}

ZERO_TEST(PanelLink, ResolvedPatchEqualsTheReferenceLoaderForEveryPreset) {
    // The audio thread no longer parses presets: what the panel hands over
    // must leave every engine exactly where loading the file directly does,
    // also when it sounded completely different before.
    EngineRegistry::instance().registerBuiltinEngines();
    unsigned files = 0;
    for (const std::string& id : EngineRegistry::instance().engineIds()) {
        auto direct = EngineRegistry::instance().create(id);
        auto viaPatch = EngineRegistry::instance().create(id);
        ZERO_CHECK(direct->initialize(44100.0, 256) && viaPatch->initialize(44100.0, 256));
        EngineCommandQueue q;
        for (const std::string& path : presetFiles(id)) {
            const std::string text = readText(path);
            for (const auto& d : direct->parameterDescriptors()) {
                direct->setParameter(d.id, 0.77f);
                viaPatch->setParameter(d.id, 0.13f);
            }
            std::string err;
            Preset p;
            auto patch = std::make_unique<PatchValues>();
            ZERO_CHECK(presetFromJson(text, p, err));
            if (p.engineId != id) continue; // the gfunk bank holds a few patches for other engines
            ZERO_CHECK(loadPresetIntoEngine(text, *direct, err));
            ZERO_CHECK(buildPatchValues(p, viaPatch->parameterDescriptors(), *patch, err));
            q.loadPatch(viaPatch.get(), *patch);
            ZERO_CHECK(q.apply(*viaPatch) == 1);
            bool same = true;
            for (const auto& d : direct->parameterDescriptors())
                same = same && direct->getParameter(d.id) == viaPatch->getParameter(d.id);
            if (!same) std::printf("  differs: %s\n", path.c_str());
            ZERO_CHECK(same);
            ++files;
        }
    }
    ZERO_CHECK(files > 100);
}

ZERO_TEST(PanelLink, PatchResetsMissingParametersAndGoesFromHighToLowIds) {
    RecordingEngine e(3);
    std::vector<ParameterDescriptor> d = e.parameterDescriptors();
    d[2].defaultValue = 0.75f;
    Preset p;
    p.engineId = "recording";
    p.parameters[1000] = 0.1f;
    p.parameters[1001] = 0.2f;
    p.parameters[9999] = 0.9f; // unknown to the engine
    PatchValues patch;
    std::string err;
    ZERO_CHECK(buildPatchValues(p, d, patch, err));
    ZERO_CHECK(patch.count == 3);
    ZERO_CHECK(patch.id[0] == 1002 && patch.value[0] == 0.75f); // defaults first
    ZERO_CHECK(patch.id[1] == 1001 && patch.id[2] == 1000);     // then descending ids
    // An engine with more parameters than a patch holds is refused, not cut short.
    RecordingEngine huge(PatchValues::kMax + 1);
    ZERO_CHECK(!buildPatchValues(p, huge.parameterDescriptors(), patch, err));
    ZERO_CHECK(!err.empty());
}

ZERO_TEST(PanelLink, MirrorCopiesValuesAndRestartsForANewEngine) {
    RecordingEngine a(20), b(20);
    a.setParameter(1003, 0.4f);
    ParamMirror m;
    float out[20] = {};
    ZERO_CHECK(!m.covers(&a) && !m.snapshot(&a, out, 20));
    // 20 parameters at one per 64 frames: complete after 1280 frames, not before.
    for (int i = 0; i < 4; ++i) m.service(a, 256);
    ZERO_CHECK(!m.covers(&a));
    m.service(a, 256);
    ZERO_CHECK(m.covers(&a) && m.snapshot(&a, out, 20));
    ZERO_CHECK(out[3] == 0.4f);
    // Tiny blocks still make progress.
    ParamMirror small;
    for (int i = 0; i < 40; ++i) small.service(a, 32);
    ZERO_CHECK(small.passes() == 1);
    // Another engine: the old values are not offered as its own.
    m.service(b, 256);
    ZERO_CHECK(!m.covers(&a) && !m.covers(&b));
    ZERO_CHECK(!m.snapshot(&b, out, 20));
    m.publishAll(b);
    ZERO_CHECK(m.snapshot(&b, out, 20) && out[3] == 0.0f);
}

ZERO_TEST(PanelLink, ScopeTapKeepsTheNewestSamplesAndThePeak) {
    ScopeTap tap;
    tap.configure(44100);
    ZERO_CHECK(tap.sampleRate() == 11025);
    std::vector<std::int16_t> pcm(512);
    std::vector<float> out(ScopeTap::kMaxRead), right(ScopeTap::kMaxRead);
    unsigned t = 0;
    auto block = [&] {
        for (unsigned i = 0; i < 256; ++i, ++t) {
            pcm[2 * i] = static_cast<std::int16_t>((t / 4) % 30000);
            pcm[2 * i + 1] = static_cast<std::int16_t>(-2 * pcm[2 * i]);
        }
        tap.push(pcm.data(), 256, 0.25f);
    };
    block();
    ZERO_CHECK(tap.written() == 0);           // off: no samples recorded...
    ZERO_CHECK_NEAR(tap.takePeak(), 0.25f, 1e-6f); // ...but the meter works
    ZERO_CHECK(tap.takePeak() == 0.0f);       // no block since: silence, not the old value
    tap.enable(true);
    t = 0;
    for (int i = 0; i < 9; ++i) block();
    ZERO_CHECK(!tap.read(out.data(), right.data(), ScopeTap::kMaxRead)); // 576 of 640 samples
    block();
    ZERO_CHECK(tap.read(out.data(), right.data(), ScopeTap::kMaxRead));
    ZERO_CHECK(tap.written() == 640);
    ZERO_CHECK_NEAR(out[0], 0.0f, 1e-6f);     // a ramp of one step per output sample
    ZERO_CHECK_NEAR(out[639], 639.0f / 32768.0f, 1e-6f);
    ZERO_CHECK_NEAR(right[639], -1278.0f / 32768.0f, 1e-6f); // the channels stay apart
    // The highest block between two reads counts, a NaN peak does not.
    tap.push(pcm.data(), 256, 0.9f);
    tap.push(pcm.data(), 256, 0.1f);
    tap.push(pcm.data(), 256, std::nanf(""));
    ZERO_CHECK_NEAR(tap.takePeak(), 0.9f, 1e-6f);
    tap.push(pcm.data(), 256, 0.1f);
    ZERO_CHECK_NEAR(tap.takePeak(), 0.1f, 1e-6f);
}

ZERO_TEST(PanelLink, ChannelHandsOutOnlyFreshScopeWindows) {
    PanelChannel ch;
    std::vector<float> out(ScopeView::kSamples), right(ScopeView::kSamples);
    ZERO_CHECK(!ch.readScope(out.data(), right.data(), ScopeView::kSamples)); // no backend yet
    ZERO_CHECK(ch.takePeak() == 0.0f);
    ScopeTap tap;
    ch.setScopeTap(&tap);
    std::vector<std::int16_t> pcm(512, 1000);
    ch.setScopeActive(true);
    for (int i = 0; i < 10; ++i) tap.push(pcm.data(), 256, 0.1f);
    ZERO_CHECK(ch.readScope(out.data(), right.data(), ScopeView::kSamples));
    ZERO_CHECK(!ch.readScope(out.data(), right.data(), ScopeView::kSamples)); // nothing new
    tap.push(pcm.data(), 256, 0.1f);
    ZERO_CHECK(ch.readScope(out.data(), right.data(), ScopeView::kSamples));
    // Off and on again: the window may not splice old samples to new ones.
    ch.setScopeActive(false);
    ch.setScopeActive(true);
    for (int i = 0; i < 9; ++i) tap.push(pcm.data(), 256, 0.1f);
    ZERO_CHECK(!ch.readScope(out.data(), right.data(), ScopeView::kSamples));
    tap.push(pcm.data(), 256, 0.1f);
    ZERO_CHECK(ch.readScope(out.data(), right.data(), ScopeView::kSamples));
}

ZERO_TEST(PanelLink, AllThreadsAtOnce) {
    // Audio thread, control thread and panel thread as the daemon runs them,
    // including an engine swap in the middle. The value the panel leaves behind
    // must be the value the engine ends up with.
    EngineRegistry::instance().registerBuiltinEngines();
    auto first = EngineRegistry::instance().create("analog");
    auto second = EngineRegistry::instance().create("chorus_poly");
    first->initialize(44100.0, 128);
    second->initialize(44100.0, 128);
    PanelChannel ch;
    ScopeTap tap;
    ch.setScopeTap(&tap);
    ch.serviceStopped(*first);
    PanelModel panel(EngineRegistry::instance(), ZERO_PRESETS_DIR);
    panel.adoptExternalEngine(first.get());
    ch.attach(panel, [](const std::string&) {});

    std::atomic<bool> stop{false};
    std::atomic<SynthEngine*> staged{nullptr};
    std::atomic<unsigned> resets{0};
    std::thread audio([&] {
        SynthEngine* active = first.get();
        std::vector<float> l(128), r(128);
        std::vector<std::int16_t> pcm(256);
        active->noteOn(57, 0.8f);
        while (!stop.load()) {
            ch.serviceBlock(*active, 128);
            if (ch.consumeCounterReset()) ++resets;
            if (SynthEngine* next = staged.exchange(nullptr)) {
                active = next;
                active->noteOn(57, 0.8f);
                panel.postEngine(active); // the control thread does this in the daemon
            }
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            active->process(l.data(), r.data(), 128);
            float peak = 0.0f;
            for (unsigned i = 0; i < 128; ++i) {
                peak = std::max(peak, std::fabs(l[i]));
                pcm[2 * i] = static_cast<std::int16_t>(std::clamp(l[i], -1.0f, 1.0f) * 32767.0f);
                pcm[2 * i + 1] = static_cast<std::int16_t>(std::clamp(r[i], -1.0f, 1.0f) * 32767.0f);
            }
            tap.push(pcm.data(), 128, peak);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        ch.serviceBlock(*active, 128); // what the panel sent last
    });
    std::thread control([&] {
        for (int i = 0; i < 300; ++i) {
            ch.noteMidi();
            if (i == 150) staged.store(second.get());
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    // This thread is the panel.
    std::vector<float> samples(ScopeView::kSamples), right(ScopeView::kSamples);
    unsigned scopes = 0;
    float peak = 0.0f, last = -1.0f;
    ch.setScopeActive(true);
    for (std::uint64_t ms = 1; ms < 400; ms += 2) {
        ch.service();
        panel.applyPostedEngine();
        panel.tick(ms);
        panel.pollMirror();
        panel.pollPending();
        if (ms == 101) panel.loadPreset(0);
        if (ms == 121) ch.resetCounters();
        if (panel.screen() != PanelScreen::Macros) {
            while (panel.menuIndex() != static_cast<int>(HomeItem::Macros)) panel.handleAction(PanelAction::Next);
            panel.handleAction(PanelAction::Select);
        }
        if (!panel.editing()) panel.handleAction(PanelAction::Select);
        panel.handleAction((ms / 40) % 2 ? PanelAction::Prev : PanelAction::Next);
        last = panel.editValue();
        peak = std::max(peak, ch.takePeak());
        if (ch.readScope(samples.data(), right.data(), ScopeView::kSamples)) ++scopes;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    control.join();
    for (int i = 0; i < 20; ++i) { ch.service(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    stop = true;
    audio.join();
    ZERO_CHECK(panel.engine() == second.get());
    ZERO_CHECK(second->getParameter(panel.macroId(0)) == last);
    ZERO_CHECK(ch.midiEvents() == 300);
    ZERO_CHECK(resets.load() == 1);
    ZERO_CHECK(scopes > 20);
    ZERO_CHECK(peak > 0.01f);
}
