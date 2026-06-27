#pragma once

// A tiny, dependency-free unit test framework. Each test file:
//   #include "test_framework.hpp"
//   TEST("does a thing") { REQUIRE(1 + 1 == 2); }
//   CELERITY_TEST_MAIN()
// and becomes its own executable that ctest can run.

#include <cstdio>
#include <exception>
#include <functional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace celerity::test {

struct TestFailure {
    std::string message;
};

inline std::vector<std::pair<std::string, std::function<void()>>>& registry() {
    static std::vector<std::pair<std::string, std::function<void()>>> tests;
    return tests;
}

struct AutoReg {
    AutoReg(std::string name, std::function<void()> fn) {
        registry().emplace_back(std::move(name), std::move(fn));
    }
};

template <typename T>
std::string stringify(const T& value) {
    std::ostringstream os;
    os << value;
    return os.str();
}
inline std::string stringify(const std::string& v) { return v; }
inline std::string stringify(bool v) { return v ? "true" : "false"; }

inline int run_all() {
    int failed = 0;
    auto& tests = registry();
    for (auto& [name, fn] : tests) {
        try {
            fn();
            std::printf("[ PASS ] %s\n", name.c_str());
        } catch (const TestFailure& f) {
            std::printf("[ FAIL ] %s\n         %s\n", name.c_str(), f.message.c_str());
            ++failed;
        } catch (const std::exception& e) {
            std::printf("[ FAIL ] %s\n         unexpected exception: %s\n",
                        name.c_str(), e.what());
            ++failed;
        } catch (...) {
            std::printf("[ FAIL ] %s\n         unknown exception\n", name.c_str());
            ++failed;
        }
    }
    std::printf("\n%zu test(s) run, %d failed\n", tests.size(), failed);
    return failed == 0 ? 0 : 1;
}

}  // namespace celerity::test

#define CELERITY_CONCAT2(a, b) a##b
#define CELERITY_CONCAT(a, b) CELERITY_CONCAT2(a, b)

#define TEST(test_name)                                                          \
    static void CELERITY_CONCAT(celerity_test_fn_, __LINE__)();                  \
    static ::celerity::test::AutoReg CELERITY_CONCAT(celerity_test_reg_,         \
                                                     __LINE__)(                  \
        test_name, &CELERITY_CONCAT(celerity_test_fn_, __LINE__));               \
    static void CELERITY_CONCAT(celerity_test_fn_, __LINE__)()

#define REQUIRE(cond)                                                            \
    do {                                                                         \
        if (!(cond)) {                                                           \
            throw ::celerity::test::TestFailure{                                 \
                std::string("REQUIRE failed: ") + #cond + "  @ " + __FILE__ +    \
                ":" + std::to_string(__LINE__)};                                 \
        }                                                                        \
    } while (0)

#define REQUIRE_EQ(a, b)                                                         \
    do {                                                                         \
        auto&& celerity_a = (a);                                                 \
        auto&& celerity_b = (b);                                                 \
        if (!(celerity_a == celerity_b)) {                                       \
            throw ::celerity::test::TestFailure{                                 \
                std::string("REQUIRE_EQ failed: " #a " == " #b "  @ ") +         \
                __FILE__ + ":" + std::to_string(__LINE__) + "\n           left = " + \
                ::celerity::test::stringify(celerity_a) +                        \
                "\n           right = " + ::celerity::test::stringify(celerity_b)}; \
        }                                                                        \
    } while (0)

#define CELERITY_TEST_MAIN()                                                     \
    int main() { return ::celerity::test::run_all(); }
