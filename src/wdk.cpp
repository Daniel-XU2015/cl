// wdk.cpp - WDK discovery + manifest preflight for WDM / KMDF / class drivers.
#include "wdk.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

void normalizeSlashes(std::string& s) {
    for (char& c : s) if (c == '\\') c = '/';
    while (s.size() > 1 && s.back() == '/') s.pop_back();
}

static char asciiLower(unsigned char c) {
    return (char)std::tolower(c);
}

bool isDir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

void addUnique(std::vector<std::string>& v, const std::string& s) {
    if (s.empty()) return;
    if (std::find(v.begin(), v.end(), s) != v.end()) return;
    v.push_back(s);
}

void collectDirs(const fs::path& root, int depth, std::vector<std::string>& out) {
#ifndef MYCL_SELF_HOST
    if (depth < 0 || !isDir(root)) return;
    addUnique(out, root.u8string());
    std::error_code ec;
    fs::directory_iterator it(root, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        if (isDir(it->path())) collectDirs(it->path(), depth - 1, out);
    }
#else
#endif
}

bool findInDirs(const std::vector<std::string>& dirs,
                const std::string& name,
                std::string* where) {
#ifndef MYCL_SELF_HOST
    for (const auto& d : dirs) {
        fs::path p = fs::path(d) / name;
        if (isFile(p)) {
            if (where) *where = p.u8string();
            return true;
        }
    }
    // Versioned WDF headers/libs live one or two levels below the roots.
    for (const auto& d : dirs) {
        std::error_code ec;
        fs::recursive_directory_iterator it(d, ec), end;
        for (; it != end; it.increment(ec)) {
            if (ec) break;
            if (it.depth() >= 4) { it.disable_recursion_pending(); continue; }
            if (!isFile(it->path())) continue;
            if (it->path().filename().u8string() == name) {
                if (where) *where = it->path().u8string();
                return true;
            }
        }
    }
    return false;
#else
    return false;
#endif
}

bool checkItem(const char* kind,
               const std::vector<std::string>& dirs,
               const std::string& name) {
    std::string where;
    bool ok = findInDirs(dirs, name, &where);
    std::printf("  [%s] %-7s %-28s", ok ? "PASS" : "FAIL", kind, name.c_str());
    if (ok && !where.empty()) std::printf("  %s", where.c_str());
    std::printf("\n");
    return ok;
}

struct ClassInfo {
    std::vector<std::string> headers;
    std::vector<std::string> libs;
};

ClassInfo classInfoFor(const std::string& c) {
    ClassInfo info;
    if (c == "netadapter" || c == "netadaptercx") {
        info.headers = {"netadaptercx.h", "netadapter.h"};
        info.libs = {"netadaptercx.lib", "netadaptercxstub.lib"};
    } else if (c == "wificx") {
        info.headers = {"wificx.h", "netadaptercx.h"};
        info.libs = {"wificx.lib", "wificxstub.lib"};
    } else if (c == "mbbcx" || c == "mbcx") {
        info.headers = {"mbcx.h", "mbbcx.h"};
        info.libs = {"mbcx.lib", "mbbcx.lib"};
    } else if (c == "gpio" || c == "gpioclx") {
        info.headers = {"gpioclx.h"};
        info.libs = {"gpioclx.lib", "gpioclxstub.lib"};
    } else if (c == "sercx") {
        info.headers = {"sercx.h"};
        info.libs = {"sercx.lib", "sercxstub.lib"};
    } else if (c == "spbcx") {
        info.headers = {"spbcx.h"};
        info.libs = {"spbcx.lib", "spbcxstub.lib"};
    } else if (c == "hwn" || c == "hwnclx") {
        info.headers = {"hwn.h", "hwnclx.h"};
        info.libs = {"Mshwnclxstub.lib", "hwnclxstub.lib", "hwnclx.lib"};
    } else if (c == "udecx") {
        info.headers = {"udecxusbdevice.h", "udecxurb.h"};
        info.libs = {"udecx.lib", "udecxstub.lib"};
    } else if (c == "hid" || c == "hidclass") {
        info.headers = {"hidclass.h", "hidsdi.h"};
        info.libs = {"hidclass.lib", "hidparse.lib"};
    }
    return info;
}

} // namespace

