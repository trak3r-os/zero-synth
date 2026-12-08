#include "audio/offline_backend.h"
#include "core/engine_registry.h"
#include "engines/sine_engine.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

using namespace zero;

ZERO_TEST(Registry, BuiltinSineRegistered) {
    EngineRegistry::instance().registerBuiltinEngines();
    ZERO_CHECK(EngineRegistry::instance().has("sine"));
    auto e = EngineRegistry::instance().create("sine");
    ZERO_CHECK(e != nullptr);
    ZERO_CHECK(e->info().id == "sine");
    ZERO_CHECK(EngineRegistry::instance().create("nonexistent") == nullptr);
}

ZERO_TEST(SineEngine, ProducesAudioOnNote) {
    SineEngine engine;
    ZERO_CHECK(engine.initialize(48000.0, 256));
    engine.setParameter(sine_param::kAttack, 0.0f); // instant attack
    engine.setParameter(sine_param::kRelease, 0.5f);
    engine.noteOn(69, 1.0f);
    std::vector<float> l(256), r(256);
    engine.process(l.data(), r.data(), 256);
    double energy = 0.0;
    for (float s : l) energy += s * s;
    ZERO_CHECK(energy > 1e-4); // audible signal
    ZERO_CHECK(engine.activeVoiceCount() == 1);
}

ZERO_TEST(SineEngine, SilenceAfterRelease) {
    SineEngine engine;
    engine.initialize(48000.0, 256);
    engine.setParameter(sine_param::kAttack, 0.0f);
    engine.setParameter(sine_param::kRelease, 0.01f); // 10 ms
    engine.noteOn(69, 1.0f);
    engine.noteOff(69);
    std::vector<float> l(256), r(256);
    for (int b = 0; b < 20; ++b) engine.process(l.data(), r.data(), 256);
    double energy = 0.0;
    for (float s : l) energy += std::fabs(s);
    ZERO_CHECK(energy < 1e-3);
    ZERO_CHECK(engine.activeVoiceCount() == 0);
}

ZERO_TEST(SineEngine, Polyphony) {
    SineEngine engine;
    engine.initialize(48000.0, 256);
    for (int n = 60; n < 68; ++n) engine.noteOn(n, 0.8f);
    ZERO_CHECK(engine.activeVoiceCount() == 8);
    std::vector<float> l(256), r(256);
    engine.process(l.data(), r.data(), 256);
    double energy = 0.0;
    for (float s : l) energy += s * s;
    ZERO_CHECK(energy > 1e-3);
}

ZERO_TEST(SineEngine, NoNaNInfOutput) {
    SineEngine engine;
    engine.initialize(48000.0, 256);
    engine.noteOn(69, 1.0f);
    engine.handleEvent(MidiEvent{MidiEventType::PitchBend, 0, 0, 0, 8191, 0, {}});
    std::vector<float> l(256), r(256);
    for (int b = 0; b < 50; ++b) {
        engine.process(l.data(), r.data(), 256);
        for (unsigned i = 0; i < 256; ++i) {
            ZERO_CHECK(!std::isnan(l[i]) && !std::isinf(l[i]));
            ZERO_CHECK(!std::isnan(r[i]) && !std::isinf(r[i]));
            ZERO_CHECK(l[i] >= -1.5f && l[i] <= 1.5f);
        }
    }
}

ZERO_TEST(SineEngine, AllNotesOffCC) {
    SineEngine engine;
    engine.initialize(48000.0, 256);
    engine.noteOn(60, 1.0f);
    engine.noteOn(64, 1.0f);
    MidiEvent cc{MidiEventType::ControlChange, 0, 123, 0, 0, 0, {}};
    engine.handleEvent(cc);
    ZERO_CHECK(engine.activeVoiceCount() == 0);
}

ZERO_TEST(OfflineBackend, RendersWav) {
    SineEngine engine;
    OfflineAudioBackend backend;
    bool ok = backend.renderToFile(&engine, 48000.0, 256, 0.25, "/tmp/zero_test_render.wav");
    ZERO_CHECK(ok);
    // Verify WAV header.
    FILE* f = std::fopen("/tmp/zero_test_render.wav", "rb");
    ZERO_CHECK(f != nullptr);
    if (f) {
        char hdr[44];
        ZERO_CHECK(std::fread(hdr, 1, 44, f) == 44);
        ZERO_CHECK(std::memcmp(hdr, "RIFF", 4) == 0);
        ZERO_CHECK(std::memcmp(hdr + 8, "WAVE", 4) == 0);
        std::fclose(f);
    }
}

