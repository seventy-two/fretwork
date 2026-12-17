// The tests' checks, shared by the test files.
#pragma once

#include <cstdio>

extern int failures, checks;

#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                  \
    } while (0)

#define CHECK_EQ(a, b)                                                            \
    do {                                                                          \
        checks++;                                                                 \
        auto va = (a);                                                            \
        auto vb = (b);                                                            \
        if (!(va == vb)) {                                                        \
            failures++;                                                           \
            std::printf("%s:%d: failed: %s == %s\n", __FILE__, __LINE__, #a, #b); \
        }                                                                         \
    } while (0)
