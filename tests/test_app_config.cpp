// ZERO-OS — tests for the /etc/zero-os/zero-os.conf parser.
#include "core/app_config.h"
#include "test_framework.h"

#include <cstdio>
#include <fstream>

using namespace zero;

namespace {
std::string writeTemp(const std::string& content) {
    std::string path = std::string("/tmp/zero-os-conf-test-") +
                       std::to_string(reinterpret_cast<unsigned long>(&content)) + ".conf";
    std::ofstream f(path);
    f << content;
    return path;
}
} // namespace

ZERO_TEST(AppConfig, DefaultsWhenFileMissing) {
    AppConfig c;
    ZERO_CHECK(!c.loadFile("/tmp/zero-os-conf-does-not-exist.conf"));
    ZERO_CHECK(c.profile == "audioface");
    ZERO_CHECK(c.trackerPcm == "auto");
    ZERO_CHECK(c.trackerMidi == "auto");
}

ZERO_TEST(AppConfig, ParsesAllKeys) {
    std::string p = writeTemp(
        "# comment\n"
        "profile=standalone\n"
        "tracker_pcm=hw:TRACK3R,0\n"
        "tracker_midi=24:0,24:1\n"
        "tracker_vid=0x1234\n"
        "tracker_pid=5678\n"
        "unknown_key=ignored\n");
    AppConfig c;
    ZERO_CHECK(c.loadFile(p));
    ZERO_CHECK(c.profile == "standalone");
    ZERO_CHECK(c.trackerPcm == "hw:TRACK3R,0");
    ZERO_CHECK(c.trackerMidi == "24:0,24:1");
    ZERO_CHECK(c.trackerVid == 0x1234);
    ZERO_CHECK(c.trackerPid == 5678);
    std::remove(p.c_str());
}

ZERO_TEST(AppConfig, RejectsInvalidProfile) {
    std::string p = writeTemp("profile=host\n");
    AppConfig c;
    ZERO_CHECK(!c.loadFile(p)); // typo must not silently pick a role
    std::remove(p.c_str());
}

ZERO_TEST(AppConfig, RejectsInvalidNumber) {
    std::string p = writeTemp("tracker_vid=notanumber\n");
    AppConfig c;
    ZERO_CHECK(!c.loadFile(p));
    std::remove(p.c_str());
}

ZERO_TEST(AppConfig, ProfileValidation) {
    ZERO_CHECK(AppConfig::isValidProfile("audioface"));
    ZERO_CHECK(AppConfig::isValidProfile("standalone"));
    ZERO_CHECK(!AppConfig::isValidProfile("auto"));
    ZERO_CHECK(!AppConfig::isValidProfile(""));
}
