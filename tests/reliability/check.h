#pragma once
#include <cstdio>

// Keep checks active in Release builds.
#define CHECK(...) do { \
    if (!(__VA_ARGS__)) { \
        std::fprintf(stderr, "%s:%d failed: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
        return 1; \
    } \
} while (false)
