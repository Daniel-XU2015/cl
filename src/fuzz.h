// fuzz.h - built-in differential/idempotency fuzzer for -format.
#pragma once
#include <string>

struct FuzzOptions {
    uint64_t seed = 0x4D59434Cu; // "MYCL"
    unsigned runs = 2000;
    size_t maxLen = 8192;
    bool verbose = false;
    std::string saveDir;         // non-empty: write failing inputs here
};

// Returns 0 when every case terminated, was graceful, and was idempotent.
int runFuzz(const FuzzOptions& opt);
