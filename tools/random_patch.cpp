// ZERO-OS — random-patch: roll new patches for an engine from the command line
// with the same randomizer as the panel, and save them as presets.
//
// Usage: zero-random-patch --engine ID --presets DIR --out DIR
//                          [--count N] [--seed N] [--mode new|mutate|wild|section]
//                          [--section NAME] [--from preset.json] [--limit PCT]
//   --from   the current sound for mutate and section (default: first preset)
//   --limit  highest load of a chord in % of real time (default 65)
#include "core/engine_registry.h"
#include "core/patch_randomizer.h"
#include "presets/preset.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace zero;
namespace fs = std::filesystem;

namespace {
bool load(const fs::path& path, Preset& p) {
    std::ifstream f(path);
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string err;
    return f && presetFromJson(ss.str(), p, err);
}
} // namespace

int main(int argc, char** argv) {
    std::string engineId, presets = "presets", out, mode = "new", section, from;
    unsigned count = 1, seed = 1;
    float limit = 65.0f;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i], v = argv[i + 1];
        if (a == "--engine") engineId = v;
        else if (a == "--presets") presets = v;
        else if (a == "--out") out = v;
        else if (a == "--count") count = static_cast<unsigned>(std::atoi(v.c_str()));
        else if (a == "--seed") seed = static_cast<unsigned>(std::strtoul(v.c_str(), nullptr, 10));
        else if (a == "--mode") mode = v;
        else if (a == "--section") section = v;
        else if (a == "--from") from = v;
        else if (a == "--limit") limit = static_cast<float>(std::atof(v.c_str()));
    }
    EngineRegistry::instance().registerBuiltinEngines();
    auto scratch = EngineRegistry::instance().create(engineId);
    if (!scratch || out.empty()) {
        std::fprintf(stderr, "usage: zero-random-patch --engine ID --presets DIR --out DIR [--count N] [--seed N] "
                             "[--mode new|mutate|wild|section] [--section NAME] [--from preset.json] [--limit PCT]\n");
        return 2;
    }
    if (!scratch->initialize(44100.0, 256)) return 1;

    PatchRandomizer dice(seed);
    dice.setEngine(std::move(scratch), 44100.0);
    dice.setLoadLimit(0.01f * limit);
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(fs::path(presets) / engineId, ec))
        if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    PatchRandomizer::Values current;
    for (const fs::path& f : files) {
        Preset p;
        if (!load(f, p) || p.engineId != engineId) continue;
        if (current.empty()) current = p.parameters;
        dice.addParent(p.parameters);
    }
    if (!from.empty()) {
        Preset p;
        if (!load(from, p) || p.engineId != engineId) { std::fprintf(stderr, "cannot use %s\n", from.c_str()); return 1; }
        current = p.parameters;
    }

    using Mode = PatchRandomizer::Mode;
    const Mode m = mode == "wild" ? Mode::Wild : mode == "mutate" ? Mode::Mutate : mode == "section" ? Mode::Section : Mode::New;
    fs::create_directories(out, ec);
    for (unsigned n = 0; n < count; ++n) {
        timespec a{}, b{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
        dice.begin(m, current, section);
        while (!dice.step()) {}
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        Preset p;
        p.name = dice.name();
        p.engineId = engineId;
        for (const auto& w : dice.result()) p.parameters[w.first] = w.second;
        char file[32];
        std::snprintf(file, sizeof file, "roll_%03u.json", n);
        std::ofstream(fs::path(out) / file) << presetToJson(p);
        std::printf("%s  %-16s %6.1f dBFS  %u tried  %.0f ms\n", file, p.name.c_str(), static_cast<double>(dice.levelDb()), dice.candidatesTried(),
                    1000.0 * static_cast<double>(b.tv_sec - a.tv_sec) + 1.0e-6 * static_cast<double>(b.tv_nsec - a.tv_nsec));
    }
    return 0;
}
