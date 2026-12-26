#include "engines/layered_pcm_engine.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace zero {

using namespace dsp;

namespace {

constexpr float kMiddleC = 261.6256f;

// Loops that carry their own ensemble; they are read twice, half a loop apart,
// for a stereo image.
constexpr unsigned kFirstWide = 1, kLastWide = 6;
// Rhythm loops must start on their first step.
constexpr unsigned kFirstRhythm = 21;

float bump(float hz, float centre, float width) {
    const float d = (hz - centre) / width;
    return 1.0f / (1.0f + d * d);
}

// Fills one loop with a noise-like band per harmonic: the sum of many players
// (or singers) who are never quite in tune.
class BandPainter {
public:
    explicit BandPainter(TablePairSynth& synth) : synth_(synth) {
        for (unsigned i = 0; i < kGauss; ++i) gauss_[i] = std::exp(-0.5f * (3.0f * i / kGauss) * (3.0f * i / kGauss));
        rng_.seed(0x5EED);
    }
    void band(unsigned which, float centre, float sigma, float amp) {
        sigma = std::max(sigma, 0.35f);
        const int lo = std::max(1, static_cast<int>(centre - 3.0f * sigma)), hi = static_cast<int>(centre + 3.0f * sigma) + 1;
        const float scale = amp * 0.75f / std::sqrt(sigma), step = static_cast<float>(kGauss) / (3.0f * sigma);
        for (int k = lo; k <= hi; ++k) {
            const unsigned g = static_cast<unsigned>(std::fabs(static_cast<float>(k) - centre) * step);
            if (g >= kGauss) continue;
            synth_.bin(which, static_cast<unsigned>(k), scale * gauss_[g] * rng_.next(), scale * gauss_[g] * rng_.next());
        }
    }
    // Partials by ratio. `beat` is the level of a twin one bin higher, which
    // makes the partial beat like a real, imperfect bar or string pair.
    void lines(unsigned which, unsigned cycles, std::initializer_list<std::pair<float, float>> set, float beat = 0.0f) {
        for (const auto& s : set) {
            const unsigned k = static_cast<unsigned>(s.first * static_cast<float>(cycles) + 0.5f);
            const float ph = rng_.next() * 0.5f;
            synth_.partial(which, k, s.second, ph);
            if (beat > 0.0f) synth_.partial(which, k + 1, s.second * beat, ph + 0.3f);
        }
    }

private:
    static constexpr unsigned kGauss = 96;
    TablePairSynth& synth_;
    NoiseGen rng_;
    float gauss_[kGauss];
};

} // namespace

LayeredPcmEngine::LayeredPcmEngine() : VaEngineBase("layered_pcm", "LAYERED PCM", EngineCategory::Sampler, kVoices) {
    using namespace pcm_param;
    info_.tagline = "ATTACK + LOOP LAYERS";

    section("MACRO");
    macroBright_ = add(kMacroBright, "BRIGHT", 0.0f, 1.0f, 0.7f);

    const std::vector<std::string> classics = {"STR LO", "STR HI", "VOW A", "VOW O", "BELL", "MALLET", "SYN PLS", "AIR"};
    const std::vector<std::string> loops = {"CLASSIC", "SAW ENS", "STRINGS", "CHOIR AH", "CHOIR OO", "PWM ENS", "BREATH", "BRASS",
                                            "BOW", "FLUTE", "REED", "E PIANO", "GRAND", "GLASS", "CHIME", "METAL", "GAMELAN",
                                            "DRAWBAR", "DIGIVOX", "SPECTRA", "BUZZ", "CLOCK", "MACHINE"};
    const std::vector<std::string> hits = {"OFF", "BELL", "PLUCK", "MALLET", "BREATH", "BOW", "BRASS", "CHIFF",
                                           "PICK", "GLASS", "METAL", "HARP", "PIANO", "CLICK", "VOX", "ZAP"};
    section("TONE A");
    loopA_ = addEnum(kLoopA, "WAVE A", loops, 0);
    waveA_ = addEnum(kWaveA, "TONE A", classics, 0);
    pitchA_ = add(kPitchA, "PITCH A", -24.0f, 24.0f, 0.0f, "st");
    fineA_ = add(kFineA, "FINE A", -50.0f, 50.0f, 0.0f, "ct");
    hitA_ = addEnum(kHitA, "HIT A", hits, 0);
    hitLevelA_ = add(kHitLevelA, "HIT LVL A", 0.0f, 1.0f, 0.6f);

    section("TONE B");
    loopB_ = addEnum(kLoopB, "WAVE B", loops, 0);
    waveB_ = addEnum(kWaveB, "TONE B", classics, 2);
    pitchB_ = add(kPitchB, "PITCH B", -24.0f, 24.0f, 0.0f, "st");
    centsB_ = add(kCentsB, "CENTS B", -1200.0f, 1200.0f, 0.0f, "ct");
    hitB_ = addEnum(kHitB, "HIT B", hits, 0);
    hitLevelB_ = add(kHitLevelB, "HIT LVL B", 0.0f, 1.0f, 0.6f);

    section("RANGE B");
    keyLo_ = add(kKeyLoB, "KEY LO B", 0.0f, 127.0f, 0.0f);
    keyHi_ = add(kKeyHiB, "KEY HI B", 0.0f, 127.0f, 127.0f);
    velLo_ = add(kVelLoB, "VEL LO B", 0.0f, 1.0f, 0.0f);
    velHi_ = add(kVelHiB, "VEL HI B", 0.0f, 1.0f, 1.0f);

    section("MIX");
    balanceP_ = add(kBalance, "BALANCE", 0.0f, 1.0f, 0.5f);
    ring_ = add(kRing, "RING", 0.0f, 1.0f, 0.0f);
    width_ = add(kWidth, "WIDTH", 0.0f, 1.0f, 0.5f);
    hitPitch_ = add(kHitPitch, "HIT PITCH", -24.0f, 24.0f, 0.0f, "st");
    hitVel_ = add(kHitVel, "HIT VEL", 0.0f, 1.0f, 0.5f);
    grit_ = add(kGrit, "GRIT", 0.0f, 1.0f, 0.0f);

    section("FILTER");
    bright_ = add(kBright, "BRIGHT", 200.0f, 12000.0f, 6000.0f, "Hz");
    reso_ = add(kReso, "RESO", 0.0f, 1.0f, 0.0f);
    filterEnv_ = add(kFilterEnv, "FLT ENV", -1.0f, 1.0f, 0.0f);
    filterDecay_ = addExp(kFilterDecay, "FLT DECAY", 0.02f, 4.0f, 0.4f, "s");
    keyTrack_ = add(kKeyTrack, "KEY TRACK", 0.0f, 1.0f, 0.0f);
    velFilter_ = add(kVelFilter, "VEL>FLT", 0.0f, 1.0f, 0.0f);

    section("ENV");
    attack_ = add(kAttack, "ATTACK", 0.001f, 2.0f, 0.01f, "s");
    decay_ = add(kDecay, "DECAY", 0.01f, 3.0f, 0.3f, "s");
    sustain_ = add(kSustain, "SUSTAIN", 0.0f, 1.0f, 0.85f);
    release_ = add(kRelease, "RELEASE", 0.005f, 3.0f, 0.3f, "s");
    attackB_ = addExp(kAttackB, "ATTACK B", 0.1f, 10.0f, 1.0f, "x");
    decayB_ = addExp(kDecayB, "DECAY B", 0.1f, 10.0f, 1.0f, "x");
    sustainB_ = add(kSustainB, "SUSTAIN B", -1.0f, 1.0f, 0.0f);
    releaseB_ = addExp(kReleaseB, "RELEASE B", 0.1f, 10.0f, 1.0f, "x");

    section("MOTION");
    lfoRate_ = addExp(kLfoRate, "LFO RATE", 0.05f, 12.0f, 5.0f, "Hz");
    vibrato_ = add(kVibrato, "VIBRATO", 0.0f, 1.0f, 0.0f);
    tremolo_ = add(kTremolo, "TREMOLO", 0.0f, 1.0f, 0.0f);
    lfoBalance_ = add(kLfoBalance, "LFO>BAL", 0.0f, 1.0f, 0.0f);
    lfoFilter_ = add(kLfoFilter, "LFO>FLT", 0.0f, 1.0f, 0.0f);
    glide_ = add(kGlide, "GLIDE", 0.0f, 1.0f, 0.0f, "s");

    section("OUT");
    volume_ = add(kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);

    aliasMacro(kMacroBalance, "BALANCE", kBalance);
    aliasMacro(kMacroAttack, "ATTACK", kAttack);
    aliasMacro(kMacroRelease, "RELEASE", kRelease);
}

