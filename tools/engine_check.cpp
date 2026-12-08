// ZERO-OS — engine-check: render a fixed musical phrase through every
// registered engine (default patch and, with --presets, every factory preset),
// write one WAV per render and print a verdict table. Runs identically on the
// dev host and on the Pi Zero, so the same command gives comparable numbers.
//
// Usage:
//   zero-engine-check [--out DIR] [--presets DIR] [--engine ID] [--seconds N] [--no-ftz]
//
// Like the daemon's ALSA audio thread, flush-to-zero is enabled before rendering
// (denormal tails trap on the Pi's VFP11); --no-ftz shows what it costs without.
//
// Per render it reports: finite samples, peak, RMS, DC offset, silence after
// release (must decay after the last note-off), and the real-time factor (audio seconds / CPU seconds) measured on
// the process CPU clock. Exit status is non-zero if any render FAILs.
// Verdicts are mechanical signal checks, not a judgement of how it sounds.
#include "audio/wav_writer.h"
#include "core/engine_registry.h"
#include "core/fp_mode.h"
#include "presets/preset.h"

#include <algorithm>
#include <chrono>
#include <cmath>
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

struct Event {
    double t;  // seconds
    bool on;
    int note;
    float vel;
};

// 5 s phrase: arpeggio, a 4-note chord, a held low note, all released by 5 s.
std::vector<Event> phrase() {
    std::vector<Event> e;
    const int arp[] = {48, 51, 55, 60, 63, 67, 72, 67};
    for (int i = 0; i < 8; ++i) {
        e.push_back({i * 0.25, true, arp[i], 0.5f + 0.06f * i});
        e.push_back({i * 0.25 + 0.2, false, arp[i], 0});
    }
    for (int n : {43, 55, 59, 62}) e.push_back({2.2, true, n, 0.85f});
    for (int n : {43, 55, 59, 62}) e.push_back({3.7, false, n, 0});
    e.push_back({4.0, true, 36, 1.0f});
    e.push_back({4.8, false, 36, 0});
    std::sort(e.begin(), e.end(), [](const Event& a, const Event& b) { return a.t < b.t; });
    return e;
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

double cpuSeconds() { return static_cast<double>(std::clock()) / CLOCKS_PER_SEC; }

struct Result {
    std::string label;
    bool finite = true;
    float peak = 0.0f;
    double rms = 0.0, dc = 0.0, tailPeak = 0.0, relPeak = 0.0, rtf = 0.0;
    std::string verdict;
};

Result renderOne(const std::string& label, SynthEngine& e, double seconds, const std::string& wavPath) {
    constexpr double sr = 44100.0;
    constexpr unsigned int block = 256;
    Result r;
    r.label = label;
    const auto ev = phrase();
    const unsigned long total = static_cast<unsigned long>(seconds * sr);
    std::vector<float> l(block), rr(block), inter(block * 2);
    std::size_t next = 0;
    double sumSq = 0.0, sum = 0.0, cpu = 0.0;
    const unsigned long relFrom = static_cast<unsigned long>(4.85 * sr), relTo = static_cast<unsigned long>(5.10 * sr);
    unsigned long n = 0, tailFrom = static_cast<unsigned long>((seconds - 0.25) * sr);
    WavWriter wav;
    if (!wavPath.empty()) wav.open(wavPath, 44100, 2, 16);
    for (unsigned long off = 0; off < total; off += block) {
        const unsigned int frames = static_cast<unsigned int>(std::min<unsigned long>(block, total - off));
        const double tEnd = (off + frames) / sr;
        while (next < ev.size() && ev[next].t < tEnd) {
            if (ev[next].on) e.noteOn(ev[next].note, ev[next].vel, 0);
            else e.noteOff(ev[next].note, 0);
            ++next;
        }
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(rr.begin(), rr.end(), 0.0f);
        const double c0 = cpuSeconds();
        e.process(l.data(), rr.data(), frames);
        cpu += cpuSeconds() - c0;
        for (unsigned int i = 0; i < frames; ++i) {
            for (float v : {l[i], rr[i]}) {
                if (!std::isfinite(v)) { r.finite = false; continue; }
                r.peak = std::max(r.peak, std::fabs(v));
                sumSq += static_cast<double>(v) * v;
                sum += v;
                if (off + i >= tailFrom) r.tailPeak = std::max<double>(r.tailPeak, std::fabs(v));
                // window right after the last note-off (phrase releases everything by 4.8 s)
                if (off + i >= relFrom && off + i < relTo) r.relPeak = std::max<double>(r.relPeak, std::fabs(v));
            }
            inter[2 * i] = std::isfinite(l[i]) ? l[i] : 0.0f;
            inter[2 * i + 1] = std::isfinite(rr[i]) ? rr[i] : 0.0f;
        }
        if (wav.isOpen()) wav.write(inter.data(), frames);
        n += frames * 2;
    }
    wav.close();
    r.rms = std::sqrt(sumSq / std::max<unsigned long>(1, n));
    r.dc = sum / std::max<unsigned long>(1, n);
    // CPU clock granularity can be coarse on a slow board: guard the divide.
    r.rtf = cpu > 0.0 ? seconds / cpu : 0.0;
    std::string why;
    if (!r.finite) why += "NaN/inf ";
    if (r.peak > 1.0f) why += "clips(>1.0) ";
    if (r.rms < 1e-4) why += "silent ";
    if (std::fabs(r.dc) > 0.02) why += "DC ";
    // A long release/ring is legitimate; a note that does not decay after note-off is not.
    if (r.tailPeak > 1e-3 && r.tailPeak > 0.85 * r.relPeak) why += "note-not-decaying ";
    if (r.rtf > 0.0 && r.rtf < 1.0) why += "slower-than-realtime ";
    r.verdict = why.empty() ? "ok" : "FAIL: " + why;
    return r;
}

} // namespace

