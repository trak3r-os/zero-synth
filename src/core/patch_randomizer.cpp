#include "core/patch_randomizer.h"

#include "core/fp_mode.h"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace zero {

namespace {

constexpr unsigned kMaxCandidates = 8;
constexpr unsigned kMaxLevelPasses = 3;
constexpr unsigned kChunk = 256;
constexpr float kNewTargetDb = -16.0f;
constexpr float kSilentDb = -50.0f;
constexpr float kToleranceDb = 2.5f;

double threadSeconds() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
}

float toDb(float power) { return 10.0f * std::log10(power + 1.0e-12f); }

bool has(const std::string& name, const char* text) { return name.find(text) != std::string::npos; }

template <std::size_t N>
bool hasAny(const std::string& name, const char* const (&words)[N]) {
    return std::any_of(std::begin(words), std::end(words), [&](const char* w) { return has(name, w); });
}

// Interval and tuning controls: changed at random they only put a patch out of
// tune, so they are inherited, never varied.
bool isTuning(const ParameterDescriptor& d) {
    static const char* const kWords[] = {"SEMI", "RANGE", "OCT", "TRANSPOSE", "INT2", "INT3", "RATIO", "INTERVAL", "COARSE", "CENTS"};
    if (d.unit == "st") return true;
    if (hasAny(d.name, kWords)) return true;
    if (has(d.name, "PITCH") && !has(d.name, ">PITCH")) return true;
    return has(d.name, "TUNE") && !has(d.name, "DETUNE") && !has(d.name, "DTUNE");
}
// A little goes a long way.
bool isDelicate(const ParameterDescriptor& d) {
    static const char* const kWords[] = {">PITCH", "VIB", "DETUN", "DTUNE", "DTN", "FINE", "GLIDE", "PORTA", "SLIDE", "FEEDBACK", "FDBK", "TRIG", "TREMOLO"};
    return hasAny(d.name, kWords) || (has(d.name, "MODE") && !has(d.name, "MODEL")); // play modes; a MODEL is free
}
bool isEnvelope(const std::string& name) {
    static const char* const kWords[] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE", "ATK", "DEC", "SUS", "REL"};
    return hasAny(name, kWords);
}

} // namespace

std::uint32_t PatchRandomizer::next() { // xorshift32
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
}

float PatchRandomizer::normal() { // close enough to a bell curve, bounded at +-3
    return 2.0f * (uniform() + uniform() + uniform() - 1.5f);
}

// --- engine and parents --------------------------------------------------------

void PatchRandomizer::setEngine(std::unique_ptr<SynthEngine> scratch, double sampleRate) {
    scratch_ = std::move(scratch);
    sampleRate_ = sampleRate;
    genes_.clear();
    sectionNames_.clear();
    parents_.clear();
    volumeGene_ = -1;
    phase_ = Phase::Idle;
    result_.clear();
    if (!scratch_) return;
    left_.assign(kChunk, 0.0f);
    right_.assign(kChunk, 0.0f);

    for (const ParameterDescriptor& d : scratch_->parameterDescriptors()) {
        Gene g;
        g.id = d.id;
        g.def = mapRealToNormalized(d, d.defaultValue);
        if (d.type == ParameterType::Enumerated) g.options = static_cast<unsigned>(d.options.size());
        else if (d.type != ParameterType::Continuous) g.options = static_cast<unsigned>(d.max - d.min + 1.5f);
        // Engines without panel sections: envelope and everything else.
        const std::string section = !d.group.empty() ? d.group : (isEnvelope(d.name) ? "ENV" : "TONE");
        const auto it = std::find(sectionNames_.begin(), sectionNames_.end(), section);
        g.section = static_cast<unsigned>(it - sectionNames_.begin());
        if (it == sectionNames_.end()) sectionNames_.push_back(section);
        if (d.name == "VOLUME") {
            g.kind = Kind::Volume;
            volumeGene_ = static_cast<int>(genes_.size());
        } else if (isTuning(d)) g.kind = Kind::Tuning;
        else if (isDelicate(d)) g.kind = Kind::Delicate;
        genes_.push_back(g);
    }
    findAliases();
    // A section made only of aliases (the macro page) has nothing to roll.
    for (unsigned s = static_cast<unsigned>(sectionNames_.size()); s-- > 0;) {
        const bool used = std::any_of(genes_.begin(), genes_.end(), [s](const Gene& g) {
            return g.section == s && g.kind != Kind::Alias && g.kind != Kind::Volume;
        });
        if (used) continue;
        sectionNames_.erase(sectionNames_.begin() + s);
        for (Gene& g : genes_)
            if (g.section > s) --g.section;
            else if (g.section == s) g.section = ~0u;
    }
}

