// A deliberately small test harness: no dependency, no build system magic, one
// file per area under test.
#ifndef HIDPP_TEST_FRAMEWORK_HPP
#define HIDPP_TEST_FRAMEWORK_HPP

#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace hidpp_test {

struct failure : std::exception {
    std::string message;
    explicit failure(std::string text) : message(std::move(text)) {}
    [[nodiscard]] const char* what() const noexcept override { return message.c_str(); }
};

// Thrown by tests that need hardware or a permission the machine does not
// have; counted as skipped instead of failed.
struct skip_test : std::exception {
    std::string message;
    explicit skip_test(std::string text) : message(std::move(text)) {}
    [[nodiscard]] const char* what() const noexcept override { return message.c_str(); }
};

struct test_case {
    std::string name;
    void (*run)();
};

inline std::vector<test_case>& registry() {
    static std::vector<test_case> cases;
    return cases;
}

struct registrar {
    registrar(const char* name, void (*run)()) { registry().push_back({name, run}); }
};

inline std::string format(const char* file, int line, const std::string& text) {
    std::ostringstream out;
    out << file << ":" << line << ": " << text;
    return out.str();
}

inline int run_all() {
    int failed = 0;
    int skipped = 0;
    for (const test_case& entry : registry()) {
        try {
            entry.run();
            std::cout << "[ ok ] " << entry.name << "\n";
        } catch (const skip_test& skip) {
            ++skipped;
            std::cout << "[skip] " << entry.name << ": " << skip.message << "\n";
        } catch (const failure& error) {
            ++failed;
            std::cout << "[fail] " << entry.name << "\n       " << error.message << "\n";
        } catch (const std::exception& error) {
            ++failed;
            std::cout << "[fail] " << entry.name << "\n       unexpected exception: " << error.what()
                      << "\n";
        }
    }
    std::cout << "\n" << registry().size() - failed - skipped << " passed, " << failed
              << " failed, " << skipped << " skipped\n";
    return failed == 0 ? 0 : 1;
}

// Converts anything streamable to text, including std::byte vectors.
template <typename T> std::string show(const T& value) {
    std::ostringstream out;
    out << value;
    return out.str();
}

} // namespace hidpp_test

#define HIDPP_TEST_CASE(name)                                                                        \
    static void name();                                                                              \
    static const ::hidpp_test::registrar name##_registrar{#name, &name};                              \
    static void name()

#define HIDPP_CHECK(condition)                                                                       \
    do {                                                                                             \
        if (!(condition)) {                                                                          \
            throw ::hidpp_test::failure(                                                             \
                ::hidpp_test::format(__FILE__, __LINE__, "expected: " #condition));                   \
        }                                                                                            \
    } while (false)

#define HIDPP_CHECK_EQ(actual, expected)                                                              \
    do {                                                                                             \
        const auto& actual_value = (actual);                                                         \
        const auto& expected_value = (expected);                                                     \
        if (!(actual_value == expected_value)) {                                                     \
            throw ::hidpp_test::failure(::hidpp_test::format(                                         \
                __FILE__, __LINE__,                                                                   \
                std::string(#actual " == " #expected ", got ") + ::hidpp_test::show(actual_value) +   \
                    " vs " + ::hidpp_test::show(expected_value)));                                    \
        }                                                                                            \
    } while (false)

#define HIDPP_SKIP(reason) throw ::hidpp_test::skip_test(reason)

// Checks that an expression throws a std::system_error with the given
// hidpp::errc value.
#define HIDPP_CHECK_THROWS_CODE(expression, expected_code)                                           \
    do {                                                                                             \
        bool threw = false;                                                                          \
        try {                                                                                        \
            (void)(expression);                                                                      \
        } catch (const std::system_error& error) {                                                   \
            threw = true;                                                                            \
            if (error.code() != ::hidpp::make_error_code(expected_code)) {                            \
                throw ::hidpp_test::failure(::hidpp_test::format(                                     \
                    __FILE__, __LINE__, std::string("unexpected error code: ") + error.what()));      \
            }                                                                                        \
        }                                                                                            \
        if (!threw) {                                                                                \
            throw ::hidpp_test::failure(::hidpp_test::format(                                         \
                __FILE__, __LINE__, "expected an exception but nothing was thrown"));                 \
        }                                                                                            \
    } while (false)

#endif // HIDPP_TEST_FRAMEWORK_HPP
