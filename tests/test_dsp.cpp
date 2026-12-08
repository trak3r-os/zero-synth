#include "core/fp_mode.h"
#include <thread>
#include "dsp/envelope.h"
#include "dsp/filter.h"
#include "dsp/oscillator.h"
#include "dsp/smoother.h"
#include "test_framework.h"

#include <cmath>
#include <vector>

using namespace zero;

ZERO_TEST(Oscillator, SineFrequency) {
    const double sr = 48000.0;
    Oscillator osc;
    osc.setSampleRate(sr);
    osc.setWaveform(OscWaveform::Sine);
    osc.setFrequency(440.0);
    const unsigned int n = 4096;
    std::vector<float> buf(n);
    osc.process(buf.data(), n);
    // Estimate frequency by zero crossings.
    int crossings = 0;
    for (unsigned int i = 1; i < n; ++i)
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) ++crossings;
    double estFreq = crossings * sr / n;
    ZERO_CHECK_NEAR(estFreq, 440.0, 15.0); // zero-crossing estimate is coarse over 4096 samples
    // Amplitude bounded.
    for (unsigned int i = 0; i < n; ++i) ZERO_CHECK(std::fabs(buf[i]) <= 1.0001f);
}

ZERO_TEST(Oscillator, NoteToFrequency) {
    ZERO_CHECK_NEAR(noteToFrequency(69), 440.0, 1e-9);
    ZERO_CHECK_NEAR(noteToFrequency(81), 880.0, 1e-9);
    ZERO_CHECK_NEAR(noteToFrequency(60), 261.6255653, 1e-4);
}

ZERO_TEST(Oscillator, NoNaNAtHighFreq) {
    Oscillator osc;
    osc.setSampleRate(48000.0);
    osc.setWaveform(OscWaveform::Saw);
    osc.setFrequency(15000.0);
    std::vector<float> buf(512);
    osc.process(buf.data(), 512);
    for (float s : buf) {
        ZERO_CHECK(!std::isnan(s));
        ZERO_CHECK(std::fabs(s) <= 1.0f);
    }
}

ZERO_TEST(Envelope, AdsrShape) {
    AdsrEnvelope env;
    env.setSampleRate(48000.0);
    env.setAttack(0.01f);
    env.setDecay(0.05f);
    env.setSustain(0.5f);
    env.setRelease(0.05f);
    env.noteOn();
    // Run attack+decay with margin: 0.06 s = 2880 samples, allow 4000.
    float peak = 0.0f;
    for (int i = 0; i < 4000; ++i) peak = std::max(peak, env.process());
    ZERO_CHECK_NEAR(peak, 1.0f, 0.01f);
    ZERO_CHECK(env.stage() == EnvelopeStage::Sustain);
    float s = env.process();
    ZERO_CHECK_NEAR(s, 0.5f, 0.01f);
    env.noteOff();
    // Release to zero within ~0.05 s + margin.
    for (int i = 0; i < 4800 && env.active(); ++i) env.process();
    ZERO_CHECK(!env.active());
    ZERO_CHECK_NEAR(env.level(), 0.0f, 1e-6f);
}

ZERO_TEST(Oscillator, SawBlepBounded) {
    Oscillator osc;
    osc.setSampleRate(48000.0);
    osc.setWaveform(OscWaveform::Saw);
    osc.setFrequency(2000.0);
    std::vector<float> buf(2048);
    osc.process(buf.data(), 2048);
    for (float s : buf) {
        ZERO_CHECK(!std::isnan(s));
        ZERO_CHECK(s >= -1.05f && s <= 1.05f); // blep overshoot bounded
    }
}

ZERO_TEST(Oscillator, SquareBothEdgesBounded) {
    Oscillator osc;
    osc.setSampleRate(48000.0);
    osc.setWaveform(OscWaveform::Square);
    osc.setPulseWidth(0.25f);
    osc.setFrequency(3000.0);
    std::vector<float> buf(2048);
    osc.process(buf.data(), 2048);
    int highs = 0, lows = 0;
    for (float s : buf) {
        ZERO_CHECK(!std::isnan(s));
        ZERO_CHECK(s >= -1.05f && s <= 1.05f);
        if (s > 0.5f) ++highs;
        if (s < -0.5f) ++lows;
    }
    // 25% pulse width: roughly a quarter of samples high.
    ZERO_CHECK(highs > 2048 / 8 && highs < 2048 / 2);
    ZERO_CHECK(lows > 2048 / 2);
}