// Macros (21..24) are often a second handle on another parameter. Treated as
// genes of their own they would overwrite what they point to.
void PatchRandomizer::findAliases() {
    std::vector<float> before(genes_.size());
    for (Gene& macro : genes_) {
        if (macro.id < 21 || macro.id > 24) continue;
        for (std::size_t i = 0; i < genes_.size(); ++i) before[i] = scratch_->getParameter(genes_[i].id);
        const float old = scratch_->getParameter(macro.id);
        scratch_->setParameter(macro.id, old > 0.5f ? 0.0f : 1.0f);
        for (std::size_t i = 0; i < genes_.size(); ++i)
            if (genes_[i].id != macro.id && genes_[i].kind != Kind::Alias &&
                std::fabs(scratch_->getParameter(genes_[i].id) - before[i]) > 0.01f)
                macro.kind = Kind::Alias;
        scratch_->setParameter(macro.id, old);
    }
}

PatchRandomizer::Genome PatchRandomizer::genomeFrom(const Values& values) const {
    Genome g(genes_.size());
    for (std::size_t i = 0; i < genes_.size(); ++i) {
        const auto it = values.find(genes_[i].id);
        g[i] = it == values.end() ? genes_[i].def : std::clamp(it->second, 0.0f, 1.0f);
    }
    return g;
}

void PatchRandomizer::addParent(const Values& preset) {
    if (scratch_) parents_.push_back(genomeFrom(preset));
}

// --- breeding --------------------------------------------------------------------

void PatchRandomizer::vary(Genome& g, unsigned section, bool all, float chance, float amount, float switchChance) {
    for (std::size_t i = 0; i < genes_.size(); ++i) {
        const Gene& gene = genes_[i];
        if (!all && gene.section != section) continue;
        if (gene.kind == Kind::Alias || gene.kind == Kind::Volume || gene.kind == Kind::Tuning) continue;
        const float scale = gene.kind == Kind::Delicate ? 0.3f : 1.0f;
        if (gene.options > 1) {
            if (uniform() < switchChance * scale)
                g[i] = static_cast<float>(pick(gene.options)) / static_cast<float>(gene.options - 1);
        } else if (uniform() < chance) {
            // An amount at zero is usually off on purpose: it wakes up rarely.
            if (g[i] <= 0.0f && uniform() > 0.3f) continue;
            g[i] = std::clamp(g[i] + normal() * amount * scale, 0.0f, 1.0f);
        }
    }
}

void PatchRandomizer::breed() {
    if (parents_.empty()) parents_.push_back(genomeFrom({}));
    const unsigned count = static_cast<unsigned>(parents_.size());
    const auto inherit = [&](unsigned section, const Genome& from) {
        for (std::size_t i = 0; i < genes_.size(); ++i)
            if (genes_[i].section == section && genes_[i].kind != Kind::Alias) candidate_[i] = from[i];
    };
    switch (mode_) {
    case Mode::New: {
        const Genome& a = parents_[pick(count)];
        const Genome& b = parents_[pick(count)];
        const Genome& c = parents_[pick(count)];
        candidate_ = a;
        for (unsigned s = 0; s < sectionNames_.size(); ++s) {
            const float u = uniform();
            if (u > 0.8f) inherit(s, c);
            else if (u > 0.45f) inherit(s, b);
        }
        vary(candidate_, 0, true, 0.4f, count > 1 ? 0.07f : 0.16f, 0.06f);
        break;
    }
    case Mode::Wild:
        candidate_ = parents_[pick(count)];
        for (unsigned s = 0; s < sectionNames_.size(); ++s) inherit(s, parents_[pick(count)]);
        vary(candidate_, 0, true, 0.65f, 0.17f, 0.28f);
        break;
    case Mode::Mutate:
        candidate_ = current_;
        vary(candidate_, 0, true, 0.45f, 0.075f, 0.035f);
        break;
    case Mode::Section:
        candidate_ = current_;
        inherit(section_, parents_[pick(count)]);
        vary(candidate_, section_, false, 0.6f, 0.12f, 0.15f);
        break;
    }
    if (volumeGene_ >= 0) candidate_[static_cast<std::size_t>(volumeGene_)] =
        mode_ == Mode::New || mode_ == Mode::Wild ? 0.7f : current_[static_cast<std::size_t>(volumeGene_)];
}