// --- wave generation (initialize only) --------------------------------------

void LayeredPcmEngine::buildLoops() {
    constexpr unsigned kLog2Max = 14;
    TablePairSynth synth(kLog2Max);
    BandPainter paint(synth);
    constexpr float kRms = 0.5f;

    // Classic one-cycle set (order of the TONE enums).
    auto harmonics = [&](unsigned which, unsigned count, const std::function<float(unsigned)>& amp) {
        for (unsigned h = 1; h <= count; ++h) synth.partial(which, h, amp(h), 0.0f);
    };
    auto vowel = [](float f1, float f2, float f3) {
        return [=](unsigned h) {
            const float hz = 110.0f * static_cast<float>(h);
            return bump(hz, f1, 80.0f) + bump(hz, f2, 95.0f) + 0.8f * bump(hz, f3, 140.0f);
        };
    };
    synth.begin(11);
    harmonics(0, 12, [](unsigned h) { return 1.0f / static_cast<float>(h); });
    harmonics(1, 24, [](unsigned h) { return 1.0f / std::pow(static_cast<float>(h), 1.2f); });
    synth.finish(loops_[0], loops_[1], 5, 1.0f, 1.0f, kRms);
    synth.begin(11);
    harmonics(0, 48, vowel(730.0f, 1090.0f, 2440.0f));
    harmonics(1, 48, vowel(400.0f, 800.0f, 2400.0f));
    synth.finish(loops_[2], loops_[3], 6, 1.0f, 1.0f, kRms);
    // 25 cycles, so the inharmonic partials close the loop exactly.
    synth.begin(12);
    paint.lines(0, 25, {{1.0f, 1.0f}, {2.76f, 0.5f}, {5.40f, 0.28f}, {8.92f, 0.12f}});
    paint.lines(1, 25, {{1.0f, 1.0f}, {4.0f, 0.35f}, {9.2f, 0.08f}});
    synth.finish(loops_[4], loops_[5], 4, 25.0f, 25.0f, kRms);
    synth.begin(13);
    harmonics(0, 32, [](unsigned) { return 0.0f; });
    for (unsigned h = 1; h <= 32; ++h) synth.partial(0, h * 16, std::sin(kPi * static_cast<float>(h) * 0.3f) / static_cast<float>(h), 0.0f);
    for (unsigned k = 1; k < 1500; k += 1 + k / 64) { // breath of air around 3 kHz at middle C
        const float hz = static_cast<float>(k) * kMiddleC / 16.0f;
        paint.band(1, static_cast<float>(k), 0.35f, bump(hz, 2600.0f, 1500.0f));
    }
    synth.finish(loops_[6], loops_[7], 5, 16.0f, 16.0f, kRms);

    LoopTable* loop = &loops_[kClassics] - 1; // loop[1] is the first large wave
    // Ensembles: 96 cycles (0.37 s at middle C), up to 84 harmonics.
    constexpr unsigned kCycles = 96;
    auto ensemble = [&](unsigned which, unsigned count, float cents, const std::function<float(unsigned, float)>& amp) {
        const float spread = kCycles * cents * 0.000578f;
        for (unsigned h = 1; h <= count; ++h) {
            const float fh = static_cast<float>(h);
            const float a = amp(h, kMiddleC * fh);
            if (a > 1.0e-4f) paint.band(which, kCycles * fh, spread * fh, a);
        }
    };
    synth.begin(kLog2Max);
    ensemble(0, 80, 11.0f, [](unsigned h, float) { return 1.0f / static_cast<float>(h); });
    ensemble(1, 78, 8.0f, [](unsigned h, float hz) { // bowed section: bridge and body resonances
        return (0.35f + bump(hz, 290.0f, 90.0f) + 0.8f * bump(hz, 560.0f, 140.0f) + 0.9f * bump(hz, 1100.0f, 300.0f) +
                1.2f * bump(hz, 2700.0f, 700.0f)) / std::pow(static_cast<float>(h), 0.95f) * (hz > 8000.0f ? 0.4f : 1.0f);
    });
    synth.finish(loop[1], loop[2], 5, kCycles, kCycles, kRms);
    synth.begin(kLog2Max);
    ensemble(0, 40, 9.0f, [](unsigned h, float hz) {
        return (bump(hz, 700.0f, 130.0f) + 0.7f * bump(hz, 1120.0f, 130.0f) + 0.5f * bump(hz, 2750.0f, 260.0f) +
                0.35f * bump(hz, 3500.0f, 300.0f) + 0.02f) / std::pow(static_cast<float>(h), 0.35f);
    });
    ensemble(1, 34, 8.0f, [](unsigned h, float hz) {
        return (bump(hz, 340.0f, 110.0f) + 0.45f * bump(hz, 740.0f, 110.0f) + 0.16f * bump(hz, 2700.0f, 260.0f) + 0.008f) /
               std::pow(static_cast<float>(h), 0.4f);
    });
    synth.finish(loop[3], loop[4], 5, kCycles, kCycles, kRms);
    synth.begin(kLog2Max);
    ensemble(0, 80, 10.0f, [](unsigned h, float) { return ((h & 1u) ? 1.0f : 0.3f) / static_cast<float>(h); });
    ensemble(1, 7, 30.0f, [](unsigned h, float) { return 0.55f / std::pow(static_cast<float>(h), 1.6f); });
    for (unsigned k = 150; k < 3900; k += 1 + k / 256) {
        const float hz = static_cast<float>(k) * kMiddleC / kCycles;
        paint.band(1, static_cast<float>(k), 0.35f, 0.05f * bump(hz, 2400.0f, 1500.0f) + 0.03f * bump(hz, 700.0f, 300.0f));
    }
    synth.finish(loop[5], loop[6], 5, kCycles, kCycles, kRms);

    // Solo instruments: four cycles, so a little sideband jitter is possible.
    synth.begin(12);
    auto solo = [&](unsigned which, unsigned count, const std::function<float(unsigned, float)>& amp) {
        for (unsigned h = 1; h <= count; ++h) {
            const float a = amp(h, kMiddleC * static_cast<float>(h));
            synth.partial(which, 4 * h, a, 0.13f * static_cast<float>((h * h) % 7));
        }
    };
    solo(0, 60, [](unsigned h, float hz) {
        const float r = hz / 1700.0f;
        return (0.5f + bump(hz, 1250.0f, 500.0f)) / (std::pow(static_cast<float>(h), 0.3f) * (1.0f + r * r * r));
    });
    solo(1, 60, [](unsigned h, float hz) {
        return (0.3f + bump(hz, 300.0f, 70.0f) + bump(hz, 800.0f, 160.0f) + 1.3f * bump(hz, 2100.0f, 350.0f) + bump(hz, 3300.0f, 400.0f)) /
               static_cast<float>(h) * ((h * 5) % 7 == 0 ? 0.25f : 1.0f);
    });
    synth.finish(loop[7], loop[8], 5, 4.0f, 4.0f, kRms);
    synth.begin(12);
    solo(0, 10, [](unsigned h, float) {
        static constexpr float a[10] = {1.0f, 0.42f, 0.24f, 0.07f, 0.045f, 0.02f, 0.012f, 0.008f, 0.004f, 0.002f};
        return a[h - 1];
    });
    solo(1, 40, [](unsigned h, float hz) {
        return ((h & 1u) ? 1.0f : 0.09f + 0.012f * static_cast<float>(h)) * (0.4f + bump(hz, 1300.0f, 500.0f) + 0.6f * bump(hz, 3000.0f, 600.0f)) /
               std::pow(static_cast<float>(h), 0.8f);
    });
    synth.finish(loop[9], loop[10], 4, 4.0f, 4.0f, kRms);

    // Struck things with stretched or free partials: 32 cycles.
    synth.begin(13);
    paint.lines(0, 32, {{1.0f, 1.0f}, {2.0f, 0.22f}, {3.0f, 0.10f}, {4.03f, 0.05f}, {7.09f, 0.10f}, {14.2f, 0.03f}}, 0.12f);
    for (unsigned h = 1; h <= 40; ++h) {
        const float fh = static_cast<float>(h);
        const float ratio = fh * std::sqrt(1.0f + 0.0005f * fh * fh); // stiff string
        const float a = std::fabs(std::sin(kPi * fh * 0.121f)) / std::pow(fh, 1.25f);
        paint.lines(1, 32, {{ratio, a}}, h > 1 ? 0.3f : 0.1f);
    }
    synth.finish(loop[11], loop[12], 4, 32.0f, 32.0f, kRms);
    synth.begin(13);
    paint.lines(0, 32, {{1.0f, 1.0f}, {2.32f, 0.45f}, {4.25f, 0.34f}, {6.63f, 0.20f}, {9.38f, 0.12f}, {12.3f, 0.06f}}, 0.2f);
    paint.lines(1, 32, {{0.5f, 0.35f}, {1.0f, 0.8f}, {1.19f, 0.5f}, {1.5f, 0.45f}, {2.0f, 0.6f}, {2.53f, 0.25f}, {3.01f, 0.3f},
                        {4.1f, 0.22f}, {5.43f, 0.15f}, {6.79f, 0.1f}, {8.2f, 0.06f}});
    synth.finish(loop[13], loop[14], 4, 32.0f, 32.0f, kRms);
    synth.begin(13);
    paint.lines(0, 32, {{1.0f, 0.8f}, {1.34f, 0.6f}, {1.78f, 0.5f}, {2.21f, 0.6f}, {2.93f, 0.45f}, {3.47f, 0.5f}, {4.13f, 0.36f}, {5.02f, 0.4f},
                        {5.9f, 0.3f}, {7.2f, 0.32f}, {8.8f, 0.24f}, {11.3f, 0.2f}, {14.1f, 0.14f}});
    paint.lines(1, 32, {{1.0f, 1.0f}, {1.52f, 0.4f}, {2.46f, 0.5f}, {2.94f, 0.25f}, {4.2f, 0.3f}, {5.8f, 0.16f}, {8.1f, 0.08f}}, 0.55f);
    synth.finish(loop[15], loop[16], 4, 32.0f, 32.0f, kRms);

    // Digital single cycles.
    synth.begin(11);
    for (auto s : {std::pair{1u, 0.8f}, {2u, 0.9f}, {3u, 0.8f}, {4u, 0.6f}, {6u, 0.45f}, {8u, 0.5f}, {10u, 0.12f}, {12u, 0.18f}, {16u, 0.3f}})
        synth.partial(0, s.first, s.second, 0.11f * static_cast<float>(s.first));
    harmonics(1, 48, [](unsigned h) {
        const float fh = static_cast<float>(h);
        return 0.7f / fh + 0.5f * bump(fh, 7.0f, 0.9f) + 0.35f * bump(fh, 15.0f, 1.6f) + 0.2f * bump(fh, 31.0f, 2.0f);
    });
    synth.finish(loop[17], loop[18], 6, 1.0f, 1.0f, kRms);
    synth.begin(11);
    for (auto s : {std::pair{1u, 1.0f}, {5u, 0.4f}, {9u, 0.34f}, {14u, 0.28f}, {21u, 0.22f}, {30u, 0.16f}, {43u, 0.11f}})
        synth.partial(0, s.first, s.second, 0.21f * static_cast<float>(s.first));
    harmonics(1, 90, [](unsigned h) { return (h % 3u == 0 ? 0.25f : 1.0f) / std::pow(static_cast<float>(h), 0.55f); });
    synth.finish(loop[19], loop[20], 6, 1.0f, 1.0f, kRms);

    // Rhythm loops: eight steps in 256 cycles, about 122 BPM at middle C.
    std::vector<float> w[2] = {std::vector<float>(1u << kLog2Max, 0.0f), std::vector<float>(1u << kLog2Max, 0.0f)};
    constexpr unsigned kStep = (1u << kLog2Max) / 8;
    NoiseGen rng;
    rng.seed(808);
    auto strike = [&](unsigned which, unsigned step, float ratio, float amp, float tail) {
        const float turn = ratio / 64.0f; // cycles per table sample
        const std::uint32_t inc = static_cast<std::uint32_t>(turn * 4294967296.0f);
        const float decay = std::exp(-6.9f / (tail * kStep));
        std::uint32_t ph = 0;
        float e = amp;
        const unsigned n = std::min<unsigned>(kStep * 2, static_cast<unsigned>(tail * 1.2f * kStep));
        for (unsigned i = 0; i < n; ++i) {
            w[which][(step * kStep + i) & ((1u << kLog2Max) - 1)] += sinPhase(ph) * e * std::min(1.0f, static_cast<float>(i) * 0.05f);
            ph += inc;
            e *= decay;
        }
    };
    auto hiss = [&](unsigned step, float amp, float tail, float tone) {
        float z = 0.0f, e = amp;
        const float decay = std::exp(-6.9f / (tail * kStep));
        for (unsigned i = 0; i < kStep; ++i) {
            const float x = rng.next();
            z += (x - z) * tone;
            w[1][step * kStep + i] += (x - z) * e;
            e *= decay;
        }
    };
    static constexpr float kMelody[8] = {1.0f, 3.0f, 2.0f, 4.0f, 1.5f, 3.0f, 6.0f, 4.0f};
    for (unsigned s = 0; s < 8; ++s) {
        const float accent = s % 4 == 0 ? 1.0f : (s % 2 == 0 ? 0.7f : 0.5f);
        strike(0, s, kMelody[s], accent, 1.4f);
        strike(0, s, kMelody[s] * 2.76f, accent * 0.45f, 0.6f);
        strike(0, s, kMelody[s] * 5.4f, accent * 0.3f, 0.25f);
        hiss(s, (s % 2 == 1 ? 0.55f : 0.3f), s == 6 ? 0.8f : 0.2f, 0.5f);
    }
    for (unsigned s : {0u, 3u, 6u}) { strike(1, s, 0.5f, 1.5f, 0.9f); strike(1, s, 1.0f, 0.7f, 0.3f); }
    for (unsigned s : {2u, 5u}) { strike(1, s, 2.31f, 0.8f, 0.4f); strike(1, s, 3.47f, 0.6f, 0.3f); hiss(s, 0.8f, 0.5f, 0.15f); }
    synth.begin(kLog2Max);
    synth.waves(w[0].data(), w[1].data(), 8000);
    synth.finish(loop[21], loop[22], 4, 256.0f, 256.0f, kRms);
}

