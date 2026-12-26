// ZERO-OS — the RANDOM function of the panel: core/patch_randomizer cut into
// slices that fit between two frames, plus the sounds to go back to. The
// scratch engine it auditions on exists only while the feature is in use.
// Panel thread only; everything here may allocate.
#pragma once

#include "core/engine_registry.h"
#include "core/patch_randomizer.h"
#include "presets/preset.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace zero::ui {

class SoundRoller {
public:
    using Mode = PatchRandomizer::Mode;
    // Highest load of a six-note chord a new sound may cause on the Pi.
    static constexpr float kLoadLimit = 0.60f;

    explicit SoundRoller(std::uint32_t seed) : dice_(seed) { dice_.setLoadLimit(kLoadLimit); }

    // Which engine to breed for, and the files to breed from. Drops everything
    // that belonged to another engine.
    void setSource(const std::string& engineId, std::vector<std::string> presetPaths);
    void release(); // frees the scratch engine and the parents
    // Builds the scratch engine if there is none, so that sections() is known.
    bool prepare(const EngineRegistry& registry, double sampleRate);
    const std::vector<std::string>& sections() const { return dice_.sections(); }

    void start(Mode mode, PatchRandomizer::Values current, const std::string& section);
    void cancel() { phase_ = Phase::Idle; }
    bool busy() const { return phase_ != Phase::Idle; }
    enum class Progress : std::uint8_t { Working, Done, Failed };
    // One slice of about `budgetMs`; the first ones build the engine and read the parents.
    Progress step(const EngineRegistry& registry, double sampleRate, float budgetMs);

    const PatchRandomizer::Writes& result() const { return dice_.result(); }
    const std::string& name() const { return dice_.name(); }
    Mode mode() const { return mode_; }
    const std::string& section() const { return section_; }

private:
    enum class Phase : std::uint8_t { Idle, Build, Parents, Breed };

    PatchRandomizer dice_;
    std::string engineId_;
    std::vector<std::string> paths_;
    std::size_t nextParent_ = 0;
    Phase phase_ = Phase::Idle;
    Mode mode_ = Mode::New;
    std::string section_;
    PatchRandomizer::Values current_;
};

// The sounds before the last rolls, newest first out.
struct SoundMemory {
    Preset sound;
    std::string name, path;
    bool edited = false, rolled = false;
};
class SoundHistory {
public:
    static constexpr unsigned kDepth = 8;
    void push(SoundMemory memory);
    bool pop(SoundMemory& out);
    unsigned size() const { return count_; }
    void clear() { count_ = 0; }

private:
    std::array<SoundMemory, kDepth> ring_;
    unsigned head_ = 0, count_ = 0;
};

} // namespace zero::ui
