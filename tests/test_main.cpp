#include "test_framework.h"

#include <cstring>

// --filter TEXT  run the cases whose "Suite.Name" contains TEXT
// --exact NAME   run exactly one case
// --list         print every case name (used by scripts/test-parallel.sh)
int main(int argc, char** argv) {
    std::string filter;
    bool exact = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--filter") == 0 && i + 1 < argc) filter = argv[++i];
        else if (std::strcmp(argv[i], "--exact") == 0 && i + 1 < argc) { filter = argv[++i]; exact = true; }
        else if (std::strcmp(argv[i], "--list") == 0) {
            for (const auto& tc : zero::test::registry()) std::printf("%s.%s\n", tc.suite.c_str(), tc.name.c_str());
            return 0;
        }
    }
    return zero::test::runAll(filter, exact);
}
