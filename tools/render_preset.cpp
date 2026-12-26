// ZERO-OS — render-preset: render a fixed MIDI phrase with a given engine +
// factory/user preset to a WAV, with velocity variation and an optional
// macro sweep. Used to produce comparable demo renders.
// Usage:
//   zero-render-preset --engine <id> --preset <file.json> --out <file.wav>
//                      [--seconds N] [--velocity-sweep] [--macro-sweep] [--legato]
//                      [--phrase "t:note:vel:dur,..."] [--set id=value ...]
// --phrase replaces the built-in notes (seconds, MIDI note, 0..1, seconds);
// --set writes a normalized parameter after the preset was loaded.
// --legato holds each note 1.5x the beat, so consecutive notes overlap (glide).
#include "core/engine_registry.h"
#include "presets/preset.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "audio/wav_writer.h"

using namespace zero;

namespace {
std::string readTextFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
} // namespace

int main(int argc, char** argv) {
    std::string engineId = "westcoast", presetPath, outPath = "demo.wav";
    double seconds = 4.0;
    std::vector<std::pair<ParameterId, float>> sets;
    struct PhraseEvent { unsigned long frame; bool on; int note; float vel; };
    std::vector<PhraseEvent> phrase;
    bool velSweep = false, macroSweep = false, legato = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return std::string(argv[++i]); };
        if (a == "--engine" && i + 1 < argc) engineId = next();
        else if (a == "--preset" && i + 1 < argc) presetPath = next();
        else if (a == "--out" && i + 1 < argc) outPath = next();
        else if (a == "--seconds" && i + 1 < argc) seconds = std::atof(next().c_str());
        else if (a == "--set" && i + 1 < argc) {
            unsigned id = 0;
            float v = 0.0f;
            if (std::sscanf(next().c_str(), "%u=%f", &id, &v) == 2) sets.push_back({id, v});
        } else if (a == "--phrase" && i + 1 < argc) {
            std::stringstream ss(next());
            std::string item;
            while (std::getline(ss, item, ',')) {
                double t = 0, d = 0;
                int note = 60;
                float vel = 0.9f;
                if (std::sscanf(item.c_str(), "%lf:%d:%f:%lf", &t, &note, &vel, &d) != 4) {
                    std::fprintf(stderr, "bad phrase item '%s'\n", item.c_str());
                    return 1;
                }
                phrase.push_back({static_cast<unsigned long>(t * 44100.0), true, note, vel});
                phrase.push_back({static_cast<unsigned long>((t + d) * 44100.0), false, note, 0.0f});
            }
            std::stable_sort(phrase.begin(), phrase.end(),
                             [](const PhraseEvent& x, const PhraseEvent& y) { return x.frame < y.frame; });
        }
        else if (a == "--velocity-sweep") velSweep = true;
        else if (a == "--macro-sweep") macroSweep = true;
        else if (a == "--legato") legato = true;
    }

    EngineRegistry::instance().registerBuiltinEngines();
    auto engine = EngineRegistry::instance().create(engineId);
    if (!engine) {
        std::fprintf(stderr, "unknown engine '%s'\n", engineId.c_str());
        return 1;
    }
    const double sr = 44100.0;
    const unsigned int block = 256;
    if (!engine->initialize(sr, block)) {
        std::fprintf(stderr, "engine init failed\n");
        return 1;
    }
    if (!presetPath.empty()) {
        std::string text = readTextFile(presetPath);
        std::string err;
        // Same validated loader as the daemon: rejects a preset whose engine
        // id does not match before any parameter is applied.
        if (!loadPresetIntoEngine(text, *engine, err)) {
            std::fprintf(stderr, "preset rejected: %s\n", err.c_str());
            return 1;
        }
        Preset p;
        if (presetFromJson(text, p, err)) std::printf("preset: %s\n", p.name.c_str());
    }

    for (const auto& kv : sets) engine->setParameter(kv.first, kv.second);

    // Fixed phrase: C minor pentatonic, 8th notes at 120 BPM.
    const int notes[] = {60, 63, 65, 67, 65, 63, 60, 58};
    const double beat = 0.25; // 120 BPM 8th notes
    const unsigned long total = static_cast<unsigned long>(seconds * sr);
    const unsigned long beatFrames = static_cast<unsigned long>(beat * sr);
    // Legato: each note is held 1.5 beats while the next one starts at the
    // next beat -> explicit note overlaps (glide/portamento is audible).
    // Detached: held 0.9 beats -> small gaps between notes.
    const unsigned long noteLen =
        static_cast<unsigned long>((legato ? 1.5 : 0.9) * beat * sr);

    WavWriter wav;
    if (!wav.open(outPath, static_cast<unsigned int>(sr), 2, 16)) {
        std::fprintf(stderr, "cannot open %s\n", outPath.c_str());
        return 1;
    }
    std::vector<float> l(block), r(block), interleaved(block * 2);
    unsigned long rendered = 0;
    int noteIdx = 0;
    int heldNote = -1;
    unsigned long noteStart = 0;
    unsigned long nextOn = 0;
    float peak = 0.0f;
    double sumSq = 0.0;

    while (rendered < total) {
        unsigned int n = static_cast<unsigned int>(std::min<unsigned long>(block, total - rendered));
        // A new note starts every beat; the previous note is released when its
        // own length elapses (legato => it is still held when the next starts).
        for (static std::size_t next = 0; next < phrase.size() && phrase[next].frame < rendered + n; ++next) {
            if (phrase[next].on) engine->noteOn(phrase[next].note, phrase[next].vel);
            else engine->noteOff(phrase[next].note);
        }
        if (phrase.empty() && rendered >= nextOn) {
            // Velocity sweep: alternate soft/loud so timbre change is audible.
            float vel = velSweep ? ((noteIdx % 2 == 0) ? 0.25f : 1.0f) : 0.9f;
            engine->noteOn(notes[noteIdx % 8], vel);
            heldNote = notes[noteIdx % 8];
            noteStart = rendered;
            ++noteIdx;
            nextOn = rendered + beatFrames;
        }
        if (heldNote >= 0 && rendered - noteStart >= noteLen) {
            engine->noteOff(heldNote);
            heldNote = -1;
        }
        if (macroSweep) {
            // Sweep macro 21 (21..24) across the render for automation demos.
            float t = static_cast<float>(rendered) / total;
            engine->setParameter(21, t);
            engine->setParameter(22, 1.0f - t);
        }
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        engine->process(l.data(), r.data(), n);
        for (unsigned int i = 0; i < n; ++i) {
            interleaved[2 * i] = std::clamp(l[i], -1.0f, 1.0f);
            interleaved[2 * i + 1] = std::clamp(r[i], -1.0f, 1.0f);
            peak = std::max(peak, std::max(std::fabs(static_cast<float>(interleaved[2 * i])),
                                            std::fabs(static_cast<float>(interleaved[2 * i + 1]))));
            sumSq += static_cast<double>(interleaved[2 * i]) * interleaved[2 * i] +
                     static_cast<double>(interleaved[2 * i + 1]) * interleaved[2 * i + 1];
        }
        wav.write(interleaved.data(), n);
        rendered += n;
    }
    wav.close();
    double rms = std::sqrt(sumSq / std::max(1.0, static_cast<double>(rendered) * 2.0));
    std::printf("rendered %.2f s -> %s (engine=%s)\n", seconds, outPath.c_str(), engineId.c_str());
    std::printf("stats: peak=%.4f (%.2f dBFS) rms=%.4f (%.2f dBFS)\n", peak,
                20.0 * std::log10(std::max(static_cast<double>(peak), 1e-9)), rms,
                20.0 * std::log10(std::max(rms, 1e-9)));
    return 0;
}
