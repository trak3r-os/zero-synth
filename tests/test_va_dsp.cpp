// ZERO-OS — tests for the shared virtual-analog toolkit (src/dsp/fast_math.h,
// va_osc.h, va_filter.h, analog_env.h, fx.h) and the effects rack decorator.
#include "core/engine_registry.h"
#include "dsp/analog_env.h"
#include "dsp/fast_math.h"
#include "dsp/fx.h"
#include "dsp/va_filter.h"
#include "dsp/va_osc.h"
#include "engines/fx_rack_engine.h"
#include "engines/sine_engine.h"
#include "presets/preset.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace zero;
using namespace zero::dsp;

namespace {

constexpr float kSr = 44100.0f;

// Magnitude of one frequency (Goertzel with a Hann window), 1.0 = full-scale sine.
double toneLevel(const std::vector<float>& x, double hz) {
    double re = 0.0, im = 0.0, wsum = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / x.size());
        re += w * x[i] * std::cos(2.0 * M_PI * hz * i / kSr);
        im += w * x[i] * std::sin(2.0 * M_PI * hz * i / kSr);
        wsum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / wsum;
}

double rms(const std::vector<float>& x, std::size_t from = 0) {
    double s = 0.0;
    for (std::size_t i = from; i < x.size(); ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(x.size() - from));
}

} // namespace

ZERO_TEST(VaDsp, FastMathAccuracy) {
    double eSin = 0, eExp = 0, eTan = 0, eTanh = 0;
    for (int i = -5000; i <= 5000; ++i) {
        const float t = i / 10000.0f;
        eSin = std::max(eSin, std::fabs(sinTurnsBipolar(t) - std::sin(2.0 * M_PI * t)));
        const float x = i / 400.0f;
        eExp = std::max(eExp, std::fabs(exp2Fast(x) / std::exp2(static_cast<double>(x)) - 1.0));
        eTanh = std::max(eTanh, std::fabs(tanhFast(x) - std::tanh(static_cast<double>(x))));
        const float f = (i + 5000) / 10000.0f * 0.45f;
        if (f > 1e-4f) eTan = std::max(eTan, std::fabs(tanPi(f) / std::tan(M_PI * f) - 1.0));
    }
    std::printf("  sin %.1e exp2 %.1e tan %.1e tanh %.1e\n", eSin, eExp, eTan, eTanh);
    ZERO_CHECK(eSin < 5e-6);
    ZERO_CHECK(eExp < 2e-6);
    ZERO_CHECK(eTan < 5e-3);
    ZERO_CHECK(eTanh < 0.03);
    ZERO_CHECK_NEAR(noteToHz(69.0f), 440.0f, 1e-3f);
    ZERO_CHECK(softLimit(100.0f) <= 1.0f && softLimit(-100.0f) >= -1.0f && softLimit(0.5f) == 0.5f);
}

ZERO_TEST(VaDsp, SawIsBandLimitedAndPulseIsDcFree) {
    // 2.2 kHz saw: harmonics fold back between the true ones. Compare the
    // strongest alias (first folded harmonics) with a naive saw.
    const float hz = 2217.46f;
    PhaseInc f;
    f.setHz(hz, 1.0f / kSr);
    std::vector<float> blep(16384), naive(16384);
    std::uint32_t ph = 0;
    for (std::size_t i = 0; i < blep.size(); ++i) {
        blep[i] = blepSaw(ph, f);
        naive[i] = rawSaw(ph);
        ph += f.inc;
    }
    const double alias = kSr - 11.0 * hz; // 11th harmonic (24.4 kHz) folds to ~19.7 kHz
    const double low = kSr - 19.0 * hz;   // 19th folds to ~2 kHz, the audible one
    std::printf("  alias@%.0f: %.4f naive %.4f, @%.0f: %.5f naive %.5f\n", alias, toneLevel(blep, alias),
                toneLevel(naive, alias), low, toneLevel(blep, std::fabs(low)), toneLevel(naive, std::fabs(low)));
    ZERO_CHECK(toneLevel(blep, std::fabs(low)) < 0.12 * toneLevel(naive, std::fabs(low)));
    ZERO_CHECK_NEAR(toneLevel(blep, hz), 2.0 / M_PI, 0.03);
    for (float w : {0.05f, 0.25f, 0.5f, 0.9f}) {
        double sum = 0.0;
        ph = 0;
        f.setHz(441.0f, 1.0f / kSr); // 100 samples per period
        for (int i = 0; i < 44100; ++i) { sum += blepPulse(ph, pulseWidth(w), f); ph += f.inc; }
        ZERO_CHECK(std::fabs(sum / 44100.0) < 2e-3);
    }
}

