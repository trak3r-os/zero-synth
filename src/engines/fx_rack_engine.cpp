#include "engines/fx_rack_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

namespace {
constexpr unsigned kTick = 32;
constexpr float kOff = 1.0e-4f;
} // namespace

FxRackEngine::FxRackEngine(std::unique_ptr<SynthEngine> inner) : inner_(std::move(inner)) {
    auto lin = [&](ParameterId id, const char* name, float max, float def) {
        params_.define({id, name, ParameterType::Continuous, 0.0f, max, def, "", {}, ParameterCurve::Linear, "FX"});
    };
    lin(fx_param::kDrive, "FX DRIVE", 1.0f, 0.0f);
    lin(fx_param::kBass, "FX BASS", 1.0f, 0.0f);
    lin(fx_param::kChorus, "FX CHORUS", 1.0f, 0.0f);
    lin(fx_param::kPhaser, "FX PHASER", 1.0f, 0.0f);
    params_.define({fx_param::kDelayTime, "DLY TIME", ParameterType::Continuous, 0.03f, 1.0f, 0.375f, "s", {},
                    ParameterCurve::Exponential, "FX"});
    lin(fx_param::kDelayFeedback, "DLY FDBK", 0.9f, 0.35f);
    lin(fx_param::kDelayMix, "DLY MIX", 1.0f, 0.0f);
    lin(fx_param::kReverbSize, "REV SIZE", 1.0f, 0.5f);
    lin(fx_param::kReverbMix, "REV MIX", 1.0f, 0.0f);
    descriptors_ = inner_->parameterDescriptors();
    for (const auto& d : params_.descriptors()) descriptors_.push_back(d);
}

bool FxRackEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (!inner_->initialize(sampleRate, maxBlockSize)) return false;
    sr_ = static_cast<float>(sampleRate);
    bufL_.assign(std::max(1u, maxBlockSize), 0.0f);
    bufR_.assign(std::max(1u, maxBlockSize), 0.0f);
    chorus_.prepare(sr_);
    phaser_.prepare(sr_);
    delay_.prepare(sr_);
    reverb_.prepare(sr_);
    bassL_.setHz(105.0f, 1.0f / sr_);
    bassR_.setHz(105.0f, 1.0f / sr_);
    driveDcL_.setSampleRate(sr_);
    driveDcR_.setSampleRate(sr_);
    clearFx();
    return true;
}

void FxRackEngine::clearFx() {
    if (on_[kChorusU]) chorus_.reset();
    if (on_[kPhaserU]) phaser_.reset();
    if (on_[kDelayU]) delay_.reset();
    if (on_[kReverbU]) reverb_.reset();
    bassL_.reset();
    bassR_.reset();
    driveDcL_.reset();
    driveDcR_.reset();
    for (unsigned u = 0; u < kUnits; ++u) { amount_[u] = amountTarget_[u]; on_[u] = false; }
    tick_ = 0;
    quiet_ = 0;
    tail_ = false;
}

void FxRackEngine::reset() {
    inner_->reset();
    clearFx();
}

void FxRackEngine::handleEvent(const MidiEvent& event) {
    if (event.type == MidiEventType::ControlChange) {
        switch (event.data1) {
        case 91: setParameter(fx_param::kReverbMix, event.data2 / 127.0f); return; // GM effect depths
        case 93: setParameter(fx_param::kChorus, event.data2 / 127.0f); return;
        case 94: setParameter(fx_param::kDelayMix, event.data2 / 127.0f); return;
        case 120:
        case 123: inner_->handleEvent(event); clearFx(); return;
        default: break;
        }
    }
    inner_->handleEvent(event);
}

void FxRackEngine::setParameter(ParameterId id, float normalizedValue) {
    if (!isFx(id)) { inner_->setParameter(id, normalizedValue); return; }
    params_.setNormalized(id, normalizedValue);
    const float v = params_.getReal(id);
    switch (id) {
    case fx_param::kDrive: amountTarget_[kDriveU] = v; break;
    case fx_param::kBass: amountTarget_[kBassU] = v; break;
    case fx_param::kChorus: amountTarget_[kChorusU] = v; break;
    case fx_param::kPhaser: amountTarget_[kPhaserU] = v; break;
    case fx_param::kDelayMix: amountTarget_[kDelayU] = v; break;
    case fx_param::kReverbMix: amountTarget_[kReverbU] = v; break;
    case fx_param::kDelayTime: delayTime_ = v; break;
    case fx_param::kDelayFeedback: delayFb_ = v; break;
    case fx_param::kReverbSize: revSize_ = v; break;
    default: break;
    }
}

