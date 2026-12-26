// ZERO-OS — the presets of one engine as the panel's browser shows them: factory
// presets by category and name, then the ones saved on this unit under USER.
// Reading 80 files takes longer than a frame on the Pi Zero, so the list is read
// a few files at a time between frames. Panel thread only.
#pragma once

#include "presets/preset.h"

#include <cstdint>
#include <string>
#include <vector>

namespace zero::ui {

struct PresetEntry {
    std::string file;  // file name without .json
    std::string path;
    std::string title; // name inside the file
    std::uint8_t group = 0;
};

class PresetList {
public:
    // Groups: the preset categories in their order, then these two.
    static constexpr std::uint8_t kNoCategory = static_cast<std::uint8_t>(kPresetCategoryCount);
    static constexpr std::uint8_t kUser = kNoCategory + 1;
    static const char* groupName(std::uint8_t group); // "BASS", "PRESET", "USER"

    // Starts over with <factoryRoot>/<engineId>/*.json and <userRoot>/<engineId>/*.json.
    // Only looks up the file names, on the first step().
    void begin(const std::string& engineId, const std::string& factoryRoot, const std::string& userRoot);
    // Reads up to `files` files. True when the list is complete and sorted.
    bool step(unsigned files);
    bool ready() const { return !pending_; }
    // Progress while reading.
    unsigned read() const { return static_cast<unsigned>(next_); }
    unsigned total() const { return static_cast<unsigned>(files_.size()); }

    // Complete lists only.
    const std::vector<PresetEntry>& entries() const { return entries_; }
    int find(const std::string& path) const; // -1 = not listed
    // First entry of the next (+1) or, from inside a group, of this or the previous (-1) group; wraps around.
    int jump(int from, int direction) const;
    // After saving or deleting one user preset: no need to read the others again.
    void put(PresetEntry entry);
    void remove(const std::string& path);

private:
    void lookUp();
    void sort();

    std::string engineId_, factoryRoot_, userRoot_;
    std::vector<PresetEntry> files_;   // found, not read yet from next_ on
    std::vector<PresetEntry> entries_;
    std::string text_;
    std::size_t next_ = 0;
    bool pending_ = false, listed_ = false;
};

} // namespace zero::ui
