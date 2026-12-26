// ZERO-OS — engine-bench: worst-case render cost per engine.
// Holds the engine's full polyphony (maxVoices notes, low and high) and
// measures CPU time per rendered second. Runs on the dev host and on the Pi:
// on the Pi the load column is a measurement, on the host it is an ESTIMATE
// (host time x --factor) and must never be quoted as a Pi result.
//
// Usage: zero-engine-bench [--engine ID] [--presets DIR] [--factor N] [--fx] [--init] [--limit PCT]
//   --fx     also switch on every unit of the effects rack
//   --init   also print the time initialize() takes (best of 3 instances)
//   --limit  exit 1 if any render is above PCT % load
#include "core/engine_registry.h"
#include "core/fp_mode.h"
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

double threadCpu() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
}

// Fraction of real time used while all voices sound (best of several slices,
// which removes scheduler noise).
double load(SynthEngine& e) {
    constexpr unsigned kBlock = 256;
    static const int kNotes[] = {36, 43, 48, 52, 55, 60, 64, 67, 72, 76, 79, 84, 40, 47, 59, 71};
    const unsigned voices = std::min<unsigned>(16u, std::max(1u, e.info().maxVoices));
    std::vector<float> l(kBlock), r(kBlock);
    double best = 1e9;
    for (int slice = 0; slice < 6; ++slice) {
        for (unsigned i = 0; i < voices; ++i) e.noteOn(kNotes[i], 0.9f, 0);
        const unsigned blocks = 44; // ~0.25 s
        const double t0 = threadCpu();
        for (unsigned b = 0; b < blocks; ++b) {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            e.process(l.data(), r.data(), kBlock);
        }
        best = std::min(best, (threadCpu() - t0) / (blocks * kBlock / 44100.0));
    }
    return best;
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

int main(int argc, char** argv) {
    std::string only, presets;
#if defined(__arm__)
    double factor = 1.0;
#else
    double factor = 30.0; // conservative host -> Pi Zero ratio, see docs/PERFORMANCE.md
#endif
    double limit = 0.0;
    bool fx = false, init = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--engine") only = next();
        else if (a == "--presets") presets = next();
        else if (a == "--factor") factor = std::atof(next().c_str());
        else if (a == "--limit") limit = std::atof(next().c_str());
        else if (a == "--fx") fx = true;
        else if (a == "--init") init = true;
        else { std::fprintf(stderr, "usage: %s [--engine ID] [--presets DIR] [--factor N] [--fx] [--init] [--limit PCT]\n", argv[0]); return 2; }
    }
    enableFlushToZero();
    EngineRegistry::instance().registerBuiltinEngines();
    std::printf("%-34s %6s %8s %10s\n", "render", "voices", "xRT", factor == 1.0 ? "load %" : "est.Pi %");
    int over = 0;
    auto run = [&](const std::string& label, const std::string& id, const std::string& text) {
        auto e = EngineRegistry::instance().create(id);
        std::string err;
        if (!e || !e->initialize(44100.0, 256) || (!text.empty() && !loadPresetIntoEngine(text, *e, err))) {
            std::printf("%-34s failed: %s\n", label.c_str(), err.c_str());
            ++over;
            return;
        }
        if (fx)
            for (ParameterId p : {101u, 102u, 103u, 104u, 107u, 109u}) e->setParameter(p, 0.5f);
        const double x = load(*e);
        const double pct = x * factor * 100.0;
        const bool bad = limit > 0.0 && pct > limit;
        over += bad;
        std::printf("%-34s %6u %8.1f %10.1f%s\n", label.c_str(), e->info().maxVoices, 1.0 / x, pct, bad ? "  OVER" : "");
    };
    for (const auto& id : EngineRegistry::instance().engineIds()) {
        if (!only.empty() && only != id) continue;
        run(id, id, "");
        if (init) {
            double best = 1e9;
            for (int i = 0; i < 3; ++i) {
                auto e = EngineRegistry::instance().create(id);
                const double t0 = threadCpu();
                if (e && e->initialize(44100.0, 256)) best = std::min(best, threadCpu() - t0);
            }
            std::printf("%-34s initialize() %.1f ms\n", id.c_str(), best * 1000.0);
        }
        if (presets.empty() || !fs::exists(fs::path(presets) / id)) continue;
        std::vector<fs::path> files;
        for (const auto& ent : fs::directory_iterator(fs::path(presets) / id))
            if (ent.path().extension() == ".json") files.push_back(ent.path());
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            const std::string text = readFile(f);
            Preset p;
            std::string err;
            if (presetFromJson(text, p, err)) run(id + "/" + f.stem().string(), p.engineId, text);
        }
    }
    return over == 0 ? 0 : 1;
}