void PatchRandomizer::makeName() {
    static const char* const kFirst[] = {"Velvet", "Acid", "Broken", "Neon", "Lunar", "Rusty", "Liquid", "Frozen", "Solar", "Hollow",
                                         "Electric", "Secret", "Toxic", "Golden", "Phantom", "Burning", "Plastic", "Midnight", "Turbo", "Lazy",
                                         "Cosmic", "Feral", "Crystal", "Dusty", "Magnetic", "Silent", "Crooked", "Atomic", "Marble", "Savage",
                                         "Paper", "Radio"};
    static const char* const kSecond[] = {"Comet", "Tiger", "Engine", "Mirror", "Orchid", "Reactor", "Temple", "Serpent", "Signal", "Cactus",
                                          "Tunnel", "Mantis", "Harbor", "Pulse", "Volcano", "Ghost", "Circuit", "Falcon", "Canyon", "Motel",
                                          "Lagoon", "Hammer", "Satin", "Monsoon", "Beetle", "Arcade", "Glacier", "Riot", "Lantern", "Nebula",
                                          "Dragon", "Echo"};
    do {
        name_ = std::string(kFirst[pick(32)]) + " " + kSecond[pick(32)];
    } while (name_.size() > 16);
}

// --- audition ----------------------------------------------------------------------

void PatchRandomizer::render() { // engines add to the buffers they are given
    std::fill(left_.begin(), left_.end(), 0.0f);
    std::fill(right_.begin(), right_.end(), 0.0f);
    scratch_->process(left_.data(), right_.data(), kChunk);
}

void PatchRandomizer::startAudition(const Genome& g) {
    scratch_->reset();
    // Highest id first, like presets: where two ids share a value the canonical
    // (lower) one wins. Aliased macros are left out and follow their target.
    std::vector<std::size_t> order(genes_.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) { return genes_[a].id > genes_[b].id; });
    for (std::size_t i : order)
        if (genes_[i].kind != Kind::Alias) scratch_->setParameter(genes_[i].id, g[i]);
    // Let smoothed parameters settle so that the first note is judged fairly.
    for (unsigned n = 0; n < static_cast<unsigned>(0.05 * sampleRate_); n += kChunk) render();

    played_ = chordAt_ = windowFill_ = chordFrames_ = 0;
    windowSum_ = dcSum_ = chordCpu_ = 0.0;
    loudest_ = peak_ = load_ = 0.0f;
    broken_ = false;
    scratch_->noteOn(48, 0.85f, 0);
}

// One note until it stops growing (0.4 to 2.5 s), then a chord that shows the
// cost of several voices.
bool PatchRandomizer::audition(unsigned frames) {
    static constexpr int kChord[] = {55, 60, 64, 67, 72};
    const unsigned window = static_cast<unsigned>(0.1 * sampleRate_), shortest = 4 * window, longest = 25 * window, chord = 3 * window;
    for (unsigned done = 0; done < frames; done += kChunk) {
        const double t0 = threadSeconds();
        render();
        if (chordAt_ != 0) {
            chordCpu_ += threadSeconds() - t0;
            chordFrames_ += kChunk;
        }
        played_ += kChunk;
        for (unsigned i = 0; i < kChunk; ++i) {
            const float l = left_[i], r = right_[i];
            if (!std::isfinite(l) || !std::isfinite(r)) { broken_ = true; return true; }
            peak_ = std::max(peak_, std::max(std::fabs(l), std::fabs(r)));
            windowSum_ += 0.5 * (static_cast<double>(l) * l + static_cast<double>(r) * r);
            dcSum_ += 0.5 * (static_cast<double>(l) + r);
        }
        windowFill_ += kChunk;
        if (windowFill_ < window) continue;
        const float power = static_cast<float>(windowSum_ / windowFill_);
        windowFill_ = 0;
        windowSum_ = 0.0;
        if (chordAt_ == 0) {
            const bool growing = power > 1.05f * loudest_;
            loudest_ = std::max(loudest_, power);
            if ((played_ >= shortest && !growing) || played_ >= longest) {
                chordAt_ = played_;
                const unsigned extra = std::min(5u, std::max(1u, scratch_->info().maxVoices) - 1u);
                for (unsigned i = 0; i < extra; ++i) scratch_->noteOn(kChord[i], 0.85f, 0);
            }
        } else if (played_ >= chordAt_ + chord) {
            load_ = static_cast<float>(chordCpu_ * sampleRate_ / chordFrames_);
            return true;
        }
    }
    return false;
}