ZERO_TEST(VaDsp, SuperSawIsStereoAndLevelStable) {
    NoiseGen n;
    n.seed(7);
    SuperSaw<7> s;
    s.randomize(n);
    s.set(220.0f, 0.6f, 0.8f, 1.0f, 7, 1.0f / kSr);
    std::vector<float> l(44100), r(44100);
    for (std::size_t i = 0; i < l.size(); ++i) s.next(l[i], r[i]);
    double ll = 0, rr = 0, lr = 0, peak = 0;
    for (std::size_t i = 0; i < l.size(); ++i) {
        ll += l[i] * l[i]; rr += r[i] * r[i]; lr += l[i] * r[i];
        peak = std::max<double>(peak, std::fabs(l[i]));
    }
    std::printf("  rms %.3f/%.3f corr %.3f peak %.3f\n", std::sqrt(ll / 44100), std::sqrt(rr / 44100), lr / std::sqrt(ll * rr), peak);
    ZERO_CHECK(lr / std::sqrt(ll * rr) < 0.95);
    ZERO_CHECK(std::fabs(std::sqrt(ll / rr) - 1.0) < 0.15);
    ZERO_CHECK(peak < 2.5);
}

ZERO_TEST(VaDsp, LadderSlopeResonanceAndStability) {
    // Slope: a sine two octaves above a 500 Hz cutoff drops by ~45-50 dB.
    LadderFilter f;
    f.set(500.0f, 0.0f, 1.0f / kSr, 1.0f);
    std::vector<float> y(16384);
    for (std::size_t i = 0; i < y.size(); ++i)
        y[i] = f.process(0.25f * std::sin(2.0f * kPi * 2000.0f * i / kSr));
    const double db = 20.0 * std::log10(toneLevel(std::vector<float>(y.begin() + 4096, y.end()), 2000.0) / 0.25);
    std::printf("  2 oct above cutoff: %.1f dB\n", db);
    ZERO_CHECK(db < -42.0 && db > -56.0);
    // Self-oscillation tracks the cutoff.
    f.reset();
    f.set(1000.0f, 1.0f, 1.0f / kSr, 1.0f);
    float x = 0.5f;
    for (int i = 0; i < 8192; ++i) { f.process(x); x = 0.0f; }
    for (float& v : y) v = f.process(0.0f);
    int crossings = 0;
    for (std::size_t i = 1; i < y.size(); ++i) crossings += y[i - 1] <= 0.0f && y[i] > 0.0f;
    const double hz = crossings * kSr / static_cast<double>(y.size());
    std::printf("  self-oscillation at %.0f Hz, rms %.3f\n", hz, rms(y));
    ZERO_CHECK(rms(y) > 0.05);
    ZERO_CHECK(std::fabs(hz - 1000.0) < 60.0);
    // Hostile modulation: every filter stays bounded.
    NoiseGen n;
    LadderFilter a; DiodeLadder b; SvfFilter c;
    float peak = 0.0f;
    for (int i = 0; i < 200000; ++i) {
        if (i % 16 == 0) {
            const float fc = 20.0f * exp2Fast(5.0f + 5.0f * n.next()), q = 0.5f + 0.5f * n.next();
            a.set(fc, q, 1.0f / kSr, 1.0f / 16); b.set(fc, q, 1.0f / kSr, 1.0f / 16); c.set(fc, q, 1.0f / kSr, 1.0f / 16);
        }
        const float in = 4.0f * n.next();
        for (float v : {a.process(in, LadderMode::Hp24), b.process(in), c.process(in, SvfMode::Lp)}) {
            ZERO_CHECK(std::isfinite(v));
            peak = std::max(peak, std::fabs(v));
        }
    }
    std::printf("  peak under hostile modulation %.1f\n", peak);
    ZERO_CHECK(peak < 60.0f);
}

ZERO_TEST(VaDsp, EnvelopeTimesAndClickFreeRetrigger) {
    AnalogEnv e;
    e.setSampleRate(kSr);
    e.setAdsr(0.1f, 0.2f, 0.5f, 0.3f);
    e.noteOn();
    int n = 0;
    while (e.next() < 1.0f && n < 44100) ++n;
    ZERO_CHECK_NEAR(n / kSr, 0.1f, 0.015f);
    for (int i = 0; i < 22050; ++i) e.next();
    ZERO_CHECK_NEAR(e.value(), 0.5f, 0.01f);
    const float before = e.value();
    e.noteOn();
    ZERO_CHECK(std::fabs(e.next() - before) < 0.01f); // no jump to zero
    e.noteOff();
    n = 0;
    while (e.active() && n < 88200) { e.next(); ++n; }
    ZERO_CHECK(!e.active() && n / kSr < 0.6f);
}

