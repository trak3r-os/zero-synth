// Audio-thread telemetry: the rolling load meter, the lock-free channel, the offline backend that
// publishes through it, and the bridge that turns it into the panel's snapshot.
#include "app/telemetry_bridge.h"
#include "audio/audio_telemetry.h"
#include "audio/offline_backend.h"
#include "core/engine_registry.h"
#include "core/midi_event.h"
#include "test_framework.h"

#include <cmath>
#include <memory>

using namespace zero;

namespace {
// 256 frames at 44.1 kHz = 5.805 ms per block; the meter's window is 43 blocks (~250 ms).
constexpr double kPeriodSec = 256.0 / 44100.0;

bool feedWindow(LoadMeter& m, double secsPerBlock, float peak = 0.5f) {
    bool done = false;
    for (unsigned int i = 0; i < m.windowBlocks(); ++i) done = m.addBlock(secsPerBlock, peak);
    return done; // true only on the last block of the window
}
} // namespace

ZERO_TEST(AudioTelemetry, LoadMeterAveragesAWindowOfBlocks) {
    LoadMeter m;
    m.configure(44100.0, 256);
    ZERO_CHECK(m.windowBlocks() == 43);
    for (unsigned int i = 0; i + 1 < m.windowBlocks(); ++i)
        ZERO_CHECK(!m.addBlock(kPeriodSec * 0.5, 0.25f)); // nothing to publish mid-window
    ZERO_CHECK(m.addBlock(kPeriodSec * 0.5, 0.25f));
    ZERO_CHECK_NEAR(m.loadPercent(), 50.0f, 0.1f);        // half of every block's time
    ZERO_CHECK_NEAR(m.worstBlockMs(), kPeriodSec * 500.0, 0.01);
    ZERO_CHECK_NEAR(m.windowPeak(), 0.25f, 1e-6f);
    ZERO_CHECK(m.lateBlocks() == 0);
}

ZERO_TEST(AudioTelemetry, LoadMeterCountsLateBlocksAndRecentWorstDecays) {
    LoadMeter m;
    m.configure(44100.0, 256);
    for (unsigned int i = 0; i + 1 < m.windowBlocks(); ++i) m.addBlock(0.001, 0.1f);
    ZERO_CHECK(m.addBlock(kPeriodSec * 1.2, 0.1f));        // one block over its budget
    ZERO_CHECK(m.lateBlocks() == 1);
    ZERO_CHECK_NEAR(m.worstBlockMs(), kPeriodSec * 1200.0, 0.01);
    // The worst figure covers about 2 s (8 windows): it stays, then falls back to the normal blocks.
    for (unsigned int w = 0; w < LoadMeter::kHistory - 1; ++w) ZERO_CHECK(feedWindow(m, 0.001));
    ZERO_CHECK_NEAR(m.worstBlockMs(), kPeriodSec * 1200.0, 0.01);
    ZERO_CHECK(feedWindow(m, 0.001));
    ZERO_CHECK_NEAR(m.worstBlockMs(), 1.0f, 0.01);
    ZERO_CHECK(m.lateBlocks() == 1);                       // cumulative
}

ZERO_TEST(AudioTelemetry, MeterIsSafeWithoutConfiguration) {
    LoadMeter m;
    m.configure(0.0, 0);                                    // bad device parameters must not divide by zero
    ZERO_CHECK(m.addBlock(0.002, 0.1f));                    // window of one block
    ZERO_CHECK_NEAR(m.loadPercent(), 0.0f, 1e-6f);
}

ZERO_TEST(AudioTelemetry, ChannelRoundTripsAndResets) {
    AudioTelemetryChannel ch;
    ZERO_CHECK(ch.read().publishCount == 0);
    AudioTelemetrySnapshot s;
    s.loadPercent = 37.5f; s.worstBlockMs = 2.25f; s.peakDbfs = -6.0f; s.hasSignal = true;
    s.voicesActive = 3; s.voicesCap = 8; s.clips = 4; s.xruns = 5; s.lateBlocks = 6;
    s.sampleRate = 44100; s.periodFrames = 256;
    ch.publish(s);
    AudioTelemetrySnapshot r = ch.read();
    ZERO_CHECK(r.publishCount == 1);
    ZERO_CHECK_NEAR(r.loadPercent, 37.5f, 1e-6f);
    ZERO_CHECK_NEAR(r.worstBlockMs, 2.25f, 1e-6f);
    ZERO_CHECK_NEAR(r.peakDbfs, -6.0f, 1e-6f);
    ZERO_CHECK(r.hasSignal && r.voicesActive == 3 && r.voicesCap == 8);
    ZERO_CHECK(r.clips == 4 && r.xruns == 5 && r.lateBlocks == 6);
    ZERO_CHECK(r.sampleRate == 44100 && r.periodFrames == 256);
    ch.publish(s);
    ZERO_CHECK(ch.read().publishCount == 2);
    ch.reset();
    ZERO_CHECK(ch.read().publishCount == 0);
}

