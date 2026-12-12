// bootstrap.h - one-command multi-generation self-hosting loop.
#pragma once
#include <string>

struct BootstrapOptions {
    std::string makefile = "Makefile.self";
    int maxGenerations = 8;   // safety cap; loop stops earlier at a fixed point
    bool verbose = false;
    bool keepAll = false;     // keep every intermediate generation
};

// Compiles mycl with itself generation after generation until the functional
// fingerprint stops changing. Promotes the final generation to mycl_boot.exe.
int runBootstrap(const BootstrapOptions& opt);