ZERO_TEST(OfflineBackend, ScheduledEventsProduceAudibleNoteAndRelease) {
    // Regression: a note scheduled at frame 0 must survive engine
    // initialization inside renderToFile (the old silent smoke render).
    SineEngine engine;
    OfflineAudioBackend backend;
    const double sr = 44100.0;
    const unsigned long total = 44100; // 1 s
    std::vector<std::pair<unsigned long, MidiEvent>> events = {
        {0, MidiEvent{MidiEventType::NoteOn, 0, 69, 110, 0, 0, {}}},
        {static_cast<unsigned long>(total * 0.5),
         MidiEvent{MidiEventType::NoteOff, 0, 69, 0, 0, 0, {}}},
    };
    bool ok = backend.renderToFile(&engine, sr, 256, 1.0, "/tmp/zero_test_events.wav", events);
    ZERO_CHECK(ok);
    const AudioBackendStats& st = backend.stats();
    ZERO_CHECK(st.framesRendered == total);
    ZERO_CHECK(st.peakLevel > 0.05f); // audible, not silent
    ZERO_CHECK(st.clipCount == 0);
}

ZERO_TEST(Preset, RoundTrip) {
    Preset p;
    p.name = "Acid Bass";
    p.engineId = "sine";
    p.parameters[1] = 0.25f;
    p.parameters[74] = 0.74f;
    std::string text = presetToJson(p);
    Preset q;
    std::string err;
    ZERO_CHECK(presetFromJson(text, q, err));
    ZERO_CHECK(q.name == "Acid Bass");
    ZERO_CHECK(q.engineId == "sine");
    ZERO_CHECK_NEAR(q.parameters.at(1), 0.25f, 1e-5f);
    ZERO_CHECK_NEAR(q.parameters.at(74), 0.74f, 1e-5f);
}

ZERO_TEST(Preset, RejectsBadVersion) {
    std::string text = R"({"version": 99, "name": "x", "engine": "sine", "parameters": {}})";
    Preset q;
    std::string err;
    ZERO_CHECK(!presetFromJson(text, q, err));
}

ZERO_TEST(Preset, RejectsMalformedJson) {
    Preset q;
    std::string err;
    ZERO_CHECK(!presetFromJson("{not json", q, err));
    ZERO_CHECK(!presetFromJson("{\"version\": 1}", q, err)); // missing name/engine
}

ZERO_TEST(SineEngine, ChordEqualsSumOfSingles) {
    // Regression: voice mixing must accumulate, not overwrite the scratch buffer.
    auto renderNote = [&](int note, std::vector<float>& l, std::vector<float>& r, unsigned int frames) {
        SineEngine e;
        e.initialize(48000.0, 256);
        e.setParameter(sine_param::kAttack, 0.0f);
        e.setParameter(sine_param::kRelease, 1.0f);
        e.noteOn(note, 0.9f);
        l.assign(frames, 0.0f);
        r.assign(frames, 0.0f);
        for (unsigned int off = 0; off < frames; off += 256) {
            unsigned int n = std::min(256u, frames - off);
            std::vector<float> bl(256, 0.0f), br(256, 0.0f);
            e.process(bl.data(), br.data(), n);
            for (unsigned int i = 0; i < n; ++i) {
                l[off + i] = bl[i];
                r[off + i] = br[i];
            }
        }
    };
    const unsigned int N = 2048;
    std::vector<float> l60, r60, l64, r64, lChord, rChord;
    renderNote(60, l60, r60, N);
    renderNote(64, l64, r64, N);
    {
        SineEngine e;
        e.initialize(48000.0, 256);
        e.setParameter(sine_param::kAttack, 0.0f);
        e.setParameter(sine_param::kRelease, 1.0f);
        e.noteOn(60, 0.9f);
        e.noteOn(64, 0.9f);
        lChord.assign(N, 0.0f);
        rChord.assign(N, 0.0f);
        for (unsigned int off = 0; off < N; off += 256) {
            unsigned int n = std::min(256u, N - off);
            std::vector<float> bl(256, 0.0f), br(256, 0.0f);
            e.process(bl.data(), br.data(), n);
            for (unsigned int i = 0; i < n; ++i) {
                lChord[off + i] = bl[i];
                rChord[off + i] = br[i];
            }
        }
    }
    // Chord must differ from each single note (i.e. voices accumulated).
    double d60 = 0.0, d64 = 0.0, dSum = 0.0;
    for (unsigned int i = 256; i < N; ++i) { // skip attack transient
        d60 += std::fabs(lChord[i] - l60[i]);
        d64 += std::fabs(lChord[i] - l64[i]);
        dSum += std::fabs(lChord[i] - (l60[i] + l64[i]));
    }
    ZERO_CHECK(d60 > 1.0); // chord is not just note 60
    ZERO_CHECK(d64 > 1.0); // chord is not just note 64
    ZERO_CHECK(dSum < 1e-2); // chord == sum of the two single renders
}

