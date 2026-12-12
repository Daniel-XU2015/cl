// wdk.h - Windows Driver Kit environment discovery and manifest checks.
#pragma once
#include <string>
#include <vector>

struct WdkEnv {
    std::string root;                 // Windows Kits 10 root
    std::string kit;                  // selected build number, e.g. 10.0.26100.0
    std::vector<std::string> includeDirs;
    std::vector<std::string> libDirs;
    bool found = false;               // km/wdm.h was found
    std::string error;
};

// Discover WDK include/lib directories. Honours WDK_ROOT.
WdkEnv detectWdkEnv(std::string& err);

// Append discovered directories to existing semicolon-separated lists.
void appendWdkEnv(const WdkEnv& env, std::string& includeDirs, std::string& libDirs);

// Human-readable name of a class extension (normalized lowercase).
std::string normalizeClassExtension(const std::string& name);

// Returns the first class-extension .lib name present in `env.libDirs`, or "".
std::string wdkFindClassLib(const WdkEnv& env, const std::string& classExt);

// Manifest check used by -wdm-check. Returns 0 when every required item exists.
// `kmdf` enables the WDF core manifest; `classExt` adds class-extension items.
int runWdkCheck(bool kmdf, const std::string& classExt);
