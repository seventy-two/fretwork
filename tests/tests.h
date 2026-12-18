// The tests' checks, shared by the test files.
#pragma once

#include <cstdio>
#include <string>
#include <type_traits>

extern int failures, checks;

#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                  \
    } while (0)

// Shown is a value as a failed CHECK_EQ prints it: numbers, text, bools
// and enums (by number); "?" for anything else.
inline std::string Shown(const std::string& s) { return "\"" + s + "\""; }
inline std::string Shown(const char* s) { return s ? "\"" + std::string(s) + "\"" : "null"; }
inline std::string Shown(bool b) { return b ? "true" : "false"; }
template <class T>
std::string Shown(const T& v) {
    if constexpr (std::is_enum_v<T>) {
        return std::to_string(static_cast<long long>(v));
    } else if constexpr (std::is_integral_v<T>) {
        return std::to_string(v);
    } else if constexpr (std::is_floating_point_v<T>) {
        // Enough digits to tell apart any two that differ.
        char buf[40];
        std::snprintf(buf, sizeof buf, sizeof(T) > sizeof(float) ? "%.17g" : "%.9g", double(v));
        return buf;
    } else {
        return "?";
    }
}

// ShownBoth is the two sides of a failed CHECK_EQ, " (2, not 3)"; nothing
// if neither can be printed.
template <class A, class B>
std::string ShownBoth(const A& a, const B& b) {
    const std::string sa = Shown(a), sb = Shown(b);
    return sa == "?" && sb == "?" ? "" : " (" + sa + ", not " + sb + ")";
}

// CHECK_EQ fails unless a == b, and then says what each was.
#define CHECK_EQ(a, b)                                                                                             \
    do {                                                                                                           \
        checks++;                                                                                                  \
        auto va = (a);                                                                                             \
        auto vb = (b);                                                                                             \
        if (!(va == vb)) {                                                                                         \
            failures++;                                                                                            \
            std::printf("%s:%d: failed: %s == %s%s\n", __FILE__, __LINE__, #a, #b, ShownBoth(va, vb).c_str());     \
        }                                                                                                          \
    } while (0)
