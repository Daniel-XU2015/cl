// driver.cpp - MSVC backend discovery, clang->MSVC flag translation, execution
#include "driver.h"
#include "native.h"
#include "wdk.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

void appendNote(JobOptions& job, const std::string& msg) {
    job.notes.push_back(msg);
}

static std::wstring toWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (needed <= 0) return std::wstring();
    std::wstring w((size_t)needed, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], needed);
    return w;
}
static std::string toNarrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return std::string();
    std::string s((size_t)needed, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], needed, nullptr, nullptr);
    return s;
}
static bool fileExists(const std::string& p) {
    std::error_code ec;
    return fs::exists(fs::path(p), ec);
}

// ---------------- backend discovery ----------------

static bool findMsvc(Backend& be) {
    static const char* roots[] = {
        "C:/Program Files/Microsoft Visual Studio",
        "C:/Program Files (x86)/Microsoft Visual Studio",
    };
    static const char* editions[] = { "Community", "Professional", "Enterprise", "BuildTools" };
    std::string bestVersion;
    std::string bestDir;
    for (const char* root : roots) {
        if (!fileExists(root)) continue;
        std::error_code ec;
        for (auto vsIt : fs::directory_iterator(fs::path(root), ec)) {
            std::string vsDir = vsIt.path().u8string();
            if (!fs::is_directory(vsIt.path())) continue;
            for (const char* ed : editions) {
                std::string toolsRoot = vsDir + "/" + ed + "/VC/Tools/MSVC";
                if (!fileExists(toolsRoot)) continue;
                for (auto verIt : fs::directory_iterator(fs::path(toolsRoot), ec)) {
                    std::string verDir = verIt.path().u8string();
                    if (!fs::is_directory(verIt.path())) continue;
                    std::string leaf = verIt.path().filename().u8string();
                    if (leaf.size() < 3) continue;
                    if (bestVersion.empty() || leaf > bestVersion) {
                        std::string hostArch = "Hostx64";
                        std::string target = "x64";
                        std::string exe = verDir + "/bin/" + hostArch + "/" + target + "/cl.exe";
                        if (fileExists(exe)) {
                            bestVersion = leaf;
                            bestDir = verDir;
                        }
                    }
                }
            }
        }
    }
    if (bestDir.empty()) return false;
    be.type = BackendType::MSVC;
    be.versionDir = bestDir;
    be.binDir = bestDir + "/bin/Hostx64/x64";
    be.exePath = toWide(be.binDir + "/cl.exe");
    return true;
}

static bool findOnPath(Backend& be, const char* name, BackendType type) {
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv) return false;
    std::string path(pathEnv);
    size_t pos = 0;
    while (pos < path.size()) {
        size_t semi = path.find(';', pos);
        std::string dir = path.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
        pos = (semi == std::string::npos) ? path.size() : semi + 1;
        for (char& c : dir) if (c == '\\') c = '/';
        std::string exe = dir + "/" + name;
        if (fileExists(exe)) {
            be.type = type;
            be.binDir = dir;
            be.exePath = toWide(exe);
            return true;
        }
    }
    return false;
}

Backend findBackend(JobOptions& job) {
    Backend be;
    const char* forced = std::getenv("MYCL_CC");
    if (forced && *forced) {
        std::string p = forced;
        for (char& c : p) if (c == '\\') c = '/';
        if (fileExists(p)) {
            std::string low = p;
            for (char& c : low)
                c = (char)std::tolower((unsigned char)c);
            if (low.find("cl.exe") != std::string::npos ||
                low.find("clang-cl") != std::string::npos) {
                be.type = BackendType::MSVC;
            } else {
                be.type = BackendType::GCCLike;
            }
            be.exePath = toWide(p);
            be.binDir = fs::path(p).parent_path().u8string();
            return be;
        }
        appendNote(job, "MYCL_CC points to a missing file; using auto-detection");
    }
    if (findMsvc(be)) return be;
    if (findOnPath(be, "clang++.exe", BackendType::GCCLike)) return be;
    if (findOnPath(be, "g++.exe", BackendType::GCCLike)) return be;
    if (findOnPath(be, "cl.exe", BackendType::MSVC)) return be;
    be.type = BackendType::None;
    return be;
}