ZERO_TEST(AudioTelemetry, SnapshotPeakIsInDbfsAndSilenceIsFlagged) {
    LoadMeter m;
    m.configure(44100.0, 256);
    feedWindow(m, 0.001, 0.5f);
    auto s = makeTelemetrySnapshot(m, 2, 6, 0, 0, 44100, 256);
    ZERO_CHECK_NEAR(s.peakDbfs, -6.02f, 0.05f);
    ZERO_CHECK(s.hasSignal);
    feedWindow(m, 0.001, 0.0f);
    s = makeTelemetrySnapshot(m, 0, 6, 0, 0, 44100, 256);
    ZERO_CHECK(!s.hasSignal);
    ZERO_CHECK_NEAR(s.peakDbfs, -120.0f, 1e-6f);
}

ZERO_TEST(AudioTelemetry, OfflineBackendPublishesRealMeasurements) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create("sine");
    ZERO_CHECK(engine != nullptr);
    ZERO_CHECK(engine->initialize(44100.0, 256));
    OfflineAudioBackend backend;
    ZERO_CHECK(backend.open(engine.get(), 44100.0, 256));
    AudioTelemetrySnapshot s;
    ZERO_CHECK(backend.readTelemetry(s));
    ZERO_CHECK(s.publishCount == 0);                        // nothing before the first window
    engine->handleEvent(MidiEvent{MidiEventType::NoteOn, 0, 60, 100, 0, 0, {}});
    backend.renderFrames(44100);                            // 172 blocks = 4 windows
    ZERO_CHECK(backend.readTelemetry(s));
    ZERO_CHECK(s.publishCount >= 3);
    ZERO_CHECK(s.hasSignal);
    ZERO_CHECK(s.voicesActive >= 1);
    ZERO_CHECK(s.voicesCap == 8);                           // sine engine's declared polyphony
    ZERO_CHECK(s.sampleRate == 44100 && s.periodFrames == 256);
    ZERO_CHECK(s.loadPercent >= 0.0f && s.loadPercent < 1000.0f);
    ZERO_CHECK(s.worstBlockMs >= 0.0f);
    backend.close();
    ZERO_CHECK(backend.open(engine.get(), 44100.0, 256));   // re-opening clears what was published
    ZERO_CHECK(backend.readTelemetry(s) && s.publishCount == 0);
}

ZERO_TEST(AudioTelemetry, BridgeMapsAndTracksStaleness) {
    TelemetryBridge b;
    AudioTelemetrySnapshot s; // publishCount 0: backend not measuring yet
    auto t = b.convert(s, 0, false);
    ZERO_CHECK(!t.valid && t.state == ui::PanelAudioState::Waiting);

    s.publishCount = 1; s.loadPercent = 12.4f; s.worstBlockMs = 1.5f; s.peakDbfs = -9.0f;
    s.hasSignal = true; s.voicesActive = 2; s.voicesCap = 6; s.xruns = 3; s.sampleRate = 44100; s.periodFrames = 256;
    t = b.convert(s, 100, false);
    ZERO_CHECK(t.valid && !t.stale && t.state == ui::PanelAudioState::Active);
    ZERO_CHECK(t.renderLoadPercent == 12);                  // rounded
    ZERO_CHECK(t.voicesActive == 2 && t.voicesCap == 6 && t.xruns == 3);
    ZERO_CHECK(t.periodFrames == 256 && t.sampleRate == 44100);
    const auto gen = t.generation;
    // Same values a moment later (and a new publication count): the panel must not redraw.
    s.publishCount = 2;
    t = b.convert(s, 300, false);
    ZERO_CHECK(t.generation == gen);
    // A shown value changes: generation moves on.
    s.loadPercent = 55.0f;
    s.publishCount = 3;                                     // a fresh publication at t = 500
    t = b.convert(s, 500, false);
    ZERO_CHECK(t.generation != gen && t.renderLoadPercent == 55);
    // The audio loop stops publishing: after kStaleMs the snapshot is flagged stale (and redrawn once).
    const auto gen2 = t.generation;
    t = b.convert(s, 500 + TelemetryBridge::kStaleMs - 1, false);
    ZERO_CHECK(!t.stale && t.generation == gen2);
    t = b.convert(s, 500 + TelemetryBridge::kStaleMs + 50, false);
    ZERO_CHECK(t.stale && t.generation != gen2);
    // Extremes and the MIDI overflow latch.
    s.publishCount = 4; s.loadPercent = 5000.0f;
    t = b.convert(s, 5000, true);
    ZERO_CHECK(t.renderLoadPercent == 999 && !t.stale && t.eventDrops == 1);
    s.loadPercent = -3.0f; s.publishCount = 5;
    ZERO_CHECK(b.convert(s, 5200, false).renderLoadPercent == 0);
}
