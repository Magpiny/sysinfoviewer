#pragma once

#include <cmath>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace sysmon::test {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase> &Registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int &Failures() {
    static int count = 0;
    return count;
}

struct Registrar {
    Registrar(const char *name, std::function<void()> fn) {
        Registry().push_back({name, std::move(fn)});
    }
};

inline void RecordFailure(const char *file, int line, const std::string &msg) {
    ++Failures();
    std::cerr << "  [FAIL] " << file << ":" << line << " — " << msg << "\n";
}

inline int RunAll(const char *suite_name) {
    std::cout << "=== Running " << suite_name << " (" << Registry().size() << " tests) ===\n";
    int passed = 0;
    for (const auto &tc : Registry()) {
        const int before = Failures();
        try {
            tc.fn();
        } catch (const std::exception &ex) {
            RecordFailure(__FILE__, __LINE__, std::string("Uncaught exception: ") + ex.what());
        } catch (...) {
            RecordFailure(__FILE__, __LINE__, "Uncaught unknown exception");
        }
        if (Failures() == before) {
            ++passed;
            std::cout << "  [PASS] " << tc.name << "\n";
        }
    }
    std::cout << "=== " << suite_name << ": " << passed << "/" << Registry().size()
              << " passed ===\n";
    return Failures() == 0 ? 0 : 1;
}

}  // namespace sysmon::test

#define SYSMON_TEST(test_name)                                                               \
    static void test_fn_##test_name();                                                       \
    static const ::sysmon::test::Registrar reg_##test_name(#test_name, test_fn_##test_name); \
    static void test_fn_##test_name()

#define EXPECT_TRUE(cond)                                                               \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            ::sysmon::test::RecordFailure(__FILE__, __LINE__, "Expected true: " #cond); \
        }                                                                               \
    } while (false)

#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))

#define EXPECT_EQ(a, b)                                                          \
    do {                                                                         \
        const auto &_a = (a);                                                    \
        const auto &_b = (b);                                                    \
        if (!(_a == _b)) {                                                       \
            std::ostringstream _oss;                                             \
            _oss << "Expected " #a " == " #b " (got " << _a << " vs " << _b << ")"; \
            ::sysmon::test::RecordFailure(__FILE__, __LINE__, _oss.str());       \
        }                                                                        \
    } while (false)

#define EXPECT_GE(a, b)                                                          \
    do {                                                                         \
        const auto &_a = (a);                                                    \
        const auto &_b = (b);                                                    \
        if (!(_a >= _b)) {                                                       \
            std::ostringstream _oss;                                             \
            _oss << "Expected " #a " >= " #b " (got " << _a << " vs " << _b << ")"; \
            ::sysmon::test::RecordFailure(__FILE__, __LINE__, _oss.str());       \
        }                                                                        \
    } while (false)

#define EXPECT_LE(a, b)                                                          \
    do {                                                                         \
        const auto &_a = (a);                                                    \
        const auto &_b = (b);                                                    \
        if (!(_a <= _b)) {                                                       \
            std::ostringstream _oss;                                             \
            _oss << "Expected " #a " <= " #b " (got " << _a << " vs " << _b << ")"; \
            ::sysmon::test::RecordFailure(__FILE__, __LINE__, _oss.str());       \
        }                                                                        \
    } while (false)

#define EXPECT_STR_CONTAINS(haystack, needle)                                            \
    do {                                                                                 \
        const std::string _h = (haystack);                                               \
        const std::string _n = (needle);                                                 \
        if (_h.find(_n) == std::string::npos) {                                          \
            ::sysmon::test::RecordFailure(__FILE__, __LINE__,                            \
                                          "Expected '" + _h + "' to contain '" + _n + "'"); \
        }                                                                                \
    } while (false)
