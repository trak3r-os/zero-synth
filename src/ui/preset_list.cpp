#include "ui/preset_list.h"

#include "ui/browse.h"

#include <algorithm>
#include <cstdio>
#include <dirent.h>

namespace zero::ui {

namespace {
bool readFile(const std::string& path, std::string& out) {
    out.clear();
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char block[2048];
    std::size_t n;
    while ((n = std::fread(block, 1, sizeof(block), f)) > 0) out.append(block, n);
    const bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool before(const PresetEntry& a, const PresetEntry& b) {
    if (a.group != b.group) return a.group < b.group;
    auto small = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    const auto less = [&](char x, char y) { return small(x) < small(y); };
    if (std::lexicographical_compare(a.title.begin(), a.title.end(), b.title.begin(), b.title.end(), less)) return true;
    if (std::lexicographical_compare(b.title.begin(), b.title.end(), a.title.begin(), a.title.end(), less)) return false;
    return a.file < b.file;
}
} // namespace

const char* PresetList::groupName(std::uint8_t group) {
    return group < kNoCategory ? kPresetCategories[group] : group == kUser ? "USER" : "PRESET";
}

void PresetList::begin(const std::string& engineId, const std::string& factoryRoot, const std::string& userRoot) {
    engineId_ = engineId;
    factoryRoot_ = factoryRoot;
    userRoot_ = userRoot;
    files_.clear();
    entries_.clear();
    next_ = 0;
    pending_ = true;
    listed_ = false;
}

void PresetList::lookUp() {
    listed_ = true;
    auto scan = [&](const std::string& root, std::uint8_t group) {
        if (root.empty()) return;
        const std::string dir = root + "/" + engineId_;
        const std::size_t first = files_.size();
        if (DIR* d = opendir(dir.c_str())) {
            while (const dirent* entry = readdir(d)) {
                const std::string name = entry->d_name;
                if (name.size() <= 5 || name.compare(name.size() - 5, 5, ".json") != 0) continue;
                PresetEntry e;
                e.file = name.substr(0, name.size() - 5);
                e.path = dir + "/" + name;
                e.group = group;
                files_.push_back(std::move(e));
            }
            closedir(d);
        }
        std::sort(files_.begin() + static_cast<std::ptrdiff_t>(first), files_.end(),
                  [](const PresetEntry& a, const PresetEntry& b) { return a.file < b.file; });
    };
    scan(factoryRoot_, kNoCategory);
    if (userRoot_ != factoryRoot_) scan(userRoot_, kUser);
    entries_.reserve(files_.size());
}

bool PresetList::step(unsigned files) {
    if (!pending_) return true;
    if (!listed_) {
        lookUp();
        if (files > 0) --files;
    }
    for (; files > 0 && next_ < files_.size(); --files, ++next_) {
        PresetEntry& e = files_[next_];
        PresetHeader header;
        std::string error;
        if (!readFile(e.path, text_) || !scanPresetHeader(text_, header, error)) {
            std::fprintf(stderr, "[zero-os] panel: preset %s ignored: %s\n", e.path.c_str(),
                         error.empty() ? "cannot be read" : error.c_str());
            continue;
        }
        if (header.engineId != engineId_) continue; // a bank may hold patches for other engines
        e.title = header.name.empty() ? e.file : header.name;
        if (e.group != kUser) {
            const int category = presetCategoryIndex(header.category);
            if (category >= 0) e.group = static_cast<std::uint8_t>(category);
        }
        entries_.push_back(std::move(e));
    }
    if (next_ < files_.size()) return false;
    sort();
    files_.clear();
    pending_ = false;
    return true;
}

void PresetList::sort() { std::sort(entries_.begin(), entries_.end(), before); }

int PresetList::find(const std::string& path) const {
    if (path.empty()) return -1;
    for (std::size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].path == path) return static_cast<int>(i);
    return -1;
}

int PresetList::jump(int from, int direction) const {
    return groupJump(static_cast<int>(entries_.size()), from, direction,
                     [&](int i) { return entries_[static_cast<std::size_t>(i)].group; });
}

void PresetList::put(PresetEntry entry) {
    remove(entry.path);
    entries_.push_back(std::move(entry));
    sort();
}

void PresetList::remove(const std::string& path) {
    const int i = find(path);
    if (i >= 0) entries_.erase(entries_.begin() + i);
}

} // namespace zero::ui
