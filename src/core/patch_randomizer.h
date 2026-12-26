// ZERO-OS — musical patch randomizer, for any engine.
// Uniform random parameters give mostly silence, screeches or mud, so new
// patches are bred instead: every section (oscillators, filter, envelopes...)
// is inherited whole from one of the engine's own presets and then varied, which
// keeps tunings, envelopes and mixer settings that belong together. Each
// candidate is played silently on a scratch engine: mute, broken or too
// expensive ones are thrown away and VOLUME is set by measurement.
//
// Runs outside the audio thread (it allocates). The work is split into step()
// calls so that a user interface can keep drawing between them.
#pragma once

#include "core/engine.h"
#include "core/parameter.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace zero {

class PatchRandomizer {
public:
    enum class Mode : std::uint8_t {
        New,     // a different sound, close in quality to the presets
        Mutate,  // the current sound, slightly changed
        Wild,    // anything goes
        Section  // the current sound with one section replaced
    };
    using Values = std::map<ParameterId, float>;            // normalized
    using Writes = std::vector<std::pair<ParameterId, float>>; // in the order an engine must receive them

    explicit PatchRandomizer(std::uint32_t seed = 1) : rng_(seed ? seed : 1u) {}

    // `scratch` must be initialized at `sampleRate` and is owned from now on.
    // Forgets the parents of the previous engine.
    void setEngine(std::unique_ptr<SynthEngine> scratch, double sampleRate);
    bool ready() const { return scratch_ != nullptr; }
    // Adds one preset of this engine to breed from; missing ids take the
    // engine's defaults. Without parents the default patch is the only one.
    void addParent(const Values& preset);
    std::size_t parentCount() const { return parents_.size(); }
    // Sections that can be rolled on their own, in panel order.
    const std::vector<std::string>& sections() const { return sectionNames_; }

    // Highest load accepted for a chord, as a fraction of real time.
    void setLoadLimit(float fraction) { loadLimit_ = fraction; }

    void begin(Mode mode, const Values& current, const std::string& section = "");
    // Renders up to `frames` samples of the audition. True when finished.
    bool step(unsigned frames = 1024);

    // The complete patch: every parameter of the engine, highest id first.
    const Writes& result() const { return result_; }
    const std::string& name() const { return name_; } // e.g. "Velvet Comet", at most 16 characters
    float levelDb() const { return bestLevelDb_; }    // loudest 0.1 s of one note, dBFS
    unsigned candidatesTried() const { return tried_; }

private:
    enum class Kind : std::uint8_t { Free, Tuning, Delicate, Volume, Alias };
    struct Gene {
        ParameterId id = 0;
        Kind kind = Kind::Free;
        unsigned options = 0; // > 0: a switch with that many positions
        unsigned section = 0;
        float def = 0.0f;
    };
    using Genome = std::vector<float>;
    enum class Phase : std::uint8_t { Idle, Reference, Candidate };

    std::uint32_t next();
    float uniform() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }
    float normal();
    unsigned pick(unsigned n) { return static_cast<unsigned>((static_cast<std::uint64_t>(next()) * n) >> 32); }

    void findAliases();
    Genome genomeFrom(const Values& values) const;
    void vary(Genome& g, unsigned section, bool all, float chance, float amount, float switchChance);
    void breed();
    void makeName();

    void render();
    void startAudition(const Genome& g);
    bool audition(unsigned frames); // true when the measurement is complete
    void judge();
    void finish();

    std::unique_ptr<SynthEngine> scratch_;
    double sampleRate_ = 44100.0;
    std::vector<Gene> genes_;
    std::vector<std::string> sectionNames_;
    std::vector<Genome> parents_;
    int volumeGene_ = -1;
    float loadLimit_ = 0.65f;

    Mode mode_ = Mode::New;
    unsigned section_ = 0;
    Genome current_, candidate_, best_;
    Phase phase_ = Phase::Idle;
    unsigned tried_ = 0, levelPasses_ = 0;
    float targetDb_ = -16.0f, bestLevelDb_ = -120.0f, bestScore_ = 0.0f;

    // Audition state.
    std::vector<float> left_, right_;
    unsigned played_ = 0, chordAt_ = 0, windowFill_ = 0;
    double windowSum_ = 0.0, dcSum_ = 0.0;
    float loudest_ = 0.0f, peak_ = 0.0f, load_ = 0.0f;
    double chordCpu_ = 0.0;
    unsigned chordFrames_ = 0;
    bool broken_ = false;

    Writes result_;
    std::string name_;
    std::uint32_t rng_;
};

} // namespace zero