// ---------------- environment for MSVC ----------------

static void setupMsvcEnv(const Backend& be, JobOptions& job) {
    // Preserve an existing VS developer environment; fill in paths when absent.
    std::string includeDirs = std::getenv("INCLUDE") ? std::getenv("INCLUDE") : "";
    std::string libDirs = std::getenv("LIB") ? std::getenv("LIB") : "";
    if (includeDirs.empty()) includeDirs = be.versionDir + "/include";
    if (libDirs.empty()) libDirs = be.versionDir + "/lib/x64";

    std::string kitsRoot = "C:/Program Files (x86)/Windows Kits/10";
    std::string bestKit;
    std::error_code ec;
    if (fs::exists(fs::path(kitsRoot), ec)) {
        for (auto it : fs::directory_iterator(fs::path(kitsRoot + "/Include"), ec)) {
            if (!fs::is_directory(it.path())) continue;
            std::string leaf = it.path().filename().u8string();
            if (bestKit.empty() || leaf > bestKit) bestKit = leaf;
        }
    }
    if (!bestKit.empty() && !std::getenv("INCLUDE")) {
        std::string inc = kitsRoot + "/Include/" + bestKit;
        includeDirs += ";" + inc + "/ucrt;" + inc + "/um;" + inc + "/shared;" + inc + "/winrt";
        std::string lib = kitsRoot + "/Lib/" + bestKit;
        libDirs += ";" + lib + "/ucrt/x64;" + lib + "/um/x64";
    }

    // -sys / -wdm / -kmdf / -class: full WDK km + versioned WDF trees.
    if (job.driverMode || job.wdmHeaders || job.kmdfMode ||
        !job.classExtension.empty()) {
        std::string wdkErr;
        WdkEnv wdk = detectWdkEnv(wdkErr);
        if (wdk.found) {
            appendWdkEnv(wdk, includeDirs, libDirs);
            if (job.kmdfMode || !job.classExtension.empty()) {
                std::printf("mycl: WDK kit %s: %zu include dirs, %zu lib dirs\n",
                            wdk.kit.c_str(), wdk.includeDirs.size(), wdk.libDirs.size());
            }
        } else {
            appendNote(job, wdkErr);
        }
    }

    // _putenv uses ';' separators on Windows; paths here are ASCII.
    std::string incCmd = "INCLUDE=" + includeDirs;
    std::string libCmd = "LIB=" + libDirs;
    for (char& c : incCmd) if (c == '/') c = '\\';
    for (char& c : libCmd) if (c == '/') c = '\\';
    _putenv(incCmd.c_str());
    _putenv(libCmd.c_str());

    const char* oldPath = std::getenv("PATH");
    std::string pathCmd = "PATH=" + be.binDir + ";" + (oldPath ? oldPath : "");
    _putenv(pathCmd.c_str());
}

// ---------------- command construction ----------------

static std::string quoteArg(const std::string& a) {
    if (a.empty()) return "\"\"";
    if (a.find(' ') == std::string::npos && a.find('\t') == std::string::npos)
        return a;
    std::string r = "\"";
    for (char c : a) { r += c; }
    r += "\"";
    return r;
}

// Map -crt=<mode> to the corresponding MSVC runtime-library flag.
// clang-cl style defaults to the dynamic release CRT (/MD).
static const char* crtFlagFor(const std::string& mode) {
    if (mode == "static") return "/MT";
    if (mode == "dynamic") return "/MD";
    if (mode == "static-debug") return "/MTd";
    if (mode == "dynamic-debug") return "/MDd";
    return nullptr;
}