void LayeredPcmEngine::buildHits() {
    struct Mode { float ratio, amp, t60; };
    struct Spec {
        float seconds, track;
        Mode mode[8];
        float swell;                                       // extra attack per unit of ratio, s
        float noise, centre, q, noiseAttack, noiseT60;     // band-passed noise, centre as a ratio of the note
        float scrape;                                      // noise chopped at the note's pitch (bow, reed)
    };
    static constexpr Spec kSpecs[kHits] = {
        /* BELL   */ {0.34f, 1.0f, {{1.0f, 0.5f, 0.6f}, {2.0f, 0.45f, 0.5f}, {2.76f, 0.5f, 0.45f}, {4.07f, 0.35f, 0.35f}, {5.4f, 0.5f, 0.3f}, {8.2f, 0.35f, 0.18f}, {10.9f, 0.3f, 0.1f}, {13.3f, 0.25f, 0.06f}}, 0.0f, 0.4f, 16.0f, 1.0f, 0.0005f, 0.006f, 0.0f},
        /* PLUCK  */ {0.24f, 1.0f, {{1.0f, 0.6f, 0.4f}, {2.0f, 0.7f, 0.3f}, {3.0f, 0.65f, 0.22f}, {4.0f, 0.5f, 0.16f}, {5.0f, 0.5f, 0.12f}, {6.0f, 0.4f, 0.09f}, {8.0f, 0.35f, 0.07f}, {11.0f, 0.3f, 0.04f}}, 0.0f, 0.9f, 10.0f, 0.7f, 0.0003f, 0.012f, 0.0f},
        /* MALLET */ {0.2f, 1.0f, {{1.0f, 1.0f, 0.22f}, {3.98f, 0.6f, 0.08f}, {10.1f, 0.35f, 0.03f}, {0.62f, 0.3f, 0.05f}}, 0.0f, 0.9f, 5.0f, 0.7f, 0.0005f, 0.012f, 0.0f},
        /* BREATH */ {0.34f, 0.35f, {{1.0f, 0.05f, 0.3f}}, 0.0f, 1.6f, 7.0f, 0.9f, 0.02f, 0.3f, 0.0f},
        /* BOW    */ {0.3f, 0.8f, {{1.0f, 0.2f, 0.4f}, {2.0f, 0.22f, 0.36f}, {3.0f, 0.2f, 0.3f}, {5.0f, 0.12f, 0.25f}}, 0.012f, 1.4f, 9.0f, 1.0f, 0.012f, 0.16f, 0.9f},
        /* BRASS  */ {0.26f, 1.0f, {{1.0f, 0.45f, 0.35f}, {2.0f, 0.55f, 0.32f}, {3.0f, 0.6f, 0.28f}, {4.0f, 0.55f, 0.24f}, {5.0f, 0.5f, 0.2f}, {6.0f, 0.42f, 0.16f}, {7.0f, 0.3f, 0.14f}, {9.0f, 0.2f, 0.1f}}, 0.006f, 0.35f, 4.0f, 1.0f, 0.004f, 0.05f, 0.5f},
        /* CHIFF  */ {0.22f, 0.7f, {{3.0f, 0.35f, 0.07f}, {1.0f, 0.25f, 0.2f}, {5.1f, 0.12f, 0.05f}}, 0.002f, 1.5f, 6.0f, 1.4f, 0.004f, 0.08f, 0.0f},
        /* PICK   */ {0.08f, 0.6f, {{4.0f, 0.4f, 0.03f}, {7.3f, 0.5f, 0.025f}, {11.4f, 0.5f, 0.02f}, {17.0f, 0.4f, 0.015f}}, 0.0f, 1.3f, 14.0f, 0.6f, 0.0002f, 0.01f, 0.0f},
        /* GLASS  */ {0.34f, 1.0f, {{3.0f, 0.4f, 0.4f}, {6.9f, 0.5f, 0.34f}, {8.2f, 0.25f, 0.3f}, {12.7f, 0.4f, 0.22f}, {18.4f, 0.3f, 0.12f}, {24.7f, 0.2f, 0.08f}}, 0.0f, 0.5f, 20.0f, 1.0f, 0.0002f, 0.005f, 0.0f},
        /* METAL  */ {0.3f, 0.8f, {{2.13f, 0.4f, 0.3f}, {3.17f, 0.4f, 0.28f}, {4.71f, 0.45f, 0.22f}, {6.09f, 0.4f, 0.26f}, {7.87f, 0.45f, 0.2f}, {10.4f, 0.4f, 0.16f}, {13.9f, 0.35f, 0.14f}, {21.3f, 0.3f, 0.08f}}, 0.0f, 1.0f, 15.0f, 0.8f, 0.0003f, 0.02f, 0.0f},
        /* HARP   */ {0.32f, 1.0f, {{1.0f, 0.9f, 0.55f}, {2.0f, 0.45f, 0.4f}, {3.0f, 0.22f, 0.3f}, {4.0f, 0.16f, 0.2f}, {6.0f, 0.1f, 0.1f}}, 0.0f, 0.5f, 7.0f, 0.8f, 0.0008f, 0.012f, 0.0f},
        /* PIANO  */ {0.3f, 0.9f, {{1.0f, 0.4f, 0.5f}, {2.0f, 0.45f, 0.4f}, {3.01f, 0.4f, 0.32f}, {4.03f, 0.35f, 0.26f}, {5.07f, 0.3f, 0.2f}, {6.11f, 0.26f, 0.15f}, {8.27f, 0.2f, 0.1f}, {0.43f, 0.5f, 0.06f}}, 0.0f, 1.3f, 3.0f, 0.5f, 0.0008f, 0.025f, 0.0f},
        /* CLICK  */ {0.05f, 0.3f, {{5.5f, 0.6f, 0.012f}, {9.1f, 0.4f, 0.008f}}, 0.0f, 1.2f, 8.0f, 0.5f, 0.0002f, 0.007f, 0.0f},
        /* VOX    */ {0.26f, 0.4f, {{2.7f, 0.5f, 0.2f}, {4.2f, 0.4f, 0.16f}, {10.3f, 0.2f, 0.1f}, {1.0f, 0.4f, 0.24f}}, 0.012f, 1.5f, 22.0f, 1.2f, 0.002f, 0.07f, 0.0f},
        /* ZAP    */ {0.16f, 0.8f, {}, 0.0f, 0.0f, 1.0f, 1.0f, 0.001f, 0.1f, 0.0f},
    };
    std::vector<float> work;
    for (unsigned h = 0; h < kHits; ++h) {
        const Spec& s = kSpecs[h];
        Hit& out = hits_[h];
        unsigned total = 0;
        for (unsigned l = 0; l < kHitLevels; ++l) {
            out.length[l] = static_cast<unsigned>(s.seconds * 44100.0f) >> l;
            out.offset[l] = total;
            total += out.length[l] + 2;
        }
        out.data.assign(total, 0);
        out.track = s.track;
        float scale = 0.0f;
        for (unsigned l = 0; l < kHitLevels; ++l) {
            const float inv = static_cast<float>(1u << l) / 44100.0f;
            const unsigned n = out.length[l];
            work.assign(n, 0.0f);
            // Damped sines as two-pole recursions, four at a time: they are
            // independent, so they fill each other's pipeline latency.
            constexpr unsigned kLanes = 4;
            for (unsigned m0 = 0; m0 < 8; m0 += kLanes) {
                float c1[kLanes] = {}, c2[kLanes] = {}, y0[kLanes] = {}, y1[kLanes] = {}, e[kLanes] = {}, rise[kLanes] = {};
                float longest = 0.0f;
                for (unsigned k = 0; k < kLanes; ++k) {
                    const Mode& m = s.mode[m0 + k];
                    const float f = m.ratio * kMiddleC * inv;
                    if (m.amp <= 0.0f || f > 0.44f) continue;
                    const float r = std::exp(-6.9078f * inv / m.t60);
                    c1[k] = 2.0f * r * std::cos(kTwoPi * f);
                    c2[k] = -r * r;
                    y0[k] = m.amp * r * std::sin(kTwoPi * f);
                    rise[k] = s.swell * m.ratio > 0.0f ? inv / (s.swell * m.ratio) : 1.0f;
                    longest = std::max(longest, m.t60);
                }
                const unsigned end = std::min(n, static_cast<unsigned>(1.1f * longest / inv));
                for (unsigned i = 1; i < end; ++i) {
                    float sum = 0.0f;
                    for (unsigned k = 0; k < kLanes; ++k) {
                        e[k] = std::min(1.0f, e[k] + rise[k]);
                        sum += y0[k] * e[k];
                        const float y = c1[k] * y0[k] + c2[k] * y1[k];
                        y1[k] = y0[k];
                        y0[k] = y;
                    }
                    work[i] += sum;
                }
            }
            if (s.noise > 0.0f) {
                NoiseGen rng;
                rng.seed(900 + h);
                SvfFilter bp;
                bp.set(std::min(s.centre * kMiddleC, 0.4f / inv), 0.0f, inv, 1.0f);
                const float fall = std::exp(-6.9078f * inv / s.noiseT60), rise = inv / s.noiseAttack;
                const std::uint32_t inc = static_cast<std::uint32_t>(kMiddleC * inv * 4294967296.0f);
                float a = 0.0f, d = s.noise / s.q;
                std::uint32_t ph = 0;
                for (unsigned i = 0; i < n; ++i) {
                    // Discard samples at the lower rates so that all levels share the same burst.
                    float x = rng.next();
                    for (unsigned k = 1; k < (1u << l); ++k) x += rng.next();
                    bp.tick(x * (l == 0 ? 0.5f : 0.4f));
                    if (a < 1.0f) a = std::min(1.0f, a + rise);
                    else if ((d *= fall) < 1.0e-5f) break; // done; and no denormals
                    const float chop = 1.0f - s.scrape * static_cast<float>(ph) * (1.0f / 4294967296.0f);
                    ph += inc;
                    work[i] += bp.bp * a * d * chop * chop;
                }
            }
            if (h == kHits - 1) { // ZAP: a sine falling five octaves
                float ph = 0.0f, f = 32.0f * kMiddleC * inv * 0.5f, e = 0.9f;
                const float fall = std::exp(-inv / 0.018f), decay = std::exp(-inv / 0.04f), floor = 0.5f * kMiddleC * inv;
                for (unsigned i = 0; i < n; ++i) {
                    if (f < 0.42f) work[i] += sinTurnsBipolar(ph - 0.5f) * e;
                    ph += f;
                    if (ph >= 1.0f) ph -= 1.0f;
                    f = floor + (f - floor) * fall;
                    e *= decay;
                }
            }
            const unsigned fade = n / 4;
            for (unsigned i = 0; i < fade; ++i) work[n - 1 - i] *= static_cast<float>(i) / static_cast<float>(fade);
            if (l == 0) {
                float peak = 1.0e-6f;
                for (float x : work) peak = std::max(peak, std::fabs(x));
                scale = 32000.0f / peak;
                out.gain = 1.0f / 32000.0f;
            }
            for (unsigned i = 0; i < n; ++i)
                out.data[out.offset[l] + i] = static_cast<std::int16_t>(clampf(work[i] * scale, -32767.0f, 32767.0f));
        }
    }
}

