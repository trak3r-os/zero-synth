#include "engines/drum_engine.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;

DrumEngine::DrumEngine() {
    info_.id = "drum";
    info_.name = "DRUM";
    info_.version = "1.0.0";
    info_.author = "ZERO-OS contributors";
    info_.license = "MIT";
    info_.category = EngineCategory::Drums;
    info_.maxVoices = kVoices;
    info_.minSampleRate = 8000.0;
    info_.maxSampleRate = 96000.0;
    info_.tagline = "KICK, SNARE, HATS";

    auto define = [&](ParameterId id, const char* name, float min, float max, float def, const char* unit, const char* group) {
        params_.define({id, name, ParameterType::Continuous, min, max, def, unit, {}, ParameterCurve::Linear, group});
    };
    define(drum_param::kTune, "TUNE", 30.0f, 200.0f, 55.0f, "Hz", "KIT");
    define(drum_param::kTone, "TONE", 0.0f, 1.0f, 0.5f, "", "KIT");
    define(drum_param::kDecay, "DECAY", 0.0f, 1.0f, 0.5f, "", "KIT");
    define(drum_param::kAccent, "ACCENT", 0.0f, 1.0f, 0.7f, "", "KIT");
    define(drum_param::kHatFreq, "HAT FREQ", 4000.0f, 12000.0f, 8000.0f, "Hz", "KIT");
    define(drum_param::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f, "", "KIT");
    define(drum_param::kMacroTune, "TUNE", 30.0f, 200.0f, 55.0f, "Hz", "MACRO");
    define(drum_param::kMacroTone, "TONE", 0.0f, 1.0f, 0.5f, "", "MACRO");
    define(drum_param::kMacroDecay, "DECAY", 0.0f, 1.0f, 0.5f, "", "MACRO");
    define(drum_param::kMacroAccent, "ACCENT", 0.0f, 1.0f, 0.7f, "", "MACRO");
}

ParameterId DrumEngine::canonicalOf(ParameterId id) {
    return id >= drum_param::kMacroTune && id <= drum_param::kMacroAccent
               ? drum_param::kBase + (id - drum_param::kMacroTune)
               : id;
}

DrumEngine::Drum DrumEngine::drumForNote(int note) {
    if (note < 38) return Drum::Kick;
    if (note <= 41) return Drum::Snare;
    return note == 44 || note == 46 ? Drum::HatOpen : Drum::HatClosed;
}

bool DrumEngine::initialize(double sampleRate, unsigned int maxBlockSize) {
    if (sampleRate < info_.minSampleRate || sampleRate > info_.maxSampleRate || maxBlockSize == 0) return false;
    const float sr = static_cast<float>(sampleRate);
    std::uint32_t seed = 11;
    for (Voice& v : voices_) v.dsp.init(sr, seed += 6);
    for (auto& d : dc_) d.setSampleRate(sr);
    volumeCoef_ = 1.0f - std::exp(-static_cast<float>(kTick) / (0.008f * sr));
    reset();
    return true;
}

void DrumEngine::reset() {
    for (Voice& v : voices_) { v.dsp.kill(); v.note = -1; }
    for (auto& d : dc_) d.reset();
    volume_ = volumeTarget_;
    tickPos_ = 0;
    quiet_ = 0;
}

unsigned int DrumEngine::activeVoiceCount() const {
    unsigned n = 0;
    for (const Voice& v : voices_) n += v.dsp.active() ? 1u : 0u;
    return n;
}

DrumPatch DrumEngine::patchFor(Drum drum, float velocity) const {
    // `hit` is the strike force: ACCENT sets how hard, velocity follows it.
    const float hit = accent_ * (0.4f + 0.6f * velocity);
    const float length = exp2Fast(4.4f * (decay_ - 0.5f)); // 0.22..4.6
    DrumPatch p;
    switch (drum) {
    case Drum::Kick:
        p.body(tune_, 0.9f, std::min(0.36f * length, 0.9f), 0.012f + 0.03f * hit)
            .sweep(7.0f + 20.0f * hit, 0.008f, 2.0f + 6.0f * hit, 0.04f)
            .beater((0.15f + 0.75f * tone_) * (0.4f + 0.8f * hit), 1200.0f + 6500.0f * tone_, 0.012f)
            .dirt(0.08f + 0.35f * hit, 2500.0f + 9000.0f * tone_)
            .out(0.86f);
        break;
    case Drum::Snare: {
        const float t = clampf(tune_ * 3.4f, 110.0f, 480.0f);
        const float wires = 0.35f + 1.3f * tone_;
        p.body(t, 0.85f - 0.4f * tone_, std::min(0.18f * length, 0.5f), 0.005f)
            .second(1.67f, 0.42f - 0.1f * tone_, std::min(0.11f * length, 0.35f))
            .sweep(3.0f + 8.0f * hit, 0.008f)
            .noise(DrumSource::Noise, 1700.0f + 3600.0f * tone_, 0.12f, wires, 0.0f, std::min(0.17f * length, 0.6f))
            .tail(0.4f * wires, 0.4f * wires, std::min(0.28f * length, 0.9f))
            .lowCut(600.0f + 900.0f * tone_)
            .beater(0.3f + 0.5f * hit, 3000.0f + 7000.0f * tone_, 0.007f)
            .dirt(0.05f + 0.3f * hit)
            .out(0.68f);
        break;
    }
    case Drum::HatClosed:
    case Drum::HatOpen: {
        const bool open = drum == Drum::HatOpen;
        const float len = (open ? 0.4f : 0.07f) * length;
        p.noise(tone_ > 0.6f ? DrumSource::Dense : DrumSource::Metal, hatHz_, 0.25f + 0.25f * tone_, 1.5f, 0.0f, std::min(open ? 0.4f * len : len, 0.6f))
            .tail(open ? 0.7f : 0.0f, 0.3f + 0.4f * tone_, std::min(1.2f * len, 1.4f))
            .bank(140.0f + hatHz_ * 0.02f + 160.0f * tone_)
            .lowCut(hatHz_ * 0.72f)
            .beater(0.04f + 0.08f * hit, 11000.0f, 0.004f)
            .out(open ? 2.2f : 2.7f);
        break;
    }
    }
    p.gain *= (0.25f + 0.75f * velocity) * (0.75f + 0.36f * accent_);
    return p;
}

