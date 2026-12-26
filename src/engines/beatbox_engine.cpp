#include "engines/beatbox_engine.h"

#include "engines/beatbox_kits.h"

#include <algorithm>
#include <cmath>

namespace zero {

using namespace dsp;
using namespace beatbox;
namespace bp = beatbox_param;

BeatboxEngine::BeatboxEngine() : VaEngineBase("beatbox", "BEATBOX", EngineCategory::Drums, kVoices) {
    info_.tagline = "8 ANALOG DRUM KITS";
    // Order must match enum Param.
    section("KIT");
    addEnum(bp::kKit, "KIT", {"808", "909", "HARD", "LO-FI", "SYNTH", "TRAP", "RHYTHM", "FM"}, 1);
    add(bp::kTune, "TUNE", -12.0f, 12.0f, 0.0f, "st");
    addExp(bp::kDecay, "DECAY", 0.25f, 4.0f, 1.0f, "x");
    add(bp::kAccent, "ACCENT", 0.0f, 1.0f, 0.7f);
    add(bp::kDrift, "DRIFT", 0.0f, 1.0f, 0.25f);
    add(bp::kSpread, "SPREAD", 0.0f, 1.0f, 0.5f);
    section("KICK");
    add(bp::kKickTune, "K TUNE", -12.0f, 12.0f, 0.0f, "st");
    addExp(bp::kKickDecay, "K DECAY", 0.2f, 5.0f, 1.0f, "x");
    add(bp::kKickPunch, "K PUNCH", 0.0f, 2.0f, 1.0f, "x");
    add(bp::kKickClick, "K CLICK", 0.0f, 2.0f, 1.0f, "x");
    add(bp::kKickDrive, "K DRIVE", 0.0f, 1.0f, 0.1f);
    addExp(bp::kKickTone, "K TONE", 300.0f, 14000.0f, 14000.0f, "Hz");
    add(bp::kKickLevel, "K LEVEL", 0.0f, 1.0f, 0.8f);
    section("SNARE");
    add(bp::kSnareTune, "S TUNE", -12.0f, 12.0f, 0.0f, "st");
    addExp(bp::kSnareDecay, "S DECAY", 0.2f, 5.0f, 1.0f, "x");
    add(bp::kSnareSnappy, "S SNAPPY", 0.0f, 1.0f, 0.5f);
    add(bp::kSnareTone, "S TONE", -12.0f, 12.0f, 0.0f, "st");
    add(bp::kSnareLevel, "S LEVEL", 0.0f, 1.0f, 0.8f);
    add(bp::kClapTone, "C TONE", -12.0f, 12.0f, 0.0f, "st");
    addExp(bp::kClapDecay, "C DECAY", 0.2f, 5.0f, 1.0f, "x");
    add(bp::kClapLevel, "C LEVEL", 0.0f, 1.0f, 0.8f);
    section("HATS");
    add(bp::kHatTune, "H TUNE", -12.0f, 12.0f, 0.0f, "st");
    add(bp::kHatTone, "H TONE", -12.0f, 12.0f, 0.0f, "st");
    addExp(bp::kHatDecay, "H DECAY", 0.2f, 5.0f, 1.0f, "x");
    addExp(bp::kOpenDecay, "OPEN DEC", 0.2f, 5.0f, 1.0f, "x");
    add(bp::kHatLevel, "H LEVEL", 0.0f, 1.0f, 0.8f);
    addExp(bp::kCymbalDecay, "CYM DEC", 0.2f, 3.0f, 1.0f, "x");
    add(bp::kCymbalLevel, "CYM LEVEL", 0.0f, 1.0f, 0.8f);
    section("PERC");
    add(bp::kTomTune, "T TUNE", -12.0f, 12.0f, 0.0f, "st");
    addExp(bp::kTomDecay, "T DECAY", 0.2f, 5.0f, 1.0f, "x");
    add(bp::kTomSweep, "T SWEEP", 0.0f, 2.0f, 1.0f, "x");
    add(bp::kTomLevel, "T LEVEL", 0.0f, 1.0f, 0.8f);
    add(bp::kPercTune, "P TUNE", -12.0f, 12.0f, 0.0f, "st");
    addExp(bp::kPercDecay, "P DECAY", 0.2f, 5.0f, 1.0f, "x");
    add(bp::kPercLevel, "P LEVEL", 0.0f, 1.0f, 0.8f);
    section("MASTER");
    add(bp::kPunch, "PUNCH", 0.0f, 1.0f, 0.35f);
    add(bp::kDrive, "DRIVE", 0.0f, 1.0f, 0.15f);
    add(bp::kCrush, "CRUSH", 0.0f, 1.0f, 0.0f);
    add(bp::kPump, "PUMP", 0.0f, 1.0f, 0.0f);
    add(bp::kFilter, "FILTER", -1.0f, 1.0f, 0.0f);
    add(bp::kVolume, "VOLUME", 0.0f, 1.0f, 0.8f);
    aliasMacro(21, "DECAY", bp::kDecay);
    aliasMacro(22, "PUNCH", bp::kPunch);
    aliasMacro(23, "DRIVE", bp::kDrive);
    aliasMacro(24, "FILTER", bp::kFilter);
}

bool BeatboxEngine::onInitialize() {
    std::uint32_t seed = 101;
    for (Voice& v : voices_) v.dsp.init(sampleRate(), seed += 7);
    rng_.seed(77);
    static constexpr float kMs[2] = {5.3f, 8.9f};
    for (unsigned i = 0; i < 2; ++i) {
        diffuseLen_[i] = static_cast<unsigned>(kMs[i] * 0.001f * sampleRate()) | 1u;
        diffuse_[i].prepare(diffuseLen_[i] + 2u);
    }
    const float dt = tickSeconds();
    attack_ = 1.0f - exp2Fast(-1.4427f * dt / 0.007f);
    releaseCoef_ = 1.0f - exp2Fast(-1.4427f * dt / 0.12f);
    duckCoef_ = exp2Fast(-1.4427f * dt / 0.11f);
    return true;
}

void BeatboxEngine::onReset() {
    for (auto& d : diffuse_) d.clear();
    for (unsigned i = 0; i < kTick; ++i) kick_[i] = side_[i] = 0.0f;
    for (auto& f : filter_) f.reset();
    duck_ = 0.0f;
    for (Dynamics* d : {&kickDyn_, &restDyn_}) d->peak = d->follow = 0.0f;
    settle_ = true;
    holdPhase_ = 1.0f;
    heldL_ = heldR_ = 0.0f;
}

// After silence the master section starts settled: a ramp up from bypass would
// let the first beater through unfiltered.
void BeatboxEngine::glide(Ramp& ramp, float to) {
    if (settle_) ramp.snap(to);
    else ramp.to(to, kInvTick);
}

// The attack lets the first milliseconds through at full make-up gain, which
// is what makes a hit feel bigger.
void BeatboxEngine::compress(Dynamics& d, float amount) {
    constexpr float kInvThreshold = 1.0f / 0.3f;
    d.follow += (d.peak - d.follow) * (d.peak > d.follow ? attack_ : releaseCoef_);
    d.peak = 0.0f;
    const float over = std::max(0.0f, d.follow * kInvThreshold - 1.0f);
    const float g = 1.7f / (1.0f + 0.62f * over);
    glide(d.gain, 1.0f + amount * (g - 1.0f));
}

void BeatboxEngine::onControl() {
    // Mod wheel stretches every decay (up to x3), bend transposes the kit by
    // +-6 semitones, pressure pushes the bus into the drive.
    const float tune = p(pTune) + 3.0f * bend();
    const float decay = p(pDecay) * (1.0f + 2.0f * modWheel());
    constexpr float kUnity = 1.0f / 0.8f; // level knobs are neutral at 0.8
    auto mod = [&](Group g, float t, float d, float l) {
        mods_[static_cast<unsigned>(g)] = {tune + t, decay * d, l * kUnity};
    };
    mod(Group::Kick, p(pKickTune), p(pKickDecay), p(pKickLevel));
    mod(Group::Snare, p(pSnareTune), p(pSnareDecay), p(pSnareLevel));
    mod(Group::Clap, p(pClapTone), p(pClapDecay), p(pClapLevel));
    mod(Group::Hat, p(pHatTune), p(pHatDecay), p(pHatLevel));
    mod(Group::Open, p(pHatTune), p(pOpenDecay), p(pHatLevel));
    mod(Group::Cymbal, p(pHatTune), p(pCymbalDecay), p(pCymbalLevel));
    mod(Group::Tom, p(pTomTune), p(pTomDecay), p(pTomLevel));
    mod(Group::Perc, p(pPercTune), p(pPercDecay), p(pPercLevel));
    duck_ *= duckCoef_;
    width_ = p(pSpread) * 0.9f;

    compress(kickDyn_, p(pPunch));
    compress(restDyn_, p(pPunch));

    const float drive = clampf(p(pDrive) + 0.6f * pressure(), 0.0f, 1.0f);
    driveOn_ = drive > 0.002f || (!settle_ && driveMix_.value > 0.002f);
    if (driveOn_) {
        const float g = 0.6f + 2.4f * drive + 9.0f * drive * drive * drive;
        glide(driveGain_, g);
        glide(driveComp_, 0.85f / tanhFast(0.85f * g) * (1.0f - 0.08f * drive));
        glide(driveMix_, std::min(1.0f, drive * 6.0f));
    }

    const float crush = std::max(p(pCrush), pi(pKit) == static_cast<int>(Kit::LoFi) ? 0.22f : 0.0f);
    crushOn_ = crush > 0.004f;
    if (crushOn_) { // 14 bits / 44 kHz down to 4 bits / 2.7 kHz
        steps_ = exp2Fast(13.0f - 10.0f * crush);
        invSteps_ = 1.0f / steps_;
        holdRate_ = clampf(44100.0f * invSampleRate() * exp2Fast(-4.0f * crush), 0.02f, 1.0f);
    }

    const float f = p(pFilter);
    const float a = std::fabs(f);
    filterOn_ = a > 0.03f || (!settle_ && filterMix_.value > 0.002f);
    if (filterOn_) {
        const bool hp = f > 0.0f;
        if (hp != highPass_ && (settle_ || filterMix_.value < 0.05f)) highPass_ = hp;
        const float hz = highPass_ ? 25.0f * exp2Fast(7.6f * a) : 18000.0f * exp2Fast(-7.8f * a);
        for (auto& s : filter_) s.set(hz, 0.25f + 0.3f * a, invSampleRate(), kInvTick);
        glide(filterMix_, hp == highPass_ ? clampf((a - 0.03f) * 14.0f, 0.0f, 1.0f) : 0.0f);
    } else {
        filterMix_.snap(0.0f);
    }
    setOutputGain(p(pVolume) * kUnity);
    settle_ = false;
}

void BeatboxEngine::voiceStart(unsigned v, int note, float velocity, bool /*legato*/) {
    // Unsmoothed values: a setting sent together with the note belongs to this note.
    const Kit kit = static_cast<Kit>(pi(pKit));
    // Keys above the GM range repeat it a fifth higher and tighter.
    const bool mini = note > kLastKitKey;
    const int key = mini ? note - 60 : note;
    KeySlot slot{Sound::Bass, static_cast<std::int8_t>(key), 0, kChokeKick};
    if (key >= kFirstKitKey) slot = kKeys[key - kFirstKitKey];
    float semis = static_cast<float>(slot.semis);
    float decay = 1.0f;
    if (mini) { semis += 7.0f; decay = 0.6f; }
    if (key == 72 || key == 74) decay *= 3.2f;      // long whistle, long guiro
    else if (key == 80) decay *= 0.12f;             // muted triangle
    else if (key == 86) decay *= 0.35f;             // muted surdo
    else if (key == 87) decay *= 1.6f;

    DrumPatch d = patchFor(kit, slot.sound);
    const Group group = groupOf(slot.sound);
    if (key == 74) d.bursts = 16;

    // Accent: louder, brighter, snappier.
    const float accent = target(pAccent);
    const float lively = accent * (velocity - 0.8f);
    float gain = 1.0f - accent + accent * velocity * (0.35f + 0.65f * velocity);
    float bright = 9.0f * lively;
    float sweep = 1.0f + 0.7f * lively, click = 1.0f + 1.3f * lively;

    // Component tolerance: no two hits are identical.
    const float drift = target(pDrift);
    semis += drift * 0.45f * rng_.next();
    bright += drift * 1.5f * rng_.next();
    gain *= 1.0f + drift * 0.12f * rng_.next();
    decay *= 1.0f + drift * 0.12f * rng_.next();

    switch (group) {
    case Group::Kick:
        sweep *= target(pKickPunch);
        click *= target(pKickClick);
        d.drive = std::min(1.0f, d.drive + target(pKickDrive) * 0.8f + 0.12f * lively);
        d.toneHz = d.toneHz > 0.0f ? std::min(d.toneHz, target(pKickTone)) : target(pKickTone);
        duck_ = 1.0f;
        break;
    case Group::Snare: {
        const float snap = target(pSnareSnappy); // 0.5 = as designed; hard hits rattle the wires more
        const float wires = 2.0f * snap * (1.0f + 0.9f * lively), shell = std::min(1.0f, 2.0f - 1.6f * snap);
        d.bp *= wires; d.hp *= wires; d.lp *= wires; d.bpTail *= wires;
        d.level *= shell; d.level2 *= shell;
        bright += target(pSnareTone);
        break;
    }
    case Group::Clap: break; // C TONE is the group tune, applied below
    case Group::Hat:
    case Group::Open:
    case Group::Cymbal: bright += target(pHatTone); break;
    case Group::Tom: sweep *= target(pTomSweep); break;
    case Group::Perc:
    case Group::kCount: break;
    }
    const float tilt = semisToRatio(bright);
    if (group == Group::Clap) {
        const float shift = semisToRatio(target(pClapTone));
        d.filterHz *= shift;
        d.cutHz *= shift;
    }
    d.filterHz = std::min(d.filterHz * tilt, 17000.0f);
    d.cutHz *= std::min(tilt, 1.4f);
    d.clickHz = std::min(d.clickHz * tilt, 16000.0f);
    d.sweepA *= sweep;
    d.sweepB *= sweep;
    d.click *= std::max(0.0f, click);

    if (slot.choke != 0)
        for (unsigned i = 0; i < kVoices; ++i)
            if (i != v && voices_[i].dsp.active() && voices_[i].choke == slot.choke) voices_[i].dsp.choke();

    Voice& voice = voices_[v];
    voice.group = group;
    voice.choke = slot.choke;
    voice.gain = d.gain * gain;
    voice.pan = 0.01f * static_cast<float>(slot.pan);
    voice.wide = d.wide;
    voice.decay = decay;
    voice.dsp.start(d, semis);
}

void BeatboxEngine::voiceControl(unsigned v) {
    Voice& voice = voices_[v];
    const GroupMod& m = mods_[static_cast<unsigned>(voice.group)];
    float g = voice.gain * m.gain;
    if (voice.group != Group::Kick) g *= 1.0f - p(pPump) * duck_;
    const float pan = voice.pan * p(pSpread);
    voice.dsp.control(m.tune, m.decay * voice.decay, g * (1.0f - pan), g * (1.0f + pan), g * voice.wide);
}

void BeatboxEngine::voiceRender(unsigned v, float* l, float* r, unsigned n) {
    if (voices_[v].group == Group::Kick) voices_[v].dsp.render(kick_, spare_, side_, n); // always centred
    else voices_[v].dsp.render(l, r, side_, n);
}

void BeatboxEngine::onBus(float* l, float* r, unsigned n) {
    // Two short all-passes decorrelate the side signal; it is added to one
    // channel and subtracted from the other, so the mono sum stays untouched.
    for (unsigned i = 0; i < n; ++i) {
        float s = side_[i];
        side_[i] = 0.0f;
        for (unsigned k = 0; k < 2; ++k) {
            const float d = diffuse_[k].readInt(diffuseLen_[k] - 1u);
            const float w = s - 0.6f * d;
            diffuse_[k].write(w);
            s = d + 0.6f * w;
        }
        s *= width_ * 2.4f;
        l[i] += s;
        r[i] -= s;
    }
    for (unsigned i = 0; i < n; ++i) {
        const float k = std::fabs(kick_[i]), a = std::fabs(l[i]), b = std::fabs(r[i]);
        const float m = a > b ? a : b;
        if (k > kickDyn_.peak) kickDyn_.peak = k;
        if (m > restDyn_.peak) restDyn_.peak = m;
    }
    for (unsigned i = 0; i < n; ++i) {
        kick_[i] *= kickDyn_.gain.next();
        const float g = restDyn_.gain.next();
        l[i] *= g;
        r[i] *= g;
    }
    if (driveOn_)
        for (unsigned i = 0; i < n; ++i) {
            const float g = driveGain_.next(), c = driveComp_.next(), m = driveMix_.next();
            kick_[i] += (0.9f * tanhFast(kick_[i] * g) * c - kick_[i]) * m;
            l[i] += (tanhFast(l[i] * g) * c - l[i]) * m;
            r[i] += (tanhFast(r[i] * g) * c - r[i]) * m;
        }
    for (unsigned i = 0; i < n; ++i) {
        l[i] += kick_[i];
        r[i] += kick_[i];
        kick_[i] = 0.0f;
    }
    if (crushOn_)
        for (unsigned i = 0; i < n; ++i) {
            holdPhase_ += holdRate_;
            if (holdPhase_ >= 1.0f) {
                holdPhase_ -= 1.0f;
                // Offset makes the float -> int truncation round to nearest.
                heldL_ = static_cast<float>(static_cast<std::int32_t>(l[i] * steps_ + 65536.5f) - 65536) * invSteps_;
                heldR_ = static_cast<float>(static_cast<std::int32_t>(r[i] * steps_ + 65536.5f) - 65536) * invSteps_;
            }
            l[i] = heldL_;
            r[i] = heldR_;
        }
    if (filterOn_) {
        for (unsigned i = 0; i < n; ++i) {
            const float m = filterMix_.next();
            filter_[0].tick(l[i]);
            filter_[1].tick(r[i]);
            const float a = highPass_ ? filter_[0].x - filter_[0].k * filter_[0].bp - filter_[0].lp : filter_[0].lp;
            const float b = highPass_ ? filter_[1].x - filter_[1].k * filter_[1].bp - filter_[1].lp : filter_[1].lp;
            l[i] += (a - l[i]) * m;
            r[i] += (b - r[i]) * m;
        }
    }
}

} // namespace zero
