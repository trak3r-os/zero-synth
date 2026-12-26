#include "ui/sound_roller.h"

#include <chrono>
#include <fstream>
#include <sstream>
#include <utility>

namespace zero::ui {

void SoundRoller::setSource(const std::string& engineId, std::vector<std::string> presetPaths) {
    if (engineId != engineId_) release();
    engineId_ = engineId;
    if (paths_ != presetPaths) { // saved or deleted since: breed from the new bank next time
        paths_ = std::move(presetPaths);
        if (nextParent_ > 0) release();
    }
}

void SoundRoller::release() {
    phase_ = Phase::Idle;
    nextParent_ = 0;
    if (dice_.ready()) dice_.setEngine(nullptr, 44100.0);
}

bool SoundRoller::prepare(const EngineRegistry& registry, double sampleRate) {
    if (dice_.ready()) return true;
    auto scratch = registry.create(engineId_);
    if (!scratch || !scratch->initialize(sampleRate, 256)) return false;
    dice_.setEngine(std::move(scratch), sampleRate);
    nextParent_ = 0;
    return true;
}

void SoundRoller::start(Mode mode, PatchRandomizer::Values current, const std::string& section) {
    mode_ = mode;
    section_ = section;
    current_ = std::move(current);
    phase_ = Phase::Build;
}

SoundRoller::Progress SoundRoller::step(const EngineRegistry& registry, double sampleRate, float budgetMs) {
    using Clock = std::chrono::steady_clock;
    const auto end = Clock::now() + std::chrono::microseconds(static_cast<long>(budgetMs * 1000.0f));
    do {
        switch (phase_) {
        case Phase::Idle: return Progress::Failed;
        case Phase::Build:
            if (dice_.ready()) { phase_ = Phase::Parents; break; }
            if (!prepare(registry, sampleRate)) { phase_ = Phase::Idle; return Progress::Failed; }
            phase_ = Phase::Parents;
            return Progress::Working; // building took its time already: let the panel draw
        case Phase::Parents:
            if (nextParent_ < paths_.size()) {
                std::ifstream f(paths_[nextParent_++]);
                std::ostringstream text;
                text << f.rdbuf();
                Preset p;
                std::string error; // broken files were reported when the list was read
                if (f && presetFromJson(text.str(), p, error) && p.engineId == engineId_) dice_.addParent(p.parameters);
                break;
            }
            dice_.begin(mode_, current_, section_);
            phase_ = Phase::Breed;
            break;
        case Phase::Breed:
            if (dice_.step(256)) {
                phase_ = Phase::Idle;
                return dice_.result().empty() ? Progress::Failed : Progress::Done;
            }
            break;
        }
    } while (Clock::now() < end);
    return Progress::Working;
}

void SoundHistory::push(SoundMemory memory) {
    ring_[head_] = std::move(memory);
    head_ = (head_ + 1u) % kDepth;
    if (count_ < kDepth) ++count_;
}

bool SoundHistory::pop(SoundMemory& out) {
    if (count_ == 0) return false;
    head_ = (head_ + kDepth - 1u) % kDepth;
    --count_;
    out = std::move(ring_[head_]);
    return true;
}

} // namespace zero::ui
