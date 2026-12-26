// ZERO-OS — minimal test framework (no external dependencies).
#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace zero::test {

struct TestCase {
    std::string suite;
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}

inline int& failureCount() {
    static int n = 0;
    return n;
}

struct Registrar {
    Registrar(const std::string& suite, const std::string& name, std::function<void()> fn) {
        registry().push_back({suite, name, std::move(fn)});
    }
};

// Share of a long sweep this process handles: ZERO_TEST_SHARD="k/n" (default
// 0/1 = everything). Sweeps call shardOwns(i) with a running item number.
inline bool shardOwns(unsigned item) {
    unsigned k = 0, n = 1;
    if (const char* s = std::getenv("ZERO_TEST_SHARD"))
        if (std::sscanf(s, "%u/%u", &k, &n) != 2 || n == 0) { k = 0; n = 1; }
    return item % n == k;
}

inline int runAll(const std::string& filter = "", bool exact = false) {
    int passed = 0, failed = 0, skipped = 0;
    for (auto& tc : registry()) {
        std::string full = tc.suite + "." + tc.name;
        if (!filter.empty() && (exact ? full != filter : full.find(filter) == std::string::npos)) {
            ++skipped;
            continue;
        }
        int before = failureCount();
        try {
            tc.fn();
        } catch (const std::exception& e) {
            std::printf("  EXCEPTION in %s: %s\n", full.c_str(), e.what());
            ++failureCount();
        } catch (...) {
            std::printf("  UNKNOWN EXCEPTION in %s\n", full.c_str());
            ++failureCount();
        }
        if (failureCount() == before) {
            ++passed;
            std::printf("[ PASS ] %s\n", full.c_str());
        } else {
            ++failed;
            std::printf("[ FAIL ] %s\n", full.c_str());
        }
    }
    std::printf("\n%d passed, %d failed, %d skipped\n", passed, failed, skipped);
    return failed == 0 ? 0 : 1;
}

} // namespace zero::test

#define ZERO_TEST(suite, name)                                                                       \
    static void suite##_##name##_body();                                                             \
    static ::zero::test::Registrar suite##_##name##_reg(#suite, #name, suite##_##name##_body);       \
    static void suite##_##name##_body()

#define ZERO_CHECK(cond)                                                                             \
    do {                                                                                             \
        if (!(cond)) {                                                                               \
            std::printf("  CHECK failed: %s (%s:%d)\n", #cond, __FILE__, __LINE__);                   \
            ++::zero::test::failureCount();                                                          \
        }                                                                                            \
    } while (0)

#define ZERO_CHECK_NEAR(a, b, eps)                                                                   \
    do {                                                                                             \
        double _a = (a), _b = (b);                                                                   \
        if (std::fabs(_a - _b) > (eps)) {                                                            \
            std::printf("  CHECK_NEAR failed: %s=%.9g vs %s=%.9g (%s:%d)\n", #a, _a, #b, _b,         \
                        __FILE__, __LINE__);                                                         \
            ++::zero::test::failureCount();                                                          \
        }                                                                                            \
    } while (0)