bool LayeredPcmEngine::onInitialize() {
    if (loops_[0].data.empty()) { buildLoops(); buildHits(); } // independent of the sample rate
    for (Voice& v : v_)
        for (Tone& t : v.tone) t.env.setSampleRate(sampleRate());
    return true;
}

// --- voices -------------------------------------------------------------------

void LayeredPcmEngine::onReset() {
    lfo_.reset();
    lfoValue_ = 0.0f;
    gritPos_ = gritHold_[0] = gritHold_[1] = 0.0f;
}

const LoopTable& LayeredPcmEngine::loopOf(unsigned tone) const {
    const int large = pi(tone == 0 ? loopA_ : loopB_);
    return loops_[large > 0 ? kClassics + static_cast<unsigned>(large) - 1u : static_cast<unsigned>(pi(tone == 0 ? waveA_ : waveB_))];
}

void LayeredPcmEngine::voiceKill(unsigned i) {
    Voice& v = v_[i];
    for (Tone& t : v.tone) {
        t.env.reset();
        t.hit = nullptr;
        for (auto& f : t.filter) f.reset();
        for (auto& g : t.gain) g.snap(0.0f);
    }
    v.rng.seed(31 + i * 7);
    v.fresh = true;
}

bool LayeredPcmEngine::voiceActive(unsigned i) const {
    const Voice& v = v_[i];
    return v.tone[0].env.active() || v.tone[1].env.active() || v.tone[0].hit != nullptr || v.tone[1].hit != nullptr;
}