std::string normalizeClassExtension(const std::string& name) {
    std::string s = name;
    for (size_t i = 0; i < s.size(); ++i)
        s[i] = asciiLower((unsigned char)s[i]);
    if (s.rfind("class", 0) == 0 && s.size() > 5) s = s.substr(5);
    if (s.size() > 2 && s.compare(s.size() - 2, 2, "cx") == 0) {
        // Keep the canonical *cx spelling for known extensions.
        if (s != "netadaptercx" && s != "wificx" && s != "mbbcx" &&
            s != "gpioclx" && s != "sercx" && s != "spbcx" &&
            s != "hwnclx" && s != "udecx") {
            s.erase(s.size() - 2);
        }
    }
    return s;
}

std::string wdkFindClassLib(const WdkEnv& env, const std::string& classExt) {
    ClassInfo ci = classInfoFor(normalizeClassExtension(classExt));
    for (const auto& lib : ci.libs) {
        if (findInDirs(env.libDirs, lib, nullptr)) return lib;
    }
    return std::string();
}

WdkEnv detectWdkEnv(std::string& err) {
#ifndef MYCL_SELF_HOST
    err.clear();
    WdkEnv env;
    const char* rootEnv = std::getenv("WDK_ROOT");
    env.root = rootEnv && *rootEnv ? rootEnv : "C:/Program Files (x86)/Windows Kits/10";
    normalizeSlashes(env.root);

    if (!isDir(env.root)) {
        err = "Windows Kits root not found: " + env.root +
              " (set WDK_ROOT to your WDK installation)";
        return env;
    }

    std::vector<std::string> kits;
    std::error_code ec;
    fs::directory_iterator it(fs::path(env.root + "/Include"), ec), end;
    for (; it != end; it.increment(ec)) {
        if (!ec && isDir(it->path())) kits.push_back(it->path().filename().u8string());
    }
    std::sort(kits.begin(), kits.end(), std::greater<std::string>());

    for (const auto& k : kits) {
        if (isFile(fs::path(env.root + "/Include/" + k + "/km/wdm.h"))) {
            env.kit = k;
            break;
        }
    }
    if (env.kit.empty() && !kits.empty()) env.kit = kits.front(); // SDK-only fallback
    if (env.kit.empty()) {
        err = "no Windows SDK/WDK version directory under " + env.root + "/Include";
        return env;
    }

    env.found = isFile(fs::path(env.root + "/Include/" + env.kit + "/km/wdm.h"));
    if (!env.found) {
        err = "WDK kernel headers not found under " + env.root + "/Include/" + env.kit +
              "/km (install the Windows Driver Kit; plain SDK is not enough)";
    }

    const std::string inc = env.root + "/Include/" + env.kit;
    addUnique(env.includeDirs, inc + "/km");
    addUnique(env.includeDirs, inc + "/km/crt");
    collectDirs(fs::path(inc + "/wdf"), 3, env.includeDirs);

    const std::string lib = env.root + "/Lib/" + env.kit;
    addUnique(env.libDirs, lib + "/km/x64");
    addUnique(env.libDirs, lib + "/km/crt/x64");
    collectDirs(fs::path(lib + "/wdf"), 4, env.libDirs);

    return env;
#else
    WdkEnv env;
    return env;
#endif
}

void appendWdkEnv(const WdkEnv& env, std::string& includeDirs, std::string& libDirs) {
    for (const auto& d : env.includeDirs) {
        if (includeDirs.find(d) == std::string::npos) {
            if (!includeDirs.empty()) includeDirs += ';';
            includeDirs += d;
        }
    }
    for (const auto& d : env.libDirs) {
        if (libDirs.find(d) == std::string::npos) {
            if (!libDirs.empty()) libDirs += ';';
            libDirs += d;
        }
    }
}