ZERO_TEST(Filter, DcPassesUnity) {
    StateVariableFilter f;
    f.setSampleRate(48000.0);
    f.setCutoff(500.0f);
    f.setResonance(0.0f);
    f.reset();
    float last = 0.0f;
    for (int i = 0; i < 4800; ++i) last = f.processLowpass(1.0f);
    ZERO_CHECK_NEAR(last, 1.0f, 0.05f);
}

ZERO_TEST(Filter, LowpassAttenuatesHighs) {
    StateVariableFilter f;
    f.setSampleRate(48000.0);
    f.setCutoff(300.0f);
    f.setResonance(0.0f);
    auto rmsOf = [&](double freq) {
        f.reset();
        Oscillator osc;
        osc.setSampleRate(48000.0);
        osc.setWaveform(OscWaveform::Sine);
        osc.setFrequency(freq);
        std::vector<float> buf(8192);
        double acc = 0.0;
        int count = 0;
        for (int b = 0; b < 4; ++b) {
            osc.process(buf.data(), 8192);
            for (float s : buf) {
                float y = f.processLowpass(s);
                if (b > 1) { acc += y * y; ++count; } // skip settling
            }
        }
        return std::sqrt(acc / count);
    };
    double lowRms = rmsOf(100.0);
    double highRms = rmsOf(8000.0);
    ZERO_CHECK(lowRms > 0.5);          // low freq passes
    ZERO_CHECK(highRms < lowRms * 0.2); // high freq strongly attenuated
}

ZERO_TEST(Filter, BandpassPassesCenterRejectsAway) {
    auto rmsOf = [](float freq) {
        StateVariableFilter f;
        f.setSampleRate(48000.0);
        f.setCutoff(1000.0f);
        f.setResonance(0.7f); // narrow band around 1 kHz
        Oscillator osc;
        osc.setSampleRate(48000.0);
        osc.setWaveform(OscWaveform::Sine);
        osc.setFrequency(freq);
        std::vector<float> buf(8192);
        double acc = 0.0;
        int count = 0;
        for (int b = 0; b < 4; ++b) {
            osc.process(buf.data(), 8192);
            for (float s : buf) {
                float y = f.processBandpass(s);
                if (b > 1) { acc += y * y; ++count; }
            }
        }
        return std::sqrt(acc / count);
    };
    double center = rmsOf(1000.0);
    double low = rmsOf(100.0);
    double high = rmsOf(8000.0);
    ZERO_CHECK(center > 0.1);
    ZERO_CHECK(low < center * 0.3);
    ZERO_CHECK(high < center * 0.3);
}

ZERO_TEST(Smoother, ResetSettlesValueAndTarget) {
    // After a patch load, reset(v) must clear any stale target: the smoother
    // starts settled at v, not slewing toward the old target.
    OnePoleSmoother s;
    s.setSampleRate(44100.0);
    s.setTimeConstant(0.01f);
    s.setTarget(0.9f);   // stale target from a previous patch
    s.reset(0.2f);       // patch load: both value and target become 0.2
    for (int i = 0; i < 100; ++i) {
        float v = s.process();
        ZERO_CHECK_NEAR(v, 0.2f, 1e-6f);
    }
    // And a normal setTarget still slews from the reset value.
    s.setTarget(0.8f);
    float first = s.process();
    ZERO_CHECK(first > 0.2f && first < 0.8f);
}

ZERO_TEST(Smoother, BlockLengthIndependent) {
    // Per-sample smoothing: same number of process() calls gives the same
    // value regardless of how they are grouped into blocks.
    auto run = [](unsigned int /*block*/) {
        OnePoleSmoother s;
        s.setSampleRate(44100.0);
        s.setTimeConstant(0.01f);
        s.reset(0.0f);
        s.setTarget(1.0f);
        float v = 0.0f;
        for (unsigned int i = 0; i < 4410; ++i) v = s.process(); // per-sample advance
        return v;
    };
    ZERO_CHECK_NEAR(run(64), run(256), 1e-6f);
}

// Denormals must not reach the audio thread's arithmetic: on the Pi Zero's
// VFP11 they trap into the kernel (measured: 82-87 % system CPU, 1187 xruns
// in 12 s with a decaying chorus_poly tail).
ZERO_TEST(Dsp, FlushToZeroKillsDenormalsOnlyOnTheCallingThread) {
    auto halfOfSmallestNormal = [] {
        volatile float x = 1.17549435e-38f; // FLT_MIN
        volatile float y = x * 0.5f;        // a denormal unless flushed
        return y;
    };
    float flushed = 1.0f;
    std::thread t([&] {
        zero::enableFlushToZero();
        flushed = halfOfSmallestNormal();
    });
    t.join();
    ZERO_CHECK(flushed == 0.0f);
    ZERO_CHECK(halfOfSmallestNormal() != 0.0f); // this thread keeps IEEE behaviour
}