float FxRackEngine::getParameter(ParameterId id) const {
    return isFx(id) ? params_.getNormalized(id) : inner_->getParameter(id);
}

bool FxRackEngine::bypassed() const {
    for (unsigned u = 0; u < kUnits; ++u)
        if (amountTarget_[u] > kOff || on_[u]) return false;
    return true;
}

unsigned int FxRackEngine::activeVoiceCount() const {
    const unsigned n = inner_->activeVoiceCount();
    return n > 0 ? n : (tail_ ? 1u : 0u);
}

void FxRackEngine::control() {
    for (unsigned u = 0; u < kUnits; ++u) {
        amount_[u] += (amountTarget_[u] - amount_[u]) * 0.08f; // ~9 ms
        if (amountTarget_[u] > kOff && !on_[u]) {
            on_[u] = true; // buffers are clean: cleared when the unit was switched off
            if (u == kDelayU) { delay_.set(delayTime_, delayFb_, amount_[u]); delay_.reset(); }
        } else if (amountTarget_[u] <= kOff && on_[u] && amount_[u] <= kOff) {
            on_[u] = false;
            amount_[u] = 0.0f;
            switch (u) {
            case kDriveU: driveDcL_.reset(); driveDcR_.reset(); break;
            case kChorusU: chorus_.reset(); break;
            case kPhaserU: phaser_.reset(); break;
            case kDelayU: delay_.reset(); break;
            case kReverbU: reverb_.reset(); break;
            default: break;
            }
        }
    }
    const float d = amount_[kDriveU];
    driveGain_ = 1.0f + 14.0f * d * d + 3.0f * d;
    driveComp_ = 1.0f / (1.0f + 1.6f * d);
    driveMix_ = clampf(d * 5.0f, 0.0f, 1.0f);
    if (on_[kChorusU]) chorus_.set(0.55f, 7.5f, 2.6f, amount_[kChorusU]);
    if (on_[kPhaserU]) phaser_.set(0.32f, 0.85f, 0.55f, amount_[kPhaserU]);
    if (on_[kDelayU]) delay_.set(delayTime_, delayFb_, amount_[kDelayU] * 0.8f);
    if (on_[kReverbU]) reverb_.set(revSize_, 0.45f, amount_[kReverbU] * 0.9f);
}

void FxRackEngine::process(float* left, float* right, unsigned int frames) {
    if (bypassed()) { inner_->process(left, right, frames); return; }
    unsigned done = 0;
    while (done < frames) {
        const unsigned n = std::min<unsigned>(frames - done, static_cast<unsigned>(bufL_.size()));
        float* bl = bufL_.data();
        float* br = bufR_.data();
        std::fill(bl, bl + n, 0.0f);
        std::fill(br, br + n, 0.0f);
        inner_->process(bl, br, n);
        const bool sounding = inner_->activeVoiceCount() > 0;
        if (sounding) { tail_ = true; quiet_ = 0; }
        if (!sounding && !tail_) { // silent and settled: skip the chain
            done += n;
            continue;
        }
        for (unsigned i = 0; i < n; ++i) {
            if (tick_ == 0) control();
            tick_ = (tick_ + 1u) & (kTick - 1u);
            float l = bl[i], r = br[i];
            if (on_[kDriveU]) {
                l += (driveDcL_.process(tanhFast(l * driveGain_)) * driveComp_ - l) * driveMix_;
                r += (driveDcR_.process(tanhFast(r * driveGain_)) * driveComp_ - r) * driveMix_;
            }
            if (on_[kBassU]) {
                const float b = 1.8f * amount_[kBassU];
                l += b * bassL_.lp(l);
                r += b * bassR_.lp(r);
            }
            if (on_[kChorusU]) chorus_.process(l, r);
            if (on_[kPhaserU]) phaser_.process(l, r);
            if (on_[kDelayU]) delay_.process(l, r);
            if (on_[kReverbU]) reverb_.process(l, r);
            l = softLimit(l);
            r = softLimit(r);
            left[done + i] += l;
            right[done + i] += r;
            if (std::fabs(l) + std::fabs(r) > 1.0e-4f) quiet_ = 0;
            else ++quiet_;
        }
        // The tail is over after a silence longer than the longest echo.
        const float hold = 0.1f + (on_[kDelayU] ? delay_.seconds() * 2.0f : 0.0f);
        if (!sounding && quiet_ > static_cast<unsigned>(hold * sr_)) tail_ = false;
        done += n;
    }
}

} // namespace zero