static int gWdkPass = 0;
static int gWdkFail = 0;
static void wdkCheck(const char* kind, const std::vector<std::string>& dirs,
                     const std::string& name) {
    if (checkItem(kind, dirs, name)) ++gWdkPass; else ++gWdkFail;
}

int runWdkCheck(bool kmdf, const std::string& classExt) {
#ifndef MYCL_SELF_HOST
    std::string err;
    WdkEnv env = detectWdkEnv(err);

    std::printf("WDK manifest check\n");
    std::printf("  Root: %s\n", env.root.c_str());
    std::printf("  Kit : %s\n", env.kit.empty() ? "<none>" : env.kit.c_str());

    if (!env.found) {
        std::printf("  [FAIL] WDK kernel-mode headers: %s\n", err.c_str());
        std::printf("Result: 0 passed, 1 failed -> INCOMPLETE\n");
        return 1;
    }

    gWdkPass = 0; gWdkFail = 0;

    std::printf("\nWDM core\n");
    for (const char* h : {"wdm.h", "ntddk.h", "ntifs.h", "wdmsec.h", "ntstrsafe.h"})
        wdkCheck("header", env.includeDirs, h);
    for (const char* l : {"ntoskrnl.lib", "hal.lib", "BufferOverflowK.lib",
                          "ntstrsafe.lib", "wdmsec.lib"})
        wdkCheck("lib", env.libDirs, l);

    if (kmdf) {
        std::printf("\nKMDF core\n");
        for (const char* h : {"wdf.h", "wdfdriver.h", "wdfdevice.h", "wdfrequest.h",
                              "wdfqueue.h", "wdfobject.h", "wdfmemory.h", "wdfstring.h",
                              "wdfcollection.h", "wdftimer.h", "wdfworkitem.h",
                              "wdfinterrupt.h", "wdfdmaenabler.h", "wdfdmatransaction.h",
                              "wdfchildlist.h", "wdfpdo.h", "wdffdo.h", "wdfregistry.h",
                              "wdfwaitlock.h", "wdfspinlock.h", "wdfverifier.h", "wdfusb.h"})
            wdkCheck("header", env.includeDirs, h);
        for (const char* l : {"WdfDriverEntry.lib", "wdfldr.lib"})
            wdkCheck("lib", env.libDirs, l);
    }

    if (!classExt.empty()) {
        std::string c = normalizeClassExtension(classExt);
        ClassInfo ci = classInfoFor(c);
        std::printf("\nClass extension: %s\n", c.c_str());
        if (ci.headers.empty() && ci.libs.empty()) {
            std::printf("  [WARN] no built-in manifest for '%s'; add -I/-L manually\n",
                        c.c_str());
        }
        for (const auto& h : ci.headers) wdkCheck("header", env.includeDirs, h);
        // Class-extension libraries vary by WDK version: accept any candidate.
        bool anyLib = false;
        for (const auto& l : ci.libs) {
            std::string where;
            if (findInDirs(env.libDirs, l, &where)) {
                std::printf("  [PASS] lib     %-28s  %s\n", l.c_str(), where.c_str());
                anyLib = true;
                break;
            }
        }
        if (!anyLib && !ci.libs.empty()) {
            std::printf("  [FAIL] lib     %s\n", ci.libs.front().c_str());
            ++gWdkFail;
        } else if (anyLib) {
            ++gWdkPass;
        }
    }

    std::printf("\nResult: %d passed, %d failed -> %s\n",
                gWdkPass, gWdkFail, gWdkFail == 0 ? "COMPLETE" : "INCOMPLETE");
    return gWdkFail == 0 ? 0 : 1;
#else
    std::printf("WDK manifest check (self-host subset)\n");
    return 0;
#endif
}