// clang -> MSVC translation
static void buildMsvcCommand(const Backend& be, const JobOptions& job,
                              std::vector<std::string>& args) {
    args.push_back(quoteArg(toNarrow(be.exePath)));
    args.push_back("/nologo");

    bool linking = !(job.compileOnly || job.preprocess || job.assembleOnly ||
                     job.syntaxOnly || job.checkOnly);

    if (!job.syntaxOnly && !job.checkOnly) {
        // SEH (__try/__except) uses the SAME asynchronous frame mechanism in
        // kernel and user mode: /EHa. Kernel-mode C++ exceptions stay off
        // unless the user explicitly opts into async SEH with -seh.
        if (job.miniCrt) args.push_back("/EHs-c-");
        else if (job.kernelSeh) args.push_back("/EHa");
        else args.push_back(job.exceptions && !job.driverMode ? "/EHsc" : "/EHs-c-");
    }
    if (!job.rtti || job.driverMode || job.miniCrt) args.push_back("/GR-");
    // /GS stack-buffer security check (kernel variant: same compiler flag).
    // The freestanding mini CRT avoids /GS so no __security_check_cookie is
    // pulled in from the runtime we are deliberately not linking.
    if (job.gsKernel) args.push_back(job.miniCrt ? "/GS-" : "/GS");
    else if (job.miniCrt) args.push_back("/GS-");
    if (job.debugInfo) {
        if (job.debugFormat == "codeview") args.push_back("/Z7");
        else args.push_back("/Zi");
    }
    if (!job.pdbFile.empty()) args.push_back(quoteArg("/Fd:" + job.pdbFile));
    // CRT selection: /kernel implies its own CRT; otherwise honour -crt=,
    // with /MD as the clang-driver-compatible default. -crt=mini emits none.
    if (!job.driverMode && !job.miniCrt) {
        const char* crtFlag = crtFlagFor(job.crtMode);
        if (!crtFlag) crtFlag = "/MD";
        args.push_back(crtFlag);
    }
    args.push_back("/utf-8");
    if (job.openmp) args.push_back("/openmp");
    if (job.sanitizeAddr) args.push_back("/fsanitize=address");
    if (job.syntaxOnly || job.checkOnly) args.push_back("/Zs");
    if (job.checkOnly) args.push_back("/analyze");      // MSVC static analysis
    if (job.driverMode) args.push_back("/kernel");      // kernel-mode compilation
    if (job.guiSubsystem) { args.push_back("/DWIN32"); args.push_back("/D_WINDOWS"); }
    if (job.dllMode) args.push_back("/D_USRDLL");
    if (job.kmdfMode) {
        args.push_back("/DKMDF_VERSION_MAJOR=" +
                      (job.kmdfMajor.empty() ? std::string("1") : job.kmdfMajor));
        if (!job.kmdfMinor.empty())
            args.push_back("/DKMDF_VERSION_MINOR=" + job.kmdfMinor);
    }
    if (!job.classExtension.empty()) {
        args.push_back("/DMYCL_CLASS_EXTENSION=" + normalizeClassExtension(job.classExtension));
    }

    if (!job.langStd.empty()) {
        // -std=c++17 -> /std:c++17 ; -std=c11 -> /std:c11
        std::string s = job.langStd;
        if (s.compare(0, 9, "c++latest") == 0 || s == "c++2b" || s == "c++23")
            args.push_back("/std:c++latest");
        else if (s.compare(0, 3, "c++") == 0) args.push_back("/std:" + s);
        else if (s.compare(0, 4, "gnu++") == 0) {
            std::string base = s.substr(3); // c++14 etc.
            args.push_back("/std:" + base);
        } else if (s.compare(0, 2, "c1") == 0) args.push_back("/std:" + s); // c11/c17
        else if (s.compare(0, 3, "gnu1") == 0) args.push_back("/std:c17");
    }
    if (job.sourceLang == "c") args.push_back("/TC");
    else if (job.sourceLang == "c++") args.push_back("/TP");

    if (!job.optLevel.empty()) {
        if (job.optLevel == "0") args.push_back("/Od");
        else if (job.optLevel == "1" || job.optLevel == "s" || job.optLevel == "z")
            args.push_back("/O1");
        else if (job.optLevel == "2" || job.optLevel == "3" || job.optLevel == "fast" ||
                 job.optLevel == "g")
            args.push_back("/O2");
        else args.push_back("/O2");
    }
    if (job.warnLevel >= 0) args.push_back("/W" + std::to_string(job.warnLevel));
    if (job.warnError) args.push_back("/WX");
    if (job.shared || job.dllMode) args.push_back("/LD"); // -shared / -dll both build DLLs

    if (job.preprocess) args.push_back("/P");
    if (job.assembleOnly) { args.push_back("/FA"); args.push_back("/c"); }
    if (job.compileOnly) args.push_back("/c");

    for (const auto& inc : job.includes) {
        args.push_back(quoteArg("/I" + inc));
    }
    for (const auto& d : job.defines) args.push_back("/D" + d);
    for (const auto& u : job.undefs) args.push_back("/U" + u);

    for (const auto& f : job.backendFlags) args.push_back(f);

    for (const auto& in : job.inputs) args.push_back(quoteArg(in));
    for (const auto& l : job.libs) args.push_back(quoteArg(l + ".lib"));

    // output placement
    if (!job.output.empty()) {
        std::string o = job.output;
        if (job.preprocess) args.push_back(quoteArg("/Fi:" + o));
        else if (job.assembleOnly) args.push_back(quoteArg("/Fa" + o)); // /Fa has no colon form
        else if (job.syntaxOnly || job.checkOnly) { /* no output */ }
        else if (job.compileOnly || o.size() > 4 &&
                 (o.compare(o.size() - 4, 4, ".obj") == 0 ||
                  o.compare(o.size() - 4, 4, ".lib") == 0))
            args.push_back(quoteArg("/Fo:" + o));
        else if (linking) args.push_back(quoteArg("/Fe:" + o));
    }

    if (linking) {
        std::vector<std::string> linkArgs;
        for (const auto& p : job.libPaths) linkArgs.push_back(quoteArg("/LIBPATH:" + p));
        if (job.guiSubsystem) linkArgs.push_back("/SUBSYSTEM:WINDOWS");
        if (job.driverMode) {
            linkArgs.push_back("/SUBSYSTEM:NATIVE");
            linkArgs.push_back("/DRIVER");
            // KMDF's stub library supplies FxDriverEntry and performs the
            // runtime version bind; plain WDM enters at DriverEntry.
            linkArgs.push_back(job.kmdfMode ? "/ENTRY:FxDriverEntry"
                                            : "/ENTRY:DriverEntry");
            linkArgs.push_back("/INCREMENTAL:NO");
            if (job.kmdfMode) {
                linkArgs.push_back("WdfDriverEntry.lib");
                linkArgs.push_back("wdfldr.lib");
            }
            if (!job.classExtension.empty()) {
                std::string wdkErr;
                WdkEnv wdk = detectWdkEnv(wdkErr);
                std::string clib = wdkFindClassLib(wdk, job.classExtension);
                if (!clib.empty()) linkArgs.push_back(clib);
                else std::fprintf(stderr,
                                  "mycl: warning: class extension lib for '%s' not found; "
                                  "add it with -l manually\n",
                                  job.classExtension.c_str());
            }
        }
        // -crt=mini: freestanding entry plus the only import we allow.
        if (job.miniCrt) {
            linkArgs.push_back("/ENTRY:mini_crt_start");
            linkArgs.push_back("kernel32.lib");
        }
        // Debug directory selection for the linker.
        if (job.debugInfo) {
            if (job.debugKind == "no") linkArgs.push_back("/DEBUG:NONE");
            else if (job.debugKind == "fastlink") linkArgs.push_back("/DEBUG:FASTLINK");
            else linkArgs.push_back("/DEBUG:FULL");
        }
        // -nostdlib / -nodefaultlib=<name>: control CRT/STL default libraries
        if (job.noStdLib) linkArgs.push_back("/NODEFAULTLIB");
        for (const auto& nd : job.noDefaultLibs) {
            linkArgs.push_back("/NODEFAULTLIB:" + nd);
        }
        // -Wl,... and /link options are forwarded to the linker
        for (const auto& lo : job.linkerOpts) linkArgs.push_back(lo);
        if (!linkArgs.empty()) {
            args.push_back("/link");
            for (const auto& a : linkArgs) args.push_back(a);
        }
    }
}