ZERO_TEST(SineEngine, SustainPedalHoldsNote) {
    SineEngine engine;
    engine.initialize(48000.0, 256);
    engine.setParameter(sine_param::kAttack, 0.0f);
    engine.setParameter(sine_param::kRelease, 0.1f); // 100 ms release
    engine.handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 64, 127, 0, 0, {}}); // pedal down
    engine.noteOn(69, 1.0f);
    engine.noteOff(69);
    double energy = 0.0;
    for (int b = 0; b < 4; ++b) {
        std::vector<float> bl(256, 0.0f), br(256, 0.0f);
        engine.process(bl.data(), br.data(), 256);
        for (float s : bl) energy += s * s;
    }
    ZERO_CHECK(energy > 1e-3); // still sounding while pedal held
    ZERO_CHECK(engine.activeVoiceCount() == 1);
    // Pedal up -> release begins.
    engine.handleEvent(MidiEvent{MidiEventType::ControlChange, 0, 64, 0, 0, 0, {}});
    ZERO_CHECK(engine.activeVoiceCount() == 1); // releasing counts as active
    for (int b = 0; b < 100; ++b) { // 100*256 = 25600 samples > 4800 needed for 100 ms
        std::vector<float> bl(256, 0.0f), br(256, 0.0f);
        engine.process(bl.data(), br.data(), 256);
    }
    ZERO_CHECK(engine.activeVoiceCount() == 0); // released to silence after pedal up
}

ZERO_TEST(SineEngine, DefaultTuningIsA440) {
    SineEngine engine;
    engine.initialize(48000.0, 256);
    engine.setParameter(sine_param::kAttack, 0.0f);
    engine.setParameter(sine_param::kRelease, 1.0f);
    engine.noteOn(69, 1.0f); // A4
    std::vector<float> l(48000), r(48000);
    for (unsigned int off = 0; off < 48000; off += 256) {
        unsigned int n = std::min(256u, 48000u - off);
        std::vector<float> bl(n, 0.0f), br(n, 0.0f);
        engine.process(bl.data(), br.data(), n);
        for (unsigned int i = 0; i < n; ++i) l[off + i] = bl[i];
    }
    int crossings = 0;
    for (unsigned int i = 4801; i < 48000; ++i)
        if (l[i - 1] <= 0.0f && l[i] > 0.0f) ++crossings;
    double estFreq = crossings * 48000.0 / (48000.0 - 4800.0);
    ZERO_CHECK_NEAR(estFreq, 440.0, 3.0);
}

ZERO_TEST(SineEngine, GlideIndependentOfBlockSize) {
    auto renderGlide = [&](unsigned int block) {
        SineEngine e;
        e.initialize(48000.0, 1024);
        e.setParameter(sine_param::kAttack, 0.0f);
        e.setParameter(sine_param::kGlide, 0.2f); // 200 ms glide
        e.noteOn(60, 1.0f);
        std::vector<float> out(4096, 0.0f);
        e.noteOn(72, 1.0f); // glide target
        for (unsigned int off = 0; off < 4096; off += block) {
            unsigned int n = std::min(block, 4096u - off);
            std::vector<float> bl(1024, 0.0f), br(1024, 0.0f);
            e.process(bl.data(), br.data(), n);
            for (unsigned int i = 0; i < n; ++i) out[off + i] = bl[i];
        }
        return out;
    };
    auto a = renderGlide(64);
    auto b = renderGlide(256);
    double diff = 0.0;
    for (unsigned int i = 0; i < 4096; ++i) diff += std::fabs(a[i] - b[i]);
    ZERO_CHECK(diff < 1e-2); // same glide curve regardless of block size
}

ZERO_TEST(Preset, ApplyToEngine) {
    SineEngine engine;
    engine.initialize(48000.0, 256);
    Preset p;
    p.name = "Quiet";
    p.engineId = "sine";
    p.parameters[sine_param::kVolume] = 0.1f;
    // Apply through the engine's parameter set via setParameter path.
    engine.setParameter(sine_param::kVolume, p.parameters.at(sine_param::kVolume));
    ZERO_CHECK_NEAR(engine.getParameter(sine_param::kVolume), 0.1f, 1e-6f);
}