void PatchRandomizer::judge() {
    const float level = toDb(loudest_);
    const float dc = static_cast<float>(std::fabs(dcSum_ / std::max(1u, played_)));
    if (broken_ || level < kSilentDb || dc > 0.05f || load_ > loadLimit_) {
        breed();
        ++tried_;
        levelPasses_ = 0;
        return;
    }
    // Keep the best so far: closest to the wanted level.
    const float miss = std::fabs(level - targetDb_);
    if (best_.empty() || miss < bestScore_) {
        best_ = candidate_;
        bestScore_ = miss;
        bestLevelDb_ = level;
    }
    float& volume = candidate_[static_cast<std::size_t>(std::max(0, volumeGene_))];
    const bool stuck = volumeGene_ < 0 || (level < targetDb_ && volume >= 1.0f);
    if (miss <= kToleranceDb || levelPasses_ >= kMaxLevelPasses) {
        if (miss <= 8.0f) { finish(); return; }
    } else if (!stuck) {
        // The volume law differs between engines (linear to square): a careful
        // step in between converges for all of them.
        volume = std::clamp(volume * std::pow(10.0f, 0.036f * (targetDb_ - level)), 0.02f, 1.0f);
        ++levelPasses_;
        return;
    } else if (miss <= 8.0f) { finish(); return; }
    breed();
    ++tried_;
    levelPasses_ = 0;
}

// --- public work loop ----------------------------------------------------------------

void PatchRandomizer::begin(Mode mode, const Values& current, const std::string& section) {
    result_.clear();
    if (!scratch_) return;
    mode_ = mode;
    current_ = genomeFrom(current);
    const auto it = std::find(sectionNames_.begin(), sectionNames_.end(), section);
    if (mode == Mode::Section && it == sectionNames_.end()) mode_ = Mode::Mutate;
    section_ = static_cast<unsigned>(it - sectionNames_.begin());
    best_.clear();
    bestLevelDb_ = -120.0f;
    targetDb_ = kNewTargetDb;
    tried_ = levelPasses_ = 0;
    makeName();
    if (mode_ == Mode::Mutate || mode_ == Mode::Section) {
        // Changes of the current sound keep its loudness.
        phase_ = Phase::Reference;
        startAudition(current_);
    } else {
        phase_ = Phase::Candidate;
        breed();
        tried_ = 1;
        startAudition(candidate_);
    }
}

bool PatchRandomizer::step(unsigned frames) {
    if (phase_ == Phase::Idle) return true;
    enableFlushToZero(); // decaying tails would trap on denormals on the Pi
    if (!audition(frames)) return false;
    if (phase_ == Phase::Reference) {
        const float level = toDb(loudest_);
        if (!broken_ && level > -30.0f) targetDb_ = std::min(level, -9.0f);
        phase_ = Phase::Candidate;
        breed();
        tried_ = 1;
    } else {
        judge();
        if (phase_ == Phase::Idle) return true;
        if (tried_ > kMaxCandidates) {
            // Nothing passed: the closest attempt, or a preset as it is.
            if (best_.empty()) best_ = mode_ == Mode::New || mode_ == Mode::Wild ? parents_[pick(static_cast<unsigned>(parents_.size()))] : current_;
            finish();
            return true;
        }
    }
    startAudition(candidate_);
    return false;
}

void PatchRandomizer::finish() {
    // Read everything back from an engine that received the patch, so that ids
    // sharing a value agree with each other.
    startAudition(best_);
    scratch_->reset();
    result_.clear();
    for (const Gene& g : genes_) result_.emplace_back(g.id, scratch_->getParameter(g.id));
    std::sort(result_.begin(), result_.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    phase_ = Phase::Idle;
}

} // namespace zero