// clang -> gcc-like translation (used only when backend is clang++/g++)
static void buildGccCommand(const Backend& be, const JobOptions& job,
                             std::vector<std::string>& args) {
    args.push_back(quoteArg(toNarrow(be.exePath)));
    if (job.compileOnly) args.push_back("-c");
    if (job.preprocess) args.push_back("-E");
    if (job.assembleOnly) args.push_back("-S");
    if (job.syntaxOnly || job.checkOnly) args.push_back("-fsyntax-only");
    if (job.checkOnly && be.type != BackendType::None) args.push_back("-fanalyzer");
    if (job.shared || job.dllMode) args.push_back("-shared");
    if (job.guiSubsystem) args.push_back("-mwindows");
    if (job.driverMode) args.push_back("-Wl,-subsystem,native");
    if (job.kmdfMode) {
        args.push_back("-DKMDF_VERSION_MAJOR=" +
                      (job.kmdfMajor.empty() ? std::string("1") : job.kmdfMajor));
        if (!job.kmdfMinor.empty())
            args.push_back("-DKMDF_VERSION_MINOR=" + job.kmdfMinor);
    }
    if (!job.classExtension.empty())
        args.push_back("-DMYCL_CLASS_EXTENSION=" + normalizeClassExtension(job.classExtension));
    if (job.kernelSeh) args.push_back("-fexceptions");
    if (job.gsKernel) args.push_back("-fstack-protector-strong");
    if (job.debugInfo) args.push_back("-g");
    // CRT mode: static variants link the runtime into the binary
    if (job.crtMode == "static" || job.crtMode == "static-debug")
        args.push_back("-static-libgcc");
    if (job.crtMode == "static" || job.crtMode == "static-debug")
        args.push_back("-static-libstdc++");
    if (job.noStdLib) args.push_back("-nostdlib");
    if (!job.stdlibName.empty()) args.push_back("-stdlib=" + job.stdlibName);
    if (!job.langStd.empty()) args.push_back("-std=" + job.langStd);
    if (!job.optLevel.empty()) args.push_back("-O" + job.optLevel);
    if (job.warnLevel == 0) args.push_back("-w");
    if (job.warnLevel >= 3) args.push_back("-Wall");
    if (job.warnLevel >= 4) args.push_back("-Wextra");
    if (job.warnError) args.push_back("-Werror");
    for (const auto& i : job.includes) args.push_back(quoteArg("-I" + i));
    for (const auto& d : job.defines) args.push_back("-D" + d);
    for (const auto& u : job.undefs) args.push_back("-U" + u);
    for (const auto& f : job.backendFlags) args.push_back(f);
    for (const auto& in : job.inputs) args.push_back(quoteArg(in));
    for (const auto& l : job.libs) args.push_back(quoteArg("-l" + l));
    for (const auto& p : job.libPaths) args.push_back(quoteArg("-L" + p));
    if (!job.output.empty()) { args.push_back("-o"); args.push_back(quoteArg(job.output)); }
    if (!job.exceptions) args.push_back("-fno-exceptions");
    if (!job.rtti) args.push_back("-fno-rtti");
    if (job.openmp) args.push_back("-fopenmp");
    for (const auto& lo : job.linkerOpts) args.push_back("-Wl," + lo);
}