unsigned DrumEngine::allocate(int note) const {
    // Same key: restart its voice. Then a free one, then the oldest.
    unsigned best = 0;
    int freeVoice = -1;
    for (unsigned i = 0; i < kVoices; ++i) {
        const Voice& v = voices_[i];
        if (!v.dsp.active()) { if (freeVoice < 0) freeVoice = static_cast<int>(i); continue; }
        if (v.note == note) return i;
        if (v.age < voices_[best].age) best = i;
    }
    return freeVoice >= 0 ? static_cast<unsigned>(freeVoice) : best;
}

void DrumEngine::noteOn(int note, float velocity, std::uint32_t /*sampleOffset*/) {
    if (note < 0 || note > 127) return;
    velocity = std::isfinite(velocity) ? clampf(velocity, 1.0f / 127.0f, 1.0f) : 1.0f;
    const Drum drum = drumForNote(note);
    if (drum == Drum::HatClosed)
        for (Voice& v : voices_)
            if (v.drum == Drum::HatOpen) v.dsp.choke();
    if (activeVoiceCount() == 0) volume_ = volumeTarget_; // silent: a level sent with the hit belongs to it
    Voice& v = voices_[allocate(note)];
    v.drum = drum;
    v.note = note;
    v.age = ++age_;
    v.tuneSt = tuneSt_;
    const DrumPatch p = patchFor(drum, velocity);
    v.gain = p.gain;
    v.dsp.start(p, 0.0f);
    if (tickPos_ != 0) controlVoice(v); // mid-tick: valid ramps right away
    quiet_ = 0;
}

void DrumEngine::handleEvent(const MidiEvent& event) {
    switch (event.type) {
    case MidiEventType::NoteOn:
        if (event.data2 > 0) noteOn(event.data1, event.data2 / 127.0f, event.sampleOffset);
        break;
    case MidiEventType::PitchBend: bendTarget_ = clampf(static_cast<float>(event.pitchBend) / 8192.0f, -1.0f, 1.0f) * 6.0f; break;
    case MidiEventType::ControlChange:
        if (event.data1 == 123 || event.data1 == 120) reset();
        else if (event.data1 == 1) stretch_ = 1.0f + 2.0f * event.data2 / 127.0f; // mod wheel: longer decays
        else if (event.data1 >= 21 && event.data1 <= 24) setParameter(event.data1, event.data2 / 127.0f);
        break;
    default: break;
    }
}

void DrumEngine::setParameter(ParameterId id, float normalizedValue) {
    if (!params_.has(id) || std::isnan(normalizedValue)) return;
    id = canonicalOf(id);
    params_.setNormalized(id, normalizedValue);
    const float v = params_.getReal(id);
    switch (id) {
    case drum_param::kTune:
        tune_ = v;
        tuneSt_ = 12.0f * std::log2(v / 55.0f);
        break;
    case drum_param::kTone: tone_ = v; break;
    case drum_param::kDecay: decay_ = v; break;
    case drum_param::kAccent: accent_ = v; break;
    case drum_param::kHatFreq: hatHz_ = v; break;
    case drum_param::kVolume: volumeTarget_ = v; break;
    default: break;
    }
}

float DrumEngine::getParameter(ParameterId id) const { return params_.getNormalized(canonicalOf(id)); }

void DrumEngine::controlVoice(Voice& v) {
    const float g = v.gain * volume_ * 1.25f; // unity at the default 0.8
    const bool hat = v.drum == Drum::HatClosed || v.drum == Drum::HatOpen;
    const float pan = hat ? 0.14f : 0.0f;
    // TUNE moves drums that are already sounding, like the knob of the original.
    v.dsp.control(bend_ + (hat ? 0.0f : tuneSt_ - v.tuneSt), stretch_, g * (1.0f - pan), g * (1.0f + pan), 0.0f);
}

void DrumEngine::controlTick() {
    volume_ += (volumeTarget_ - volume_) * volumeCoef_;
    bend_ += (bendTarget_ - bend_) * 0.25f;
    for (Voice& v : voices_)
        if (v.dsp.active()) controlVoice(v);
}

void DrumEngine::process(float* left, float* right, unsigned int frames) {
    if (!left || !right) return;
    unsigned done = 0;
    while (done < frames) {
        if (activeVoiceCount() == 0) {
            if (quiet_ >= 4096u) { tickPos_ = 0; volume_ = volumeTarget_; return; }
        } else {
            quiet_ = 0;
        }
        if (tickPos_ == 0) controlTick();
        const unsigned n = std::min(kTick - tickPos_, frames - done);
        float l[kTick] = {}, r[kTick] = {}, side[kTick] = {};
        for (Voice& v : voices_)
            if (v.dsp.active()) v.dsp.render(l, r, side, n);
        for (unsigned i = 0; i < n; ++i) {
            left[done + i] += softLimit(dc_[0].process(l[i]));
            right[done + i] += softLimit(dc_[1].process(r[i]));
        }
        quiet_ += n; // the DC blocker settles for a moment after the last voice
        tickPos_ = (tickPos_ + n) & (kTick - 1u);
        done += n;
    }
}

} // namespace zero
