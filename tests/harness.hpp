#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace pctest {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failures() {
    static int count = 0;
    return count;
}

inline int& checks() {
    static int count = 0;
    return count;
}

inline std::string& current_test() {
    static std::string name;
    return name;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        registry().push_back({name, std::move(fn)});
    }
};

inline void report_failure(const char* file, int line, const std::string& message) {
    ++failures();
    std::fprintf(stderr, "  FAIL %s:%d [%s]: %s\n", file, line, current_test().c_str(),
                 message.c_str());
}

template <typename T>
std::string show(const T& value) {
    std::ostringstream out;
    out << value;
    return out.str();
}

inline std::string show(const std::string& value) { return "\"" + value + "\""; }
inline std::string show(bool value) { return value ? "true" : "false"; }

}  // namespace pctest

#define TEST(name)                                                       \
    static void test_fn_##name();                                        \
    static pctest::Registrar test_reg_##name(#name, test_fn_##name);     \
    static void test_fn_##name()

#define CHECK(expr)                                                      \
    do {                                                                 \
        ++pctest::checks();                                              \
        if (!(expr)) pctest::report_failure(__FILE__, __LINE__, "CHECK(" #expr ")"); \
    } while (0)

#define CHECK_EQ(actual, expected)                                       \
    do {                                                                 \
        ++pctest::checks();                                              \
        const auto _a = (actual);                                        \
        const auto _e = (expected);                                      \
        if (!(_a == _e)) {                                               \
            pctest::report_failure(__FILE__, __LINE__,                   \
                std::string("CHECK_EQ(" #actual ", " #expected "): ") +   \
                pctest::show(_a) + " != " + pctest::show(_e));           \
        }                                                                \
    } while (0)

#define CHECK_NEAR(actual, expected, tol)                                \
    do {                                                                 \
        ++pctest::checks();                                              \
        const double _a = static_cast<double>(actual);                   \
        const double _e = static_cast<double>(expected);                 \
        if (!(std::fabs(_a - _e) <= (tol))) {                            \
            pctest::report_failure(__FILE__, __LINE__,                   \
                std::string("CHECK_NEAR(" #actual ", " #expected "): ") + \
                pctest::show(_a) + " != " + pctest::show(_e));           \
        }                                                                \
    } while (0)
