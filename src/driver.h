// driver.h - backend detection, flag translation and command execution
#pragma once
#include <string>
#include <vector>

enum class BackendType { MSVC, GCCLike, None };

struct Backend {
    BackendType type = BackendType::None;
    std::wstring exePath;      // full path to compiler executable
    std::string versionDir;   // MSVC toolset dir (for INCLUDE/LIB)
    std::string binDir;        // dir of exePath (prepended to PATH)
};

struct JobOptions {
    // modes
    bool compileOnly = false;   // -c
    bool preprocess = false;    // -E
    bool assembleOnly = false;  // -S
    bool syntaxOnly = false;    // -fsyntax-only
    bool shared = false;        // -shared
    bool checkOnly = false;     // -check: syntax + static analysis, no output
    bool guiSubsystem = false;  // -windows: GUI subsystem, no console window
    bool driverMode = false;    // -sys: kernel-mode driver development
    bool dllMode = false;       // -dll: build a DLL
    // CRT / standard library configuration (-crt=, -stdlib=, -nostdlib, ...)
    std::string crtMode;        // "static" | "dynamic" | "static-debug" | "dynamic-debug"
    std::string stdlibName;     // "msvc" | "libc++" | "libstdc++"
    bool noStdLib = false;      // -nostdlib: do not link default CRT/STL
    std::vector<std::string> noDefaultLibs; // -nodefaultlib=<name>
    bool printCrtInfo = false;  // -print-crt: probe and print CRT/STL configuration
    // driver hardening / kernel-mode SEH / WDM headers
    bool gsKernel = false;      // -gs: /GS buffer security check (kernel variant)
    bool kernelSeh = false;     // -seh: /EHa async SEH (__try/__except kernel frames)
    bool wdmHeaders = false;    // -wdm: probe/inject wdm.h (WDK km headers)
    bool kmdfMode = false;      // -kmdf: KMDF (WdfDriverEntry.lib + wdfldr.lib)
    std::string kmdfMajor;      // KMDF_VERSION_MAJOR (default "1")
    std::string kmdfMinor;      // KMDF_VERSION_MINOR (optional)
    std::string classExtension; // -class=<name>: WDF class extension client
    bool miniCrt = false;       // -crt=mini: freestanding CRT subset
    std::string debugFormat;    // -g=pdb (/Zi) or -g=codeview (/Z7)
    std::string pdbFile;        // -pdb=<file> -> /Fd:<file>
    std::string debugKind;      // -debug=full|fastlink|no -> /DEBUG:
    bool verbose = false;       // -v
    bool dryRun = false;        // -###
    std::string diagnostics;    // -diagnostics=plain|caret|json
    // language/output
    std::string output;         // -o
    std::string langStd;        // -std=...
    std::string sourceLang;     // -x c / c++
    std::vector<std::string> inputs;
    // basic flags
    bool debugInfo = false;
    bool exceptions = true;
    bool rtti = true;
    bool openmp = false;
    bool sanitizeAddr = false;
    bool pedanticWarn = false;
    std::string optLevel;       // "-O2" translated later
    int warnLevel = -1;         // 0..4
    bool warnError = false;
    std::string arch;           // "x64" | "x86"
    std::vector<std::string> defines, undefs, includes, libPaths, libs;
    std::vector<std::string> backendFlags;  // MSVC-style /flags passthrough
    std::vector<std::string> linkerOpts;    // -Wl, /link ...
    std::vector<std::string> notes;         // driver warnings
};

// Scans the system for a backend compiler (MSVC preferred).
Backend findBackend(JobOptions& job);

// Translates JobOptions into a backend command line and runs it.
// Returns the process exit code, or 2 for driver-level errors.
int runJob(JobOptions& job);

void appendNote(JobOptions& job, const std::string& msg);
