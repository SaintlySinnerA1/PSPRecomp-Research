#pragma once
#include <cstdio>
#include <cstdlib>

// Keep checks active in Release builds too.
inline void check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}
