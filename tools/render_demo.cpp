// ZERO-OS — render-demo: renders a short musical demo with an engine to a
// WAV file. Usage:
//   zero-render-demo [output.wav] [seconds] [engine]
// Works on any host (no audio hardware needed): MIDI notes -> engine -> WAV.
#include "audio/offline_backend.h"
#include "core/engine_registry.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace zero;

int main(int argc, char** argv) {
    std::string outPath = argc > 1 ? argv[1] : "zero_demo.wav";
    double seconds = argc > 2 ? std::atof(argv[2]) : 4.0;
    std::string engineId = argc > 3 ? argv[3] : "sine";

    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create(engineId);
    if (!engine) {
        std::fprintf(stderr, "unknown engine '%s'\n", engineId.c_str());
        return 1;
    }

    const double sr = 48000.0;
    const unsigned int block = 256;
    if (!engine->initialize(sr, block)) {
        std::fprintf(stderr, "engine failed to initialize at %.0f Hz\n", sr);
        return 1;
    }

    OfflineAudioBackend backend;
    if (!backend.open(engine.get(), sr, block)) {
        std::fprintf(stderr, "failed to open offline backend\n");
        return 1;
    }

    // Demo melody: C minor pentatonic phrase, quarter notes at 120 BPM.
    const int notes[] = {60, 63, 65, 67, 65, 63, 60, 58};
    const double beat = 0.5; // seconds per quarter at 120 BPM
    const unsigned long total = static_cast<unsigned long>(seconds * sr);
    const unsigned long noteLen = static_cast<unsigned long>(beat * sr);

    std::vector<float> left(block), right(block);
    unsigned long rendered = 0;
    int noteIdx = 0;
    unsigned long noteStart = 0;
    bool noteHeld = false;

    WavWriter wav;
    if (!wav.open(outPath, static_cast<unsigned int>(sr), 2, 16)) {
        std::fprintf(stderr, "cannot open %s for writing\n", outPath.c_str());
        return 1;
    }
    std::vector<float> interleaved(block * 2);

    while (rendered < total) {
        unsigned int n = static_cast<unsigned int>(std::min<unsigned long>(block, total - rendered));
        if (!noteHeld && noteStart + noteLen <= rendered + n) {
            // trigger next note at the right offset (approximated to block boundary)
            engine->noteOn(notes[noteIdx % 8], 0.9f);
            noteHeld = true;
            noteStart = rendered;
            ++noteIdx;
        }
        if (noteHeld && rendered - noteStart >= noteLen) {
            engine->noteOff(notes[(noteIdx - 1) % 8]);
            noteHeld = false;
        }
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        engine->process(left.data(), right.data(), n);
        for (unsigned int i = 0; i < n; ++i) {
            interleaved[2 * i] = left[i];
            interleaved[2 * i + 1] = right[i];
        }
        wav.write(interleaved.data(), n);
        rendered += n;
    }
    wav.close();
    backend.close();

    const auto& st = backend.stats();
    std::printf("rendered %.2f s (%lu frames) -> %s\n", seconds, wav.framesWritten(), outPath.c_str());
    std::printf("max block time: %.3f ms, clips: %u\n", st.maxBlockSeconds * 1000.0, st.clipCount);
    return 0;
}
