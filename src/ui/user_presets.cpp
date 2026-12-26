#include "ui/user_presets.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zero::ui {

namespace {

bool isDirectory(const std::string& path) {
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// Creates only what is missing: under the service everything above
// $STATE_DIRECTORY is read-only and must not even be tried.
bool makeDirs(const std::string& dir) {
    if (isDirectory(dir)) return true;
    const std::size_t slash = dir.rfind('/');
    if (slash != std::string::npos && slash > 0 && !makeDirs(dir.substr(0, slash))) return false;
    return ::mkdir(dir.c_str(), 0755) == 0 || (errno == EEXIST && isDirectory(dir));
}

std::string parentOf(const std::string& path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string::npos ? "." : path.substr(0, slash);
}

// Makes a rename or unlink itself survive a power cut.
void syncDirectory(const std::string& dir) {
    const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

} // namespace

std::string defaultUserPresetRoot() {
    if (const char* state = std::getenv("STATE_DIRECTORY"); state && *state) {
        std::string first(state); // systemd separates several directories with ':'
        return first.substr(0, first.find(':')) + "/presets";
    }
    if (const char* home = std::getenv("HOME"); home && *home) return std::string(home) + "/.zero-os/presets";
    return {};
}

bool nextUserPreset(const std::string& root, const std::string& engineId, UserPresetFile& out) {
    if (root.empty() || engineId.empty()) return false;
    for (int n = 1; n <= kMaxUserPresets; ++n) {
        char stem[16], name[16];
        std::snprintf(stem, sizeof(stem), "user_%02d", n);
        std::snprintf(name, sizeof(name), "USER %02d", n);
        const std::string path = root + "/" + engineId + "/" + stem + ".json";
        if (::access(path.c_str(), F_OK) == 0) continue;
        out = UserPresetFile{name, path};
        return true;
    }
    return false;
}

bool writePresetFile(const std::string& path, const Preset& preset, std::string& error) {
    auto fail = [&](const char* what) {
        error = std::string(what) + " " + path + ": " + std::strerror(errno);
        return false;
    };
    const std::string dir = parentOf(path);
    if (!makeDirs(dir)) return fail("cannot create the directory of");
    const std::string text = presetToJson(preset) + "\n";
    const std::string tmp = path + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return fail("cannot create");
    std::size_t done = 0;
    while (done < text.size()) {
        const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            fail("cannot write");
            ::close(fd);
            ::unlink(tmp.c_str());
            return false;
        }
        done += static_cast<std::size_t>(n);
    }
    const bool synced = ::fsync(fd) == 0;
    const bool closed = ::close(fd) == 0;
    if (!synced || !closed || std::rename(tmp.c_str(), path.c_str()) != 0) {
        fail("cannot finish");
        ::unlink(tmp.c_str());
        return false;
    }
    syncDirectory(dir);
    return true;
}

bool deleteUserPreset(const std::string& root, const std::string& path, std::string& error) {
    if (root.empty() || path.compare(0, root.size() + 1, root + "/") != 0 || path.find("/../") != std::string::npos) {
        error = "not a user preset: " + path;
        return false;
    }
    if (::unlink(path.c_str()) != 0) {
        error = "cannot delete " + path + ": " + std::strerror(errno);
        return false;
    }
    syncDirectory(parentOf(path));
    return true;
}

} // namespace zero::ui