static int runCommand(const std::string& cmdlineUtf8) {
    std::wstring w = toWide(cmdlineUtf8);
    // Direct CreateProcess: avoids cmd.exe's quote-handling quirks entirely
    STARTUPINFOW si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof si;
    std::vector<wchar_t> buf(w.begin(), w.end());
    buf.push_back(L'\0');
    BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, 0,
                              nullptr, nullptr, &si, &pi);
    if (!ok) {
        std::fprintf(stderr, "mycl: error: failed to start backend (CreateProcess %lu)\n",
                      (unsigned long)GetLastError());
        return 2;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

static bool readFileBinary(const std::string& path, std::string& data) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
    std::fclose(f);
    return true;
}

// -print-crt: probe and display the CRT / C++ standard library configuration
static void printCrtInfo(const JobOptions& job) {
    std::printf("mycl CRT / standard library configuration\n");
    std::printf("  Selected CRT mode : %s\n",
        job.crtMode.empty() ? "dynamic (default)" : job.crtMode.c_str());
    std::printf("  MSVC flag         : %s\n",
        job.crtMode.empty() ? "/MD" : crtFlagFor(job.crtMode));
    std::printf("  Standard library  : %s\n",
        job.stdlibName.empty() ? "MSVC STL (default)" : job.stdlibName.c_str());
    std::printf("  Link default libs : %s\n", job.noStdLib ? "NO (/nostdlib)" : "YES");

    Backend be = findBackend(const_cast<JobOptions&>(job));
    if (!be.versionDir.empty()) {
        std::printf("  MSVC toolset      : %s\n", be.versionDir.c_str());
        std::string crtHeaders = be.versionDir + "/include";
        std::string crtLibs = be.versionDir + "/lib/x64";
        std::error_code ec;
        bool h = fs::exists(fs::path(crtHeaders), ec);
        bool l = fs::exists(fs::path(crtLibs), ec);
        std::printf("  CRT + STL headers : %s  [%s]\n", crtHeaders.c_str(), h ? "present" : "MISSING");
        std::printf("  CRT import libs   : %s  [%s]\n", crtLibs.c_str(), l ? "present" : "MISSING");
        // Show which CRT libraries are available for the selected mode
        const char* libs[] = { "libcmt.lib", "msvcrt.lib", "libcpmt.lib", "msvcprt.lib" };
        for (const char* ln : libs) {
            std::string p = crtLibs + "/" + ln;
            if (fs::exists(fs::path(p), ec)) std::printf("    - %s\n", ln);
        }
    }
    // UCRT from Windows SDK
    std::string kitRoot = "C:/Program Files (x86)/Windows Kits/10";
    std::string bestKit;
    std::error_code ec;
    if (fs::exists(fs::path(kitRoot), ec)) {
        for (auto it : fs::directory_iterator(fs::path(kitRoot + "/Include"), ec)) {
            if (!fs::is_directory(it.path())) continue;
            std::string leaf = it.path().filename().u8string();
            if (bestKit.empty() || leaf > bestKit) bestKit = leaf;
        }
    }
    if (!bestKit.empty()) {
        std::printf("  UCRT version      : %s\n", bestKit.c_str());
        std::printf("  UCRT headers      : %s/Include/%s/ucrt\n", kitRoot.c_str(), bestKit.c_str());
        std::printf("  UCRT import lib   : %s/Lib/%s/ucrt/x64/ucrt.lib\n",
                    kitRoot.c_str(), bestKit.c_str());
    }
}

// Legacy backend helpers are intentionally retained for future linker work.
// Reference them so /W4 /WX does not treat them as unreachable dead code.
static void keepLegacyBackendReferenced() {
    (void)&setupMsvcEnv;
    (void)&buildMsvcCommand;
    (void)&buildGccCommand;
    (void)&runCommand;
    (void)&readFileBinary;
}

int runJob(JobOptions& job) {
    keepLegacyBackendReferenced();
    if (job.printCrtInfo) { printCrtInfo(job); return 0; }
    // mycl is now pure by default: no backend discovery and no cl.exe /
    // gcc / clang invocation. The original command-line options drive this path.
    return runNativeBuild(job);
}