void LayeredPcmEngine::voiceStart(unsigned i, int note, float velocity, bool) {
    Voice& v = v_[i];
    const bool sounding = voiceActive(i);
    v.note = static_cast<float>(note);
    v.vel = velocity;
    if (!sounding || p(glide_) <= 0.001f) v.pitch = v.note;
    v.fenv = 1.0f;
    v.vibFade = 0.0f;
    v.gateValue = 1.0f;
    v.gate.snap(1.0f);
    v.released = false;

    // Soft edges for the key and velocity window of tone B.
    auto smooth = [](float x) { x = clampf(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    const float lo = target(velLo_), hi = target(velHi_);
    v.tone[0].range = 1.0f;
    v.tone[1].range = smooth((v.note - target(keyLo_) + 4.0f) * 0.125f) * (1.0f - smooth((v.note - target(keyHi_) + 4.0f) * 0.125f)) *
                      smooth((velocity - lo) / std::max(0.05f, hi - lo));

    for (unsigned k = 0; k < 2; ++k) {
        Tone& t = v.tone[k];
        if (t.range > 0.0f) t.env.noteOn();
        if (!sounding) {
            const int large = pi(k == 0 ? loopA_ : loopB_);
            t.phase = large == 0 || large >= static_cast<int>(kFirstRhythm) ? 0u : v.rng.nextU32();
            for (auto& f : t.filter) f.reset();
            for (auto& g : t.gain) g.snap(0.0f);
        }
        const int hit = pi(k == 0 ? hitA_ : hitB_);
        const float level = target(k == 0 ? hitLevelA_ : hitLevelB_);
        t.hit = hit > 0 && level > 0.0f && t.range > 0.0f ? &hits_[static_cast<unsigned>(hit) - 1u] : nullptr;
        if (t.hit) {
            const float sens = target(hitVel_);
            t.hitAmp = level * level * 1.6f * t.range * (1.0f - sens + sens * 1.15f * velocity);
            const float ratio = semisToRatio((v.note - 60.0f) * t.hit->track + target(hitPitch_)) * 44100.0f * invSampleRate();
            t.hitLevel = ratio < 1.5f ? 0u : (ratio < 3.0f ? 1u : 2u);
            t.hitPos = 0;
            t.hitInc = static_cast<std::uint32_t>(std::min(ratio, 32.0f) * 65536.0f) >> t.hitLevel;
        }
    }
    if (!sounding) v.fresh = true;
}

void LayeredPcmEngine::voiceRelease(unsigned i) {
    v_[i].released = true;
    for (Tone& t : v_[i].tone) t.env.noteOff();
}

void LayeredPcmEngine::onControl() {
    lfoValue_ = lfo_.tick(p(lfoRate_), tickSeconds(), LfoShape::Sine);
    const float bal = clampf(p(balanceP_) + 0.5f * p(lfoBalance_) * lfoValue_, 0.0f, 1.0f);
    balance_[0] = sinTurnsBipolar(0.25f + 0.25f * bal); // cos
    balance_[1] = sinTurnsBipolar(0.25f * bal);
    const float w = 0.8333f * p(width_), a = 0.65f / std::sqrt(1.0f + w * w) * 1.083f;
    panL_[0] = panR_[1] = a * (1.0f + w);
    panR_[0] = panL_[1] = a * (1.0f - w);
    const float g = p(grit_);
    gritMix_ = clampf(g * 20.0f, 0.0f, 1.0f);
    gritSteps_ = exp2Fast(11.0f - 7.5f * g);
    gritInv_ = 1.0f / gritSteps_;
    gritRate_ = std::min(1.0f, (31000.0f * exp2Fast(-2.6f * g)) * invSampleRate());
}

void LayeredPcmEngine::voiceControl(unsigned i) {
    Voice& v = v_[i];
    const float dt = tickSeconds();
    const float g = p(glide_);
    v.pitch += (v.note - v.pitch) * (g <= 0.001f ? 1.0f : 1.0f - exp2Fast(-6.0f * dt / g));
    v.vibFade = std::min(1.0f, v.vibFade + dt * 2.5f);
    const float vib = (p(vibrato_) * v.vibFade * 0.5f + modWheel() * 0.4f) * lfoValue_;
    const float base = v.pitch + bend() + vib;
    v.fenv *= 1.0f - 4.0f * dt / (4.0f * dt + p(filterDecay_));

    if (v.released) v.gateValue *= 1.0f - 5.0f * dt / (5.0f * dt + std::max(0.06f, p(release_)));
    v.gate.to(v.gateValue, kInvTick);

    // BRIGHT is the filter frequency; the macro scales it 0.1 .. 2.
    const float cut = p(bright_) * (0.1f + 1.9f * p(macroBright_)) *
                      exp2Fast(5.0f * p(filterEnv_) * v.fenv + p(keyTrack_) * (v.pitch - 60.0f) * (1.0f / 12.0f) +
                               2.5f * p(velFilter_) * (v.vel - 0.8f) + 1.5f * p(lfoFilter_) * lfoValue_ + 1.2f * pressure());
    const float trem = 1.0f - 0.5f * p(tremolo_) * (1.0f + lfoValue_);
    const float amp = v.vel * p(volume_) * 0.60f * trem;
    const float ring = p(ring_);
    for (unsigned k = 0; k < 2; ++k) {
        Tone& t = v.tone[k];
        // 0.7: RELEASE is the time to silence, the envelope's own unit is -35 dB.
        const float rel = 0.7f * p(release_);
        if (k == 0) t.env.setAdsr(p(attack_), p(decay_), p(sustain_), rel);
        else t.env.setAdsr(p(attack_) * p(attackB_), p(decay_) * p(decayB_), p(sustain_) + p(sustainB_), rel * p(releaseB_));
        const LoopTable& tab = loopOf(k);
        const float semis = k == 0 ? p(pitchA_) + p(fineA_) * 0.01f : p(pitchB_) + p(centsB_) * 0.01f;
        const float hz = noteToHz(base + semis);
        const float loops = hz * invSampleRate() / tab.cycles;
        t.inc = hzToInc(hz / tab.cycles, invSampleRate());
        t.read.set(tab, loops);
        const int large = pi(k == 0 ? loopA_ : loopB_);
        const bool wide = large >= static_cast<int>(kFirstWide) && large <= static_cast<int>(kLastWide);
        if (wide && !t.wide) t.filter[1] = t.filter[0];
        t.wide = wide;
        for (unsigned c = 0; c < (wide ? 2u : 1u); ++c) t.filter[c].set(clampf(cut, 60.0f, 19000.0f), p(reso_), invSampleRate(), kInvTick);
        // With RING up, B carries the product of both tones.
        const float level = amp * balance_[k] * (k == 1 ? 1.0f + 0.9f * ring : 1.0f);
        if (v.fresh) { t.gain[0].snap(level * panL_[k]); t.gain[1].snap(level * panR_[k]); }
        else { t.gain[0].to(level * panL_[k], kInvTick); t.gain[1].to(level * panR_[k], kInvTick); }
    }
    v.fresh = false;
}

// Loop and transient of one tone through its envelope and filter; x[1] is only
// written for wide loops.
void LayeredPcmEngine::renderTone(Voice& v, Tone& t, float (*x)[kTick], unsigned n) {
    if (t.env.active()) {
        const LoopReader read = t.read;
        const std::uint32_t inc = t.inc;
        std::uint32_t ph = t.phase;
        if (t.wide) {
            for (unsigned k = 0; k < n; ++k) {
                const float e = t.env.next() * t.range;
                x[0][k] = read.hermite(ph) * e;
                x[1][k] = read.hermite(ph + 0x80000000u) * e;
                ph += inc;
            }
        } else {
            for (unsigned k = 0; k < n; ++k) { x[0][k] = read.hermite(ph) * t.env.next() * t.range; ph += inc; }
        }
        t.phase = ph;
    }
    if (t.hit) {
        const std::int16_t* d = t.hit->data.data() + t.hit->offset[t.hitLevel];
        const std::uint32_t end = (t.hit->length[t.hitLevel] - 1u) << 16;
        const float amp = t.hitAmp * t.hit->gain;
        Ramp gate = v.gate;
        for (unsigned k = 0; k < n; ++k) {
            if (t.hitPos >= end) { t.hit = nullptr; break; }
            const std::uint32_t i = t.hitPos >> 16;
            const float f = static_cast<float>(t.hitPos & 0xFFFFu) * (1.0f / 65536.0f);
            const float a = d[i], b = d[i + 1];
            const float s = (a + (b - a) * f) * amp * gate.next();
            x[0][k] += s;
            if (t.wide) x[1][k] += s;
            t.hitPos += t.hitInc;
        }
    }
    for (unsigned c = 0; c < (t.wide ? 2u : 1u); ++c)
        for (unsigned k = 0; k < n; ++k) { t.filter[c].tick(x[c][k]); x[c][k] = t.filter[c].lp; }
}

void LayeredPcmEngine::voiceRender(unsigned i, float* outL, float* outR, unsigned n) {
    Voice& v = v_[i];
    const float ring = p(ring_);
    const bool ringing = ring > 0.001f && v.tone[1].range > 0.0f;
    float x[2][2][kTick] = {};
    for (unsigned k = 0; k < 2; ++k) {
        Tone& t = v.tone[k];
        const bool audible = balance_[k] > 0.0005f || (ringing && k == 0);
        if (audible && (t.env.active() || t.hit)) renderTone(v, t, x[k], n);
        else {
            for (unsigned s = 0; s < n; ++s) t.env.next(); // keep the envelope running, skip the sound
            t.hit = audible ? t.hit : nullptr;
        }
    }
    for (unsigned s = 0; s < n; ++s) v.gate.next();
    if (ringing) {
        const bool wa = v.tone[0].wide, wb = v.tone[1].wide;
        for (unsigned c = 0; c < (wb ? 2u : 1u); ++c) {
            const float* a = x[0][wa ? c : 0];
            float* b = x[1][c];
            for (unsigned s = 0; s < n; ++s) b[s] += (b[s] * a[s] * 2.0f - b[s]) * ring;
        }
    }
    for (unsigned k = 0; k < 2; ++k) {
        Tone& t = v.tone[k];
        const float* l = x[k][0];
        const float* r = x[k][t.wide ? 1 : 0];
        for (unsigned s = 0; s < n; ++s) {
            outL[s] += l[s] * t.gain[0].next();
            outR[s] += r[s] * t.gain[1].next();
        }
    }
}

// GRIT: an early sampler's converter, coarse steps at a low clock.
void LayeredPcmEngine::onBus(float* l, float* r, unsigned n) {
    if (gritMix_ <= 0.0f) return;
    auto coarse = [&](float x) {
        const float s = x * gritSteps_;
        return static_cast<float>(static_cast<std::int32_t>(s < 0.0f ? s - 0.5f : s + 0.5f)) * gritInv_;
    };
    for (unsigned k = 0; k < n; ++k) {
        gritPos_ += gritRate_;
        if (gritPos_ >= 1.0f) {
            gritPos_ -= 1.0f;
            gritHold_[0] = coarse(l[k]);
            gritHold_[1] = coarse(r[k]);
        }
        l[k] += (gritHold_[0] - l[k]) * gritMix_;
        r[k] += (gritHold_[1] - r[k]) * gritMix_;
    }
}

} // namespace zero
