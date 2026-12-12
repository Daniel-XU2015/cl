// make.h - a small nmake-style build tool embedded in mycl (-make)
#pragma once
#include <string>
#include <vector>

struct MakeOptions {
    std::string makefile = "Makefile";   // -f <file>
    std::vector<std::string> targets;     // positional goals
    bool verbose = false;
    bool dryRun = false;
    bool quiet = false;                   // suppress echoed commands
};

// Runs the build. Returns process/tool exit code.
int runMake(const MakeOptions& opt);