ZERO_TEST(FxRack, BypassedRackIsBitIdentical) {
    SineEngine bare;
    FxRackEngine rack(std::make_unique<SineEngine>());
    ZERO_CHECK(bare.initialize(44100.0, 256) && rack.initialize(44100.0, 256));
    bare.noteOn(60, 0.8f);
    rack.noteOn(60, 0.8f);
    std::vector<float> al(256), ar(256), bl(256), br(256);
    for (int b = 0; b < 40; ++b) {
        for (auto* v : {&al, &ar, &bl, &br}) std::fill(v->begin(), v->end(), 0.0f);
        bare.process(al.data(), ar.data(), 256);
        rack.process(bl.data(), br.data(), 256);
        ZERO_CHECK(al == bl && ar == br);
    }
}

ZERO_TEST(FxRack, EveryUnitChangesTheSoundTailsDecayAndResetIsSilent) {
    for (ParameterId unit : {fx_param::kDrive, fx_param::kBass, fx_param::kChorus, fx_param::kPhaser,
                             fx_param::kDelayMix, fx_param::kReverbMix}) {
        auto render = [&](float amount, FxRackEngine& e, int blocks) {
            e.setParameter(unit, amount);
            std::vector<float> out, l(256), r(256);
            for (int b = 0; b < blocks; ++b) {
                std::fill(l.begin(), l.end(), 0.0f);
                std::fill(r.begin(), r.end(), 0.0f);
                e.process(l.data(), r.data(), 256);
                out.insert(out.end(), l.begin(), l.end());
            }
            return out;
        };
        FxRackEngine dry(std::make_unique<SineEngine>()), wet(std::make_unique<SineEngine>());
        dry.initialize(44100.0, 256);
        wet.initialize(44100.0, 256);
        dry.noteOn(45, 1.0f);
        wet.noteOn(45, 1.0f);
        const auto a = render(0.0f, dry, 170), b = render(1.0f, wet, 170);
        double diff = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            diff += std::fabs(a[i] - b[i]);
            ZERO_CHECK(std::isfinite(b[i]) && std::fabs(b[i]) <= 1.0f);
        }
        if (diff < 1.0) std::printf("  unit %u: no audible change (%g)\n", unit, diff);
        ZERO_CHECK(diff > 1.0);
        wet.noteOff(45);
        for (int s = 0; s < 40 && wet.activeVoiceCount() > 0; ++s) render(1.0f, wet, 173);
        ZERO_CHECK(wet.activeVoiceCount() == 0);
        wet.noteOn(45, 1.0f);
        render(1.0f, wet, 40);
        wet.reset();
        const auto z = render(1.0f, wet, 40);
        ZERO_CHECK(rms(z) == 0.0);
    }
}

// DRIVE on an asymmetric wave (a narrow pulse) must not leave an offset behind:
// it would eat headroom and click when the unit is switched.
ZERO_TEST(FxRack, DriveLeavesNoOffset) {
    EngineRegistry::instance().registerBuiltinEngines();
    auto e = EngineRegistry::instance().create("ladder_mono");
    ZERO_CHECK(e && e->initialize(44100.0, 256));
    for (const ParameterDescriptor& d : e->parameterDescriptors()) {
        if (d.name == "WAVE") e->setParameter(d.id, 5.0f / 7.0f); // NARROW
        if (d.name == "CUTOFF" && d.id != 21) e->setParameter(d.id, 1.0f);
    }
    e->setParameter(fx_param::kDrive, 0.6f);
    e->noteOn(48, 0.9f, 0);
    std::vector<float> l(256), r(256);
    double sum = 0.0, power = 0.0;
    for (int b = 0; b < 516; ++b) { // skip the first second
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e->process(l.data(), r.data(), 256);
        if (b >= 172) for (float v : l) { sum += v; power += static_cast<double>(v) * v; }
    }
    const double n = 344.0 * 256.0, mean = std::fabs(sum / n), rms = std::sqrt(power / n);
    std::printf("  mean %.5f, rms %.3f\n", mean, rms);
    ZERO_CHECK(rms > 0.05);
    ZERO_CHECK(mean < 0.01 * rms);
}

ZERO_TEST(FxRack, ParametersAreExposedAndPresetsWithoutThemSwitchTheRackOff) {
    EngineRegistry::instance().registerBuiltinEngines();
    for (const auto& id : EngineRegistry::instance().engineIds()) {
        auto e = EngineRegistry::instance().create(id);
        ZERO_CHECK(e->initialize(44100.0, 256));
        unsigned found = 0;
        for (const auto& d : e->parameterDescriptors()) found += d.id >= fx_param::kFirst && d.id <= fx_param::kLast;
        ZERO_CHECK(found == 9);
        ZERO_CHECK(e->parameterDescriptors().size() <= 100); // well inside LINK's 127
        e->setParameter(fx_param::kReverbMix, 0.8f);
        std::string err;
        ZERO_CHECK(loadPresetIntoEngine("{\"version\":1,\"name\":\"X\",\"engine\":\"" + id + "\",\"parameters\":{}}", *e, err));
        ZERO_CHECK(e->getParameter(fx_param::kReverbMix) == 0.0f);
    }
}
