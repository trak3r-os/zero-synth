// ZERO-OS — ACID engine: a monophonic bass-line machine in the spirit of the
// little silver box. Saw/square DCO with sub and a second saw, a diode ladder
// (or a tight transistor ladder) that whistles, one snappy filter envelope,
// ACCENT from velocity, SLIDE when notes overlap, and four distortion
// characters. Everything from the oscillators to the distortion runs at four
// times the sample rate, so squelch and drive stay free of aliasing.
//
// Accent, as in the original: it shortens the envelope decay, pushes the
// amplifier and charges a "capacitor" that opens the filter. The capacitor
// drains slowly, so consecutive accents climb higher and higher.
// Slide: an overlapping note glides (RC curve) without retriggering.
// Macros (21..24): CUTOFF / RESON / ENV MOD / DECAY.
#pragma once

#include "dsp/edge_osc.h"
#include "dsp/oversample.h"
#include "engines/va_engine_base.h"

namespace zero {

class AcidEngine final : public VaEngineBase {
public:
    AcidEngine();

protected:
    bool onInitialize() override;
    void onReset() override;
    void onParameter(unsigned index) override;
    void onControl() override;
    void voiceStart(unsigned v, int note, float velocity, bool legato) override;
    void voiceRelease(unsigned v) override;
    void voiceKill(unsigned v) override;
    bool voiceActive(unsigned) const override { return sounding_; }
    void voiceControl(unsigned v) override;
    void voiceRender(unsigned v, float* l, float* r, unsigned n) override;

private:
    static constexpr unsigned kOver = 4;
    static constexpr unsigned kMaxOver = kTick * kOver;
    static constexpr float kInvOver = kInvTick / static_cast<float>(kOver);

    void renderOscillators(float* b, unsigned m);
    void renderFilter(float* b, unsigned m);
    void renderDrive(float* b, unsigned m);

    // Oscillators: one phase at a quarter of the pitch drives saw, square and
    // both sub octaves, so all their edges coincide.
    std::uint32_t phase_ = 0, inc_ = 16, width_ = 0x80000000u, phase2_ = 0x40000000u, inc2_ = 16;
    float rinc_ = 1.0f, rinc2_ = 1.0f;
    dsp::Ramp gSaw_, gPulse_, gSub1_, gSub2_, gOsc2_;
    dsp::EdgeLine line_;

    dsp::DiodeLadder diode_;
    dsp::LadderFilter ladder_;
    dsp::Ramp push_;    // level into the filter
    dsp::Ramp amp_;
    dsp::AnalogEnv filterEnv_, ampEnv_;
    dsp::Lfo lfo_;

    dsp::Ramp driveGain_, driveMix_, volume_; // volume_ runs at the base rate
    dsp::OnePole preCut_, lowKeep_, tone_[2];
    dsp::Decimator4<kTick> decimator_;

    float note_ = 48.0f, targetNote_ = 48.0f;
    bool sliding_ = false;
    float velocity_ = 1.0f, accent_ = 0.0f;
    float sweep_ = 0.0f; // the accent capacitor, 0..1
    float sweepUp_ = 0.01f, sweepDown_ = 0.001f;
    float lfoValue_ = 0.0f;
    bool sounding_ = false;
    bool primed_ = false; // mixer ramps hold valid values

    unsigned iWave_, iPw_, iOctave_, iSub_, iSubOct_, iOsc2_, iInterval_, iDetune_;
    unsigned iCutoff_, iReson_, iEnvMod_, iType_, iKeyTrack_, iPush_;
    unsigned iAttack_, iDecay_, iAmpDecay_, iSustain_, iRelease_;
    unsigned iAccent_, iAccDecay_, iAccVel_, iSlide_;
    unsigned iDriveType_, iDrive_, iTone_, iVolume_;
    unsigned iLfoRate_, iLfoWave_, iLfoVcf_, iLfoPitch_;
};

} // namespace zero