int main(int argc, char** argv) {
    std::string outDir, presetsDir, only;
    double seconds = 10.0; // the phrase releases everything by 4.8 s; leave time for long releases
    bool ftz = true;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--out") outDir = next();
        else if (a == "--presets") presetsDir = next();
        else if (a == "--engine") only = next();
        else if (a == "--no-ftz") ftz = false;
        else if (a == "--seconds") seconds = std::atof(next().c_str());
        else {
            std::fprintf(stderr, "usage: %s [--out DIR] [--presets DIR] [--engine ID] [--seconds N] [--no-ftz]\n", argv[0]);
            return 2;
        }
    }
    if (ftz) enableFlushToZero();
    if (!outDir.empty()) fs::create_directories(outDir);
    EngineRegistry::instance().registerBuiltinEngines();

    std::vector<Result> results;
    for (const auto& id : EngineRegistry::instance().engineIds()) {
        if (!only.empty() && id != only) continue;
        {
            auto e = EngineRegistry::instance().create(id);
            if (!e || !e->initialize(44100.0, 256)) {
                Result r;
                r.label = id + " (default)";
                r.verdict = "FAIL: create/initialize";
                results.push_back(r);
                continue;
            }
            results.push_back(renderOne(id + " (default)", *e, seconds,
                                        outDir.empty() ? "" : outDir + "/" + id + "-default.wav"));
        }
        if (presetsDir.empty()) continue;
        fs::path dir = fs::path(presetsDir) / id;
        if (!fs::exists(dir)) continue;
        std::vector<fs::path> files;
        for (auto& ent : fs::directory_iterator(dir))
            if (ent.path().extension() == ".json") files.push_back(ent.path());
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            const std::string text = readFile(f);
            Preset p;
            std::string err;
            if (!presetFromJson(text, p, err)) {
                Result r;
                r.label = id + "/" + f.stem().string();
                r.verdict = "FAIL: preset parse: " + err;
                results.push_back(r);
                continue;
            }
            auto e = EngineRegistry::instance().create(p.engineId);
            if (!e || !e->initialize(44100.0, 256) || !loadPresetIntoEngine(text, *e, err)) {
                Result r;
                r.label = id + "/" + f.stem().string();
                r.verdict = "FAIL: preset load: " + err;
                results.push_back(r);
                continue;
            }
            results.push_back(renderOne(p.engineId + "/" + f.stem().string(), *e, seconds,
                                        outDir.empty() ? "" : outDir + "/" + id + "-" + f.stem().string() + ".wav"));
        }
    }

    int fails = 0;
    std::printf("%-34s %7s %7s %8s %8s %6s  %s\n", "render", "peak", "rms", "dc", "tail", "xRT", "verdict");
    for (auto& r : results) {
        if (r.verdict != "ok") ++fails;
        std::printf("%-34s %7.3f %7.4f %8.5f %8.1e %6.1f  %s\n", r.label.c_str(), r.peak, r.rms, r.dc, r.tailPeak,
                    r.rtf, r.verdict.c_str());
    }
    std::printf("\n%zu renders, %d failed\n", results.size(), fails);
    return fails == 0 ? 0 : 1;
}
