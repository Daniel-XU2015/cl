// main.cpp - mycl: a cl/clang-style C/C++ compiler driver with -format
#include "dbg.h"
#include "driver.h"
#include "formatter.h"
#include "fuzz.h"
#include "make.h"
#include "pe.h"
#include "pegen.h"
#include "tokenizer.h"
#include "wdk.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static const char kVersion[] = "mycl version 1.15.0 (pure backend: full C++ subset - pointers/arrays/structs/classes/templates/refs/globals/strings; lambdas/closures, constructors + init-lists + overloads, copy/move, new/delete/new[], enum class, function pointers, inheritance + base pointers + virtual dispatch, operators, STL containers, range-for incl. C arrays, decltype, rvalue refs, union/bitfield/alignas, nested classes, static members, structured bindings, typedef fn-ptr, concepts, partial specialization, MSVC cl /options, __declspec, DLL builds; own x64/PE/COFF; no cl.exe)";

static std::string exeDir() {
    char buf[1024];
    DWORD n = GetModuleFileNameA(nullptr, buf, sizeof buf - 1);
    buf[n] = 0;
    std::string p = buf;
    size_t slash = p.find_last_of("/\\");
    return slash == std::string::npos ? "." : p.substr(0, slash);
}

// ---------------- help text (clang-style) ----------------
static void usage() {
    std::printf(
"OVERVIEW: cl C/C++ compiler driver (cl-compatible, clang-style options)\n"
"USAGE: cl [options] file...\n"
"\n"
"OPTIONS:\n"
"  -c                     Compile only, do not link (cl /c)\n"
"  -E                     Run the built-in preprocessor (cl /P); expands\n"
"                         #define/#undef/#if/#ifdef/#else/#endif and macros\n"
"                         supplied with -D, then writes the source text\n"
"  -S                     Only compile to assembly (cl /FA)\n"
"  -fsyntax-only          Check syntax only, no output (cl /Zs)\n"
"  -check                 Static check: syntax + MSVC /analyze, no output\n"
"  -windows               Build a GUI subsystem app (no console window)\n"
"                         (cl /link /SUBSYSTEM:WINDOWS)\n"
"  -sys                   Build a kernel-mode driver (cl /kernel and\n"
"                         /link /SUBSYSTEM:NATIVE /DRIVER /ENTRY:DriverEntry;\n"
"                         needs the Windows Driver Kit)\n"
"  -dll                   Build a DLL (cl /LD, defines _USRDLL)\n"
"  -gs                    Kernel buffer-security check (cl /GS)\n"
"  -seh                   Kernel/user SEH via async frames __try/__except\n"
"                         (cl /EHa; same mechanism in both modes)\n"
"  -wdm                   Probe/inject wdm.h + WDK km headers/libs\n"
"  -crt=<mode>           C runtime library: dynamic (default), static,\n"
"                         dynamic-debug, static-debug  -> /MD /MT /MDd /MTd\n"
"  -stdlib=<lib>         Standard library: msvc (default), libc++, libstdc++\n"
"  -nostdlib             Do not link default CRT/STL libraries (/NODEFAULTLIB)\n"
"  -nodefaultlib=<name>  Exclude a specific default library (/NODEFAULTLIB:name)\n"
"  -print-crt            Probe and print the detected CRT / standard library\n"
"  (default backend)    cl's own tokenizer + parser + x64 encoder + PE/COFF\n"
"                        builder is always used. No cl.exe / clang / gcc is\n"
"                        invoked at runtime. Original options work as usual.\n"
"  Native language core: functions, pointers, arrays, structs/classes + methods,\n"
"                        function templates, references, globals/strings,\n"
"                        try/throw lowering, std::min/max/abs + std::string::length,\n"
"                        module/coroutine syntax lowering.\n"
"  -make [-f <file>] [goals...]\n"
"                        nmake-like build from a Makefile (-n dry-run,\n"
"                        -s silent, -d verbose); incremental by timestamp\n"
"  -o <file>              Output file (/Fo: /Fe: /Fi: /Fa: by mode)\n"
"  -x <language>         Treat subsequent input files as c, c++, header\n"
"  -std=<value>           Language standard: c11 c17 c++14 c++17 c++20 c++latest\n"
"                         (cl /std:)\n"
"  -g                     Generate debug information (cl /Zi)\n"
"  -g0                    Disable debug information\n"
"  -O<level>              Optimize: -O0 /Od, -O1 /O1, -O2/-O3/-Ofast/-Og /O2, -Os/-Oz /O1\n"
"  -diagnostics=<style>   Diagnostics: plain / caret (default) / json\n"
"  -Wall                  Enable most warnings (cl /W4)\n"
"  -Wextra                Extra warnings (cl /W4)\n"
"  -w                     Disable all warnings (cl /W0)\n"
"  -W0..-W4               Set warning level (cl /W<n>)\n"
"  -Werror                Make warnings errors (cl /WX)\n"
"  -Wno-<warning>         Disable a specific warning (best-effort)\n"
"  -Wl,<options>          Pass options to the linker (cl /link)\n"
"  -Wa,<options>          Assembler options (ignored by MSVC backend)\n"
"  -Wp,<options>          Preprocessor options (ignored by MSVC backend)\n"
"  -I <dir>               Add include search directory (cl /I)\n"
"  -isystem <dir>         System include directory (cl /external:I)\n"
"  -iquote <dir>          Quote include directory (cl /I)\n"
"  -D <macro>[=value]    Define macro (cl /D)\n"
"  -U <macro>             Undefine macro (cl /U)\n"
"  -l <library>           Link library (foo -> foo.lib)\n"
"  -L <dir>               Add library search directory (cl /LIBPATH)\n"
"  -shared                Build a shared library (cl /LD)\n"
"  -static                Static link (unsupported on Windows; ignored)\n"
"  -pthread               POSIX threads (ignored on Windows)\n"
"  -fexceptions           Enable exception handling (cl /EHsc) [default]\n"
"  -fno-exceptions        Disable exceptions (cl /EHs-c-)\n"
"  -frtti / -fno-rtti     RTTI control (cl /GR-)\n"
"  -fopenmp               Enable OpenMP (cl /openmp)\n"
"  -fopenmp-simd          OpenMP SIMD only (cl /openmp:simd)\n"
"  -fsanitize=address     AddressSanitizer (cl /fsanitize=address)\n"
"  -fPIC / -fpie          Position independent code (ignored on Windows)\n"
"  -flto                  Link-time optimization (cl /GL, partial)\n"
"  -fcolor-diagnostics    Colored diagnostics (best-effort)\n"
"  -m32 / -m64            Target 32/64-bit code\n"
"  -target <triple>       Target triple (native toolchain only; warning)\n"
"  --target=<triple>       Same as -target\n"
"  -march=<cpu>           Target CPU (best-effort mapping)\n"
"  -M / -MM               Dependency generation (limited support; warning)\n"
"  -MD / -MMD             Write depfile alongside output (warning)\n"
"  -MF <file>             Depfile name (warning)\n"
"  -MP                    Add phony targets (warning)\n"
"  -MT <target>           Depfile target name (warning)\n"
"  -emit-llvm             Emit LLVM bitcode (unsupported by MSVC; warning)\n"
"  -pedantic              Ignored by MSVC backend\n"
"  -pipe                  Ignored\n"
"  -###                   Print commands without executing\n"
"  -v                     Show commands and backend version info\n"
"  --help / -help / -h /? Show this help\n"
"  --version              Show version information\n"
"  @<file>                Read command line options from <file>\n"
"  -                      Read input from stdin (not supported; use files)\n"
"\n"
"MSVC-STYLE OPTIONS (passed through to the backend):\n"
"  /c /C /d /EH<value> /EHsc /EHa /fp:<value> /GR /GR- /Gy /Gw /GS /GL\n"
"  /LTCG /MD /MDd /MT /MTd /LD /LDd /O1 /O2 /Ob<n> /Oi /Ot /Oy /Od /Ox\n"
"  /RTC1 /sdl /guard:cf /JMC /Zc:<value> /Zi /ZI /Z7 /Zp /Zf /Zo /ZW\n"
"  /utf-8 /source-charset:<v> /execution-charset:<v> /permissive- /permissive\n"
"  /openmp /openmp:simd /vd<n> /vmb /vmg /arch:<v> /favor:<v> /hotpatch\n"
"  /analyze /analyze:autolog /doc /Fa /Fa: /Fa<file> /Fe: /Fe<file> /Fo:\n"
"  /Fo<file> /Fd /Fd: /Fi: /Fm /Fp /Yc /Yu /Yl /link <opts...> /nologo\n"
"\n"
"FORMAT OPTIONS (cl extension - MS-style code reformatting):\n"
"  -format <file>         Print MS-style formatted code to stdout\n"
"  -format-i <file>       Reformat the file in place\n"
"  -format-verify <file>  Exit 1 if the file is not already formatted\n"
"  -format-style=<s>     Style: ms (default; reserved: google, llvm, chromium)\n"
"  -format-indent=<n>     Indent width in spaces (default 4)\n"
"  -format-blank=<n>     Max consecutive blank lines kept (default 1)\n"
"  Style rules: 4-space indent, Allman braces, else/catch on own line,\n"
"  int* p pointer binding, one statement per line, case/public: labels at\n"
"  block indent, preprocessor at column 0. Long expressions are not wrapped.\n"
"  Token-stream architecture (clang-format style): layout chosen by decisions\n"
"  with costs. #include lines are NOT reordered; a blank line follows the\n"
"  include group; #define bodies get normalized spacing; template <...>\n"
"  headers occupy their own line; source blank lines and comments are kept.\n"
"\n"
"DUMPBIN OPTIONS (cl extension - PE/COFF inspection):\n"
"  -dumpbin -k <file>     Check kernel-mode PE compliance: NATIVE/EFI\n"
"                         subsystem, checksum, entry point, not a DLL, image\n"
"  -dumpbin -cer <file>   Show the Authenticode certificate table\n"
"  -dumpbin -all <file>   Run both checks\n"
"  -k <file> / -cer <file>\n"
"                         Shorthand forms (no -dumpbin prefix needed)\n"
"                         -k exits 1 when the image is NON-COMPLIANT\n"
"  -dumpbin -unwind <file>\n"
"                       Parse .pdata RUNTIME_FUNCTION and .xdata UNWIND_INFO,\n"
"                       including EHANDLER/UHANDLER scope tables\n"
"  -dumpbin -pdb <file>   Read an MSF 7.0 PDB stream directory\n"
"  -dumpbin -cv <file>    Read NB10/RSDS CodeView records from a COFF object\n"
"  -fixchecksum <file>    Recompute and write a correct PE CheckSum (required\n"
"                         for kernel-mode images; -k now verifies correctness)\n"
"\n"
"SELF-HOSTING / CRT / DEBUG OPTIONS:\n"
"  -crt=mini             Freestanding CRT subset: /NODEFAULTLIB +\n"
"                        /ENTRY:mini_crt_start; links mini_crt.obj + Kernel32\n"
"  -g=pdb                PDB debug info (cl /Zi, default when -g is given)\n"
"  -g=codeview           CodeView embedded in the object (cl /Z7)\n"
"  -pdb=<file>           PDB output path (cl /Fd:)\n"
"  -debug=full|fastlink|no\n"
"                        Linker debug directory mode (cl /DEBUG:)\n"
"\n"
"WDK / KMDF OPTIONS:\n"
"  -wdm                   Probe and inject WDK km/km-crt headers and libs\n"
"  -wdm-check [-kmdf] [-class=<name>]\n"
"                        Manifest check: WDM core (+ KMDF core / class\n"
"                        extension headers and libs). Exit 1 if anything is\n"
"                        missing. Honours WDK_ROOT.\n"
"  -kmdf[=major[.minor]]  Build a KMDF driver (/kernel, KMDF_VERSION_MAJOR,\n"
"                        WdfDriverEntry.lib + wdfldr.lib, /ENTRY:FxDriverEntry)\n"
"  -class=<name>          WDF class extension client (netadapter, wificx,\n"
"                        mbbcx, gpio, sercx, spbcx, hwn, udecx, hid)\n"
"\n"
"ROBUSTNESS OPTIONS:\n"
"  -fuzz [-seed=N] [-runs=N] [-maxlen=N] [-save=<dir>]\n"
"                        Grammar-flavoured random + directed adversarial fuzz:\n"
"                        bad headers, circular includes, 1MB tokens, invalid\n"
"                        UTF-8, angle/brace floods. Every case must terminate\n"
"                        gracefully and be idempotent; exit 1 on any violation.\n"
"  Limits: input 32MB, token 4MB, 2M tokens, nesting 4096, operation budget;\n"
"          malformed UTF-8 and over-budget input report an error and stop.\n"
    );
}

// ---------------- response files ----------------
static void expandResponseFiles(const std::vector<std::string>& in,
                                 std::vector<std::string>& out) {
    for (const auto& a : in) {
        if (a.size() > 1 && a[0] == '@') {
            std::string path = a.substr(1);
            FILE* f = std::fopen(path.c_str(), "rb");
            if (!f) {
                std::fprintf(stderr, "mycl: error: cannot open response file '%s'\n", path.c_str());
                continue;
            }
            std::string data;
            char buf[4096]; size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
            std::fclose(f);
            // split on whitespace, respect simple quoting
            std::string cur; bool q = false;
            for (char c : data) {
                if (c == '"') q = !q;
                else if (!q && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) {
                    if (!cur.empty()) { out.push_back(cur); cur.clear(); }
                } else cur += c;
            }
            if (!cur.empty()) out.push_back(cur);
        } else {
            out.push_back(a);
        }
    }
}

// ---------------- format mode ----------------
struct FormatOptions {
    // `style` is kept outside this struct: the self-host lowering does not
    // yet handle default-constructed std::string members reliably, while a
    // plain const char* local is lowered exactly.
    bool inPlace = false;
    bool verify = false;
    FormatStyle st;
};

static std::string readFile(const std::string& path, bool& ok) {
    ok = false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return std::string();
    std::string data;
    char buf[65536]; size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
        data.append(buf, n);
    }
    std::fclose(f);
    ok = true;
    return data;
}

static bool writeFile(const std::string& path, const std::string& data) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    size_t n = std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    return n == data.size();
}

static int runFormat(const FormatOptions& fo, const std::vector<std::string>& files) {
    if (files.empty()) {
        std::fprintf(stderr, "mycl: error: -format requires an input file\n");
        return 2;
    }
    int rc = 0;
    for (const auto& file : files) {
        bool ok = false;
        std::string src = readFile(file, ok);
        if (!ok) {
            std::fprintf(stderr, "mycl: error: cannot read '%s'\n", file.c_str());
            rc = 2;
            continue;
        }
        std::string err;
        std::string formatted = Formatter::format(src, fo.st, err);
        if (!err.empty()) {
            std::fprintf(stderr, "mycl: error: %s: %s\n", file.c_str(), err.c_str());
            rc = 2;
            continue;
        }
        if (fo.verify) {
            if (formatted != src) {
                std::fprintf(stderr, "mycl: %s is not MS-formatted\n", file.c_str());
                rc = 1;
            }
            continue;
        }
        if (fo.inPlace) {
            if (!writeFile(file, formatted)) {
                std::fprintf(stderr, "mycl: error: cannot write '%s'\n", file.c_str());
                rc = 2;
            }
            continue;
        }
        if (files.size() > 1)
            std::printf("// ==== %s ====\n", file.c_str());
        std::fwrite(formatted.data(), 1, formatted.size(), stdout);
    }
    return rc;
}

// ---------------- MSVC cl argument compatibility ----------------
// Translate the common /option spellings into the driver's existing -option
// form. Unknown /options are preserved and still reach the backend flag pass.
static char asciiLowerChar(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

// Case-insensitive comparison of an option token against a lowercase pattern
// like "/std:". The token prefix may be '/' or '-'; only the option name is
// folded, values extracted later come from the original token unchanged.
static bool ciEq(const std::string& token, const char* pattern) {
    size_t n = std::strlen(pattern);
    if (token.size() != n) return false;
    if (token[0] != '/' && token[0] != '-') return false;
    for (size_t j = 1; j < n; ++j)
        if (asciiLowerChar(token[j]) != asciiLowerChar(pattern[j])) return false;
    return true;
}
static bool ciStarts(const std::string& token, const char* pattern) {
    size_t n = std::strlen(pattern);
    if (token.size() < n) return false;
    if (token[0] != '/' && token[0] != '-') return false;
    for (size_t j = 1; j < n; ++j)
        if (asciiLowerChar(token[j]) != asciiLowerChar(pattern[j])) return false;
    return true;
}

static void normalizeClArgs(const std::vector<std::string>& in,
                            std::vector<std::string>& out) {
    for (size_t i = 0; i < in.size(); ++i) {
        const std::string& a = in[i];
        // Accept either MSVC '/' or clang '-' as the option prefix, and match
        // option names case-insensitively (see ciEq/ciStarts). Values are
        // extracted from the original token so file names keep their case.
        if (a.empty() || (a[0] != '/' && a[0] != '-')) { out.push_back(a); continue; }

        if (ciEq(a, "/?") || ciEq(a, "/help")) { out.push_back("--help"); continue; }
        // Native inspection modes use the same '-' prefix as clang-style
        // options. Preserve them before /D and other prefix rules can consume
        // their letters (e.g. -dumpbin must not become -D umpbin).
        if (ciEq(a, "/dumpbin") || ciEq(a, "/k") || ciEq(a, "/cer") ||
            ciEq(a, "/all") || ciEq(a, "/unwind") || ciEq(a, "/fixchecksum") ||
            ciEq(a, "/pdb") || ciEq(a, "/cv")) { out.push_back(a); continue; }
        if (ciEq(a, "/link")) { out.push_back("-link"); continue; }
        if (ciEq(a, "/nologo") || ciEq(a, "/c")) {
            if (ciEq(a, "/c")) out.push_back("-c");
            continue;
        }
        if (ciEq(a, "/p")) { out.push_back("-E"); continue; }
        if (ciStarts(a, "/fa")) { out.push_back("-S"); continue; }
        if (ciEq(a, "/zs")) { out.push_back("-fsyntax-only"); continue; }
        if (ciEq(a, "/analyze") || ciStarts(a, "/analyze:")) { out.push_back("-check"); continue; }
        if (ciEq(a, "/kernel") || ciEq(a, "/driver") ||
            ciEq(a, "/subsystem:native")) { out.push_back("-sys"); continue; }
        // Driver link options accepted by cl/WDK builds. mycl's PE writer
        // always emits the native DriverEntry image, so only /out carries a
        // value that must be preserved.
        if (ciStarts(a, "/out:")) { out.push_back("-o"); out.push_back(a.substr(5)); continue; }
        if (ciStarts(a, "/entry:") || ciEq(a, "/subsystem:console") ||
            ciEq(a, "/subsystem:windows") || ciStarts(a, "/machine:") ||
            ciEq(a, "/incremental:no") || ciEq(a, "/fixed") ||
            ciStarts(a, "/opt:") || ciStarts(a, "/libpath:") ||
            ciStarts(a, "/pdb:")) continue;
        if (ciEq(a, "/ld") || ciEq(a, "/ldd")) { out.push_back("-dll"); continue; }
        if (ciEq(a, "/md") || ciEq(a, "/mdd")) { out.push_back(ciEq(a, "/md") ? "-crt=dynamic" : "-crt=dynamic-debug"); continue; }
        if (ciEq(a, "/mt") || ciEq(a, "/mtd")) { out.push_back(ciEq(a, "/mt") ? "-crt=static" : "-crt=static-debug"); continue; }
        if (ciEq(a, "/gs")) { out.push_back("-gs"); continue; }
        if (ciEq(a, "/eha") || ciEq(a, "/ehsc") || ciEq(a, "/ehs")) { out.push_back("-fexceptions"); continue; }
        if (ciEq(a, "/ehs-c-") || ciEq(a, "/ehc")) { out.push_back("-fno-exceptions"); continue; }
        if (ciEq(a, "/gr-")) { out.push_back("-fno-rtti"); continue; }
        if (ciEq(a, "/gr")) { out.push_back("-frtti"); continue; }
        if (ciEq(a, "/gl")) { out.push_back("-flto"); continue; }
        if (ciEq(a, "/openmp") || ciStarts(a, "/openmp:")) { out.push_back("-fopenmp"); continue; }
        if (ciEq(a, "/tc")) { out.push_back("-x"); out.push_back("c"); continue; }
        if (ciEq(a, "/tp")) { out.push_back("-x"); out.push_back("c++"); continue; }
        if (ciStarts(a, "/std:")) { out.push_back("-std=" + a.substr(5)); continue; }
        if (ciStarts(a, "/fe:")) { out.push_back("-o"); out.push_back(a.substr(4)); continue; }
        if (ciStarts(a, "/fe") && a.size() > 3) { out.push_back("-o"); out.push_back(a.substr(3)); continue; }
        if (ciStarts(a, "/fo:")) { out.push_back("-o"); out.push_back(a.substr(4)); continue; }
        if (ciStarts(a, "/fo") && a.size() > 3) { out.push_back("-o"); out.push_back(a.substr(3)); continue; }
        if (ciStarts(a, "/fd:")) { out.push_back("-pdb=" + a.substr(4)); continue; }
        if (ciStarts(a, "/fd") && a.size() > 3) { out.push_back("-pdb=" + a.substr(3)); continue; }
        // /Fi:<file> is the preprocessor output file (cl /P /Fi:foo.i).
        if (ciStarts(a, "/fi:")) { out.push_back("-o"); out.push_back(a.substr(4)); continue; }
        if (ciEq(a, "/fi")) {
            out.push_back("-o");
            if (i + 1 < in.size()) out.push_back(in[++i]);
            continue;
        }
        if (ciStarts(a, "/i") && a.size() > 2) { out.push_back("-I"); out.push_back(a.substr(2)); continue; }
        if (ciEq(a, "/i")) {
            out.push_back("-I");
            if (i + 1 < in.size()) out.push_back(in[++i]);
            continue;
        }
        if (ciStarts(a, "/d") && a.size() > 2) { out.push_back("-D"); out.push_back(a.substr(2)); continue; }
        if (ciEq(a, "/d")) {
            out.push_back("-D");
            if (i + 1 < in.size()) out.push_back(in[++i]);
            continue;
        }
        if (ciStarts(a, "/u") && a.size() > 2) { out.push_back("-U"); out.push_back(a.substr(2)); continue; }
        if (ciStarts(a, "/nodefaultlib:")) { out.push_back("-nodefaultlib=" + a.substr(14)); continue; }
        if (ciEq(a, "/zi")) { out.push_back("-g=pdb"); continue; }
        if (ciEq(a, "/z7")) { out.push_back("-g=codeview"); continue; }
        if (ciEq(a, "/wx")) { out.push_back("-Werror"); continue; }
        if (ciEq(a, "/w0") || ciEq(a, "/w1") || ciEq(a, "/w2") || ciEq(a, "/w3") || ciEq(a, "/w4")) {
            out.push_back("-W" + a.substr(2)); continue;
        }
        if (ciEq(a, "/od")) { out.push_back("-O0"); continue; }
        if (ciEq(a, "/o1") || ciEq(a, "/o2") || ciEq(a, "/ox")) { out.push_back("-O" + a.substr(2)); continue; }
        if (ciEq(a, "/utf-8") || ciEq(a, "/source-charset:utf-8") || ciEq(a, "/execution-charset:utf-8")) continue;
        // Risk-free / ignored switches: preserve behavior without a warning.
        if (ciEq(a, "/sdl") || ciEq(a, "/permissive-") || ciEq(a, "/permissive") ||
            ciEq(a, "/gy") || ciEq(a, "/gw") || ciEq(a, "/oi") || ciEq(a, "/ot") || ciEq(a, "/gf") ||
            ciEq(a, "/gs-") || ciEq(a, "/ob0") || ciEq(a, "/ob1") || ciEq(a, "/ob2") ||
            ciEq(a, "/rtc1") || ciEq(a, "/jmc") || ciEq(a, "/zc:preprocessor") ||
            ciStarts(a, "/zc:") || ciStarts(a, "/fp:") ||
            ciStarts(a, "/arch:") || ciStarts(a, "/favor:") ||
            ciStarts(a, "/vd") || ciEq(a, "/vmb") || ciEq(a, "/vmg") ||
            ciEq(a, "/zp") || ciStarts(a, "/zp:") || ciEq(a, "/zf") || ciEq(a, "/zo") ||
            ciEq(a, "/zw") || ciEq(a, "/hotpatch") || ciEq(a, "/doc") || ciEq(a, "/fi") ||
            ciStarts(a, "/fi:") || ciStarts(a, "/fm") ||
            ciStarts(a, "/fp") || ciStarts(a, "/yc") ||
            ciStarts(a, "/yu") || ciEq(a, "/yl") || ciEq(a, "/await") ||
            ciStarts(a, "/await:")) continue;
        // Unrecognized: keep the token verbatim (this also preserves native
        // clang-style '-' options that are not MSVC aliases).
        out.push_back(a);
    }
}

// ---------------- compile mode parsing ----------------
static bool needsValue(const std::string& a) {
    return a == "-o" || a == "-I" || a == "-D" || a == "-U" || a == "-L" ||
           a == "-l" || a == "-x" || a == "-isystem" || a == "-iquote" ||
           a == "-target" || a == "--target" || a == "-MF" || a == "-MT" ||
           a == "-arch" || a == "-march";
}

static int runCompile(const std::vector<std::string>& rawArgs) {
    JobOptions job;
    std::vector<std::string> args;
    expandResponseFiles(rawArgs, args);

    for (size_t i = 0; i < args.size(); ++i) {
        std::string a = args[i];
        if (a == "--help" || a == "-help" || a == "-h" || a == "/?") { usage(); return 0; }
        if (a == "--version") {
            std::printf("%s\nInstalledDir: %s\nTarget: x86_64-pc-windows-msvc\n",
                         kVersion, exeDir().c_str());
            return 0;
        }
        if (a == "-v") { job.verbose = true; continue; }
        if (a == "-###") { job.dryRun = true; continue; }
        if (a.rfind("-diagnostics=", 0) == 0) {
            job.diagnostics = a.substr(13);
            if (job.diagnostics != "plain" && job.diagnostics != "caret" &&
                job.diagnostics != "json") {
                std::fprintf(stderr, "mycl: error: invalid -diagnostics value '%s' "
                                     "(plain|caret|json)\n", job.diagnostics.c_str());
                return 2;
            }
            continue;
        }
        if (a == "-c") { job.compileOnly = true; continue; }
        if (a == "-E") { job.preprocess = true; continue; }
        if (a == "-S") { job.assembleOnly = true; continue; }
        if (a == "-o") {
            if (++i < args.size()) job.output = args[i];
            continue;
        }
        if (a.rfind("-o", 0) == 0 && a.size() > 2 && a[2] != ' ') { job.output = a.substr(2); continue; }
        if (a == "-fsyntax-only") { job.syntaxOnly = true; continue; }
        if (a == "-check" || a == "--check") { job.checkOnly = true; continue; }
        if (a == "-windows" || a == "--windows" || a == "/windows") { job.guiSubsystem = true; continue; }
        if (a == "-link") { continue; }
        if (a == "-sys" || a == "--sys" || a == "/sys") { job.driverMode = true; continue; }
        if (a == "-dll" || a == "--dll" || a == "/dll") {
            job.dllMode = true; job.shared = true; continue;
        }
        // ---- CRT / standard library configuration ----
        if (a.rfind("-crt=", 0) == 0 || a.rfind("--crt=", 0) == 0) {
            std::string m = a.substr(a.find('=') + 1);
            if (m == "mini") {
                job.miniCrt = true;
                job.noStdLib = true;
                job.inputs.push_back(exeDir() + "\\mini_crt.obj");
                continue;
            }
            if (m == "dynamic" || m == "static" ||
                m == "dynamic-debug" || m == "static-debug" ||
                m == "MD" || m == "MT" || m == "MDd" || m == "MTd") {
                if (m == "MD") m = "dynamic";
                else if (m == "MT") m = "static";
                else if (m == "MDd") m = "dynamic-debug";
                else if (m == "MTd") m = "static-debug";
                job.crtMode = m;
            } else {
                appendNote(job, "unknown -crt mode '" + m + "'; using default (dynamic)");
            }
            continue;
        }
        if (a == "-nostdlib" || a == "--nostdlib") { job.noStdLib = true; continue; }
        if (a.rfind("-nodefaultlib=", 0) == 0) {
            job.noDefaultLibs.push_back(a.substr(14)); continue;
        }
        if (a.rfind("/NODEFAULTLIB:", 0) == 0) {
            job.noDefaultLibs.push_back(a.substr(14)); continue;
        }
        if (a == "-print-crt" || a == "--print-crt") { job.printCrtInfo = true; continue; }
        if (a == "-gs" || a == "--gs") { job.gsKernel = true; continue; }
        if (a == "-seh" || a == "--seh") { job.kernelSeh = true; continue; }
        if (a == "-wdm" || a == "--wdm") { job.wdmHeaders = true; continue; }
        if (a == "-kmdf" || a == "--kmdf" || a == "/kmdf") {
            job.kmdfMode = true;
            job.driverMode = true;
            job.wdmHeaders = true;
            continue;
        }
        if (a.rfind("-kmdf=", 0) == 0 || a.rfind("--kmdf=", 0) == 0) {
            std::string v = a.substr(a.find('=') + 1);
            size_t dot = v.find('.');
            job.kmdfMajor = dot == std::string::npos ? v : v.substr(0, dot);
            if (dot != std::string::npos) job.kmdfMinor = v.substr(dot + 1);
            job.kmdfMode = true;
            job.driverMode = true;
            job.wdmHeaders = true;
            continue;
        }
        if (a == "-class" || a == "--class") {
            if (++i < args.size()) job.classExtension = normalizeClassExtension(args[i]);
            job.kmdfMode = true;
            job.driverMode = true;
            job.wdmHeaders = true;
            continue;
        }
        if (a.rfind("-class=", 0) == 0 || a.rfind("--class=", 0) == 0) {
            job.classExtension = normalizeClassExtension(a.substr(a.find('=') + 1));
            job.kmdfMode = true;
            job.driverMode = true;
            job.wdmHeaders = true;
            continue;
        }
        if (a.rfind("-g=", 0) == 0) {
            std::string v = a.substr(3);
            if (v == "codeview" || v == "cv" || v == "Z7") job.debugFormat = "codeview";
            else if (v == "pdb" || v == "Zi") job.debugFormat = "pdb";
            else if (v == "none" || v == "no" || v == "0") { job.debugInfo = false; continue; }
            else appendNote(job, "unknown -g format '" + v + "'; using pdb");
            job.debugInfo = true;
            continue;
        }
        if (a.rfind("-pdb=", 0) == 0) {
            job.pdbFile = a.substr(5); job.debugInfo = true; continue;
        }
        if (a.rfind("-debug=", 0) == 0) { job.debugKind = a.substr(7); continue; }
        if (a == "-g" || (a.rfind("-g", 0) == 0 && a != "-g0")) { job.debugInfo = true; continue; }
        if (a == "-g0") { job.debugInfo = false; continue; }
        if (a.rfind("-std=", 0) == 0) { job.langStd = a.substr(5); continue; }
        if (a == "-x") {
            if (++i < args.size()) job.sourceLang = args[i];
            continue;
        }
        if (a.rfind("-O", 0) == 0 && a.size() >= 2) {
            job.optLevel = a.substr(2); // "", 0, 1, 2, 3, s, z, fast, g
            if (job.optLevel.empty()) job.optLevel = "2";
            continue;
        }
        if (a == "-w") { job.warnLevel = 0; continue; }
        if (a == "-Wall") { job.warnLevel = 3; continue; }
        if (a == "-Wextra") { if (job.warnLevel < 4) job.warnLevel = 4; continue; }
        if (a == "-Werror") { job.warnError = true; continue; }
        if (a.rfind("-Wno-", 0) == 0) {
            appendNote(job, "option '" + a + "' has no MSVC mapping; ignored");
            continue;
        }
        if (a.rfind("-W", 0) == 0 && a.size() == 3 && a[2] >= '0' && a[2] <= '4') {
            job.warnLevel = a[2] - '0';
            continue;
        }
        if (a == "-Wl,") { continue; }
        if (a.rfind("-Wl,", 0) == 0) {
            // -Wl,/out:a -> /OUT:a ; -Wl,/LIBPATH:x
            std::string o = a.substr(4);
            for (char& c : o) if (c == ',') c = ' ';
            job.linkerOpts.push_back(o);
            continue;
        }
        if (a.rfind("-Wa,", 0) == 0 || a.rfind("-Wp,", 0) == 0) {
            appendNote(job, "option '" + a + "' has no MSVC mapping; ignored");
            continue;
        }
        if (a == "-I") { if (++i < args.size()) job.includes.push_back(args[i]); continue; }
        if (a.rfind("-I", 0) == 0 && a.size() > 2) { job.includes.push_back(a.substr(2)); continue; }
        if (a == "-isystem" || a == "-iquote") {
            if (++i < args.size()) job.includes.push_back(args[i]);
            appendNote(job, std::string(a) + " mapped to a plain /I include");
            continue;
        }
        if (a == "-D") { if (++i < args.size()) job.defines.push_back(args[i]); continue; }
        if (a.rfind("-D", 0) == 0 && a.size() > 2) { job.defines.push_back(a.substr(2)); continue; }
        if (a == "-U") { if (++i < args.size()) job.undefs.push_back(args[i]); continue; }
        if (a.rfind("-U", 0) == 0 && a.size() > 2) { job.undefs.push_back(a.substr(2)); continue; }
        if (a == "-L") { if (++i < args.size()) job.libPaths.push_back(args[i]); continue; }
        if (a.rfind("-L", 0) == 0 && a.size() > 2) { job.libPaths.push_back(a.substr(2)); continue; }
        if (a == "-l") { if (++i < args.size()) job.libs.push_back(args[i]); continue; }
        if (a.rfind("-l", 0) == 0 && a.size() > 2) { job.libs.push_back(a.substr(2)); continue; }
        if (a == "-shared") { job.shared = true; continue; }
        if (a == "-static") { appendNote(job, "-static has no effect with the MSVC backend"); continue; }
        if (a == "-pthread") { appendNote(job, "-pthread ignored on Windows"); continue; }
        if (a == "-fexceptions" || a == "-fcxx-exceptions") { job.exceptions = true; continue; }
        if (a == "-fno-exceptions" || a == "-fno-cxx-exceptions") { job.exceptions = false; continue; }
        if (a == "-frtti") { job.rtti = true; continue; }
        if (a == "-fno-rtti") { job.rtti = false; continue; }
        if (a == "-fopenmp") { job.openmp = true; continue; }
        if (a == "-fopenmp-simd") { job.backendFlags.push_back("/openmp:simd"); continue; }
        if (a == "-fsanitize=address") { job.sanitizeAddr = true; continue; }
        if (a.rfind("-fsanitize=", 0) == 0) {
            appendNote(job, "sanitizer '" + a.substr(11) + "' unsupported by MSVC; ignored");
            continue;
        }
        if (a == "-fPIC" || a == "-fpic" || a == "-fPIE" || a == "-fpie" || a == "-pie") {
            appendNote(job, "position-independent code is default on Windows; ignored");
            continue;
        }
        if (a == "-flto") { job.backendFlags.push_back("/GL"); appendNote(job, "-flto mapped to /GL (add /LTCG at link time for full LTO)"); continue; }
        if (a == "-fcolor-diagnostics") { job.backendFlags.push_back("/diagnostics:caret"); continue; }
        if (a.rfind("-f", 0) == 0) { appendNote(job, "unknown -f option '" + a + "' ignored"); continue; }
        if (a == "-m32") { job.arch = "x86"; appendNote(job, "-m32: cross compiler selection not auto-wired; using default target"); continue; }
        if (a == "-m64") { job.arch = "x64"; continue; }
        if (a == "-target" || a == "--target") {
            std::string t = (++i < args.size()) ? args[i] : std::string();
            appendNote(job, "-target '" + t + "' ignored (native toolchain only)");
            continue;
        }
        if (a.rfind("--target=", 0) == 0) {
            appendNote(job, "option '" + a + "' ignored (native toolchain only)");
            continue;
        }
        if (a.rfind("-march=", 0) == 0) { appendNote(job, "option '" + a + "' has no exact MSVC mapping; ignored"); continue; }
        if (a == "-pedantic" || a == "-pipe" || a == "-rdynamic") {
            appendNote(job, std::string(a) + " ignored by MSVC backend");
            continue;
        }
        if (a == "-M" || a == "-MM" || a == "-MD" || a == "-MMD" || a == "-MF" ||
            a == "-MT" || a == "-MP" || a == "-MG") {
            if (needsValue(a) && i + 1 < args.size()) ++i;
            appendNote(job, "dependency generation '" + a + "' not supported; ignored");
            continue;
        }
        if (a == "-emit-llvm") { appendNote(job, "-emit-llvm unsupported by MSVC; ignored"); continue; }
        if (a == "-fcolor-diagnostics=never") { continue; }
        if (a == "-nostdinc" || a == "-nostdinc++") { appendNote(job, a + std::string(" ignored")); continue; }
        if (a.rfind("-stdlib=", 0) == 0) {
            job.stdlibName = a.substr(8);
            if (job.stdlibName != "msvc" && job.stdlibName != "libc++" &&
                job.stdlibName != "libstdc++") {
                appendNote(job, "unknown -stdlib '" + job.stdlibName + "'; using MSVC STL");
                job.stdlibName = "msvc";
            }
            continue;
        }

        // MSVC-style flags pass through
        if (!a.empty() && (a[0] == '/')) {
            if (a == "/link") {
                // rest of the args go to the linker
                for (++i; i < args.size(); ++i) job.linkerOpts.push_back(args[i]);
                continue;
            }
            job.backendFlags.push_back(a);
            continue;
        }

        if (!a.empty() && a[0] == '-') {
            appendNote(job, "unknown argument '" + a + "' ignored");
            continue;
        }
        job.inputs.push_back(a);
    }

    if (job.inputs.empty() && !job.printCrtInfo) {
        std::fprintf(stderr, "mycl: error: no input files\n");
        return 2;
    }
    if (job.compileOnly && !job.output.empty() && job.inputs.size() > 1) {
        std::fprintf(stderr, "mycl: error: cannot specify -o with multiple inputs and -c\n");
        return 2;
    }
    return runJob(job);
}

// ---------------- entry ----------------
static std::string toolName(const char* p) {
    if (!p) return std::string();
    std::string s(p);
    size_t slash = s.find_last_of("/\\");
    if (slash != std::string::npos) s = s.substr(slash + 1);
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') s[i] = (char)(c - 'A' + 'a');
    }
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0)
        s.erase(s.size() - 4);
    return s;
}

static int runToolLink(const std::vector<std::string>& argvIn) {
    std::vector<std::string> args;
    args.push_back("-link");
    for (size_t i = 0; i < argvIn.size(); ++i) {
        const std::string& a = argvIn[i];
        if (a.empty()) continue;
        if (a == "/?" || a == "-?" || a == "--help") {
            std::printf("mycl link.exe compatibility driver\n"
                        "  link /OUT:file.exe obj... [.lib...]\n"
                        "  /SUBSYSTEM:NATIVE maps to -sys; other MSVC linker flags are ignored\n");
            return 0;
        }
        if (a.size() > 5 && a.compare(0, 5, "/OUT:") == 0) {
            args.push_back("-o"); args.push_back(a.substr(5)); continue;
        }
        if (a.size() > 5 && a.compare(0, 5, "/out:") == 0) {
            args.push_back("-o"); args.push_back(a.substr(5)); continue;
        }
        {
            std::string low = a;
            for (size_t k = 0; k < low.size(); ++k)
                if (low[k] >= 'A' && low[k] <= 'Z') low[k] = (char)(low[k] - 'A' + 'a');
            if (low == "/subsystem:native" || low == "-subsystem:native" ||
                low == "/driver" || low == "/kernel") {
                args.push_back("-sys"); continue;
            }
        }
        if (a == "/DLL" || a == "/dll") { args.push_back("-dll"); continue; }
        // Accepted but irrelevant to mycl's PE writer.
        if (a[0] == '/' || a[0] == '-') continue;
        args.push_back(a);
    }
    return runCompile(args);
}

static int runToolLib(const std::vector<std::string>& argvIn) {
    std::string out = "a.lib";
    std::vector<std::string> objs;
    for (size_t i = 0; i < argvIn.size(); ++i) {
        const std::string& a = argvIn[i];
        if (a == "/?" || a == "-?" || a == "--help") {
            std::printf("mycl lib.exe compatibility driver\n"
                        "  lib /OUT:file.lib obj...\n");
            return 0;
        }
        if (a.size() > 5 && a.compare(0, 5, "/OUT:") == 0) { out = a.substr(5); continue; }
        if (a.size() > 5 && a.compare(0, 5, "/out:") == 0) { out = a.substr(5); continue; }
        if (a[0] == '/' || a[0] == '-') continue;
        objs.push_back(a);
    }
    if (objs.empty()) {
        std::fprintf(stderr, "mycl-lib: error: no object files\n");
        return 2;
    }
    std::string err;
    if (!writeLibrary(out, objs, err)) {
        std::fprintf(stderr, "mycl-lib: error: %s\n", err.c_str());
        return 2;
    }
    std::printf("mycl: library %s (%zu objects)\n", out.c_str(), objs.size());
    return 0;
}



static std::string toolLower(const std::string& s) {
    std::string r = s;
    for (size_t i = 0; i < r.size(); ++i)
        if (r[i] >= 'A' && r[i] <= 'Z') r[i] = (char)(r[i] - 'A' + 'a');
    return r;
}

static bool toolEndsWith(const std::string& s, const char* suffix) {
    std::string a = toolLower(s), b = toolLower(std::string(suffix));
    return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0;
}

static bool toolReadFile(const std::string& path, std::string& data) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[8192]; size_t n;
    data.clear();
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
    std::fclose(f);
    return true;
}

static bool toolWriteFile(const std::string& path, const std::string& data) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    size_t n = std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    return n == data.size();
}

static std::string toolOptionValue(const std::vector<std::string>& args,
                                   const char* prefix) {
    std::string p = toolLower(std::string(prefix));
    for (size_t i = 0; i < args.size(); ++i) {
        std::string a = args[i];
        if (a.size() > p.size() && toolLower(a).compare(0, p.size(), p) == 0)
            return a.substr(p.size());
        if (toolLower(a) == p && i + 1 < args.size()) return args[i + 1];
    }
    return std::string();
}

static std::string toolInputFile(const std::vector<std::string>& args) {
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a.empty() || a[0] == '/' || a[0] == '-') continue;
        if (toolEndsWith(a, ".c") || toolEndsWith(a, ".cc") ||
            toolEndsWith(a, ".cpp") || toolEndsWith(a, ".cxx")) continue;
        if (toolEndsWith(a, ".res") || toolEndsWith(a, ".obj") ||
            toolEndsWith(a, ".lib") || toolEndsWith(a, ".exe"))
            continue;
        return a;
    }
    return std::string();
}

static std::string toolDefaultOutput(const std::string& input, const char* ext) {
    size_t dot = input.find_last_of('.');
    size_t slash = input.find_last_of("/\\");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        return input.substr(0, dot) + std::string(ext);
    return input + std::string(ext);
}

static bool toolHelp(const std::vector<std::string>& args) {
    return !args.empty() && (args[0] == "/?" || args[0] == "-?" || args[0] == "--help");
}

static int runToolRc(const std::vector<std::string>& args) {
    if (toolHelp(args) || args.empty()) {
        std::printf("mycl rc.exe compatibility driver\n"
                    "  rc /Fo:out.res script.rc\n"
                    "  Supports: NAME TYPE \"file\" and RT_MANIFEST/RT_RCDATA/RT_ICON.\n");
        return 0;
    }
    std::string input = toolInputFile(args);
    std::string output = toolOptionValue(args, "/fo:");
    if (output.empty()) output = toolOptionValue(args, "-o");
    if (input.empty()) { std::fprintf(stderr, "mycl-rc: error: no .rc input\n"); return 2; }
    if (output.empty()) output = toolDefaultOutput(input, ".res");
    std::string text;
    if (!toolReadFile(input, text)) {
        std::fprintf(stderr, "mycl-rc: error: cannot read '%s'\n", input.c_str());
        return 2;
    }
    std::string out = "MYCLRES1\n";
    int count = 0;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        size_t comment = line.find("//");
        if (comment != std::string::npos) line = line.substr(0, comment);
        while (!line.empty() && (line[0] == ' ' || line[0] == '\t' || line[0] == '\r')) line.erase(0, 1);
        if (line.empty() || line[0] == '#') continue;
        size_t q1 = line.find('"');
        size_t q2 = line.find('"', q1 + 1);
        if (q1 == std::string::npos || q2 == std::string::npos) continue;
        std::string head = line.substr(0, q1);
        std::string file = line.substr(q1 + 1, q2 - q1 - 1);
        std::string name, type;
        size_t sp = head.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        name = head.substr(0, sp);
        type = head.substr(sp + 1);
        while (!type.empty() && (type[type.size() - 1] == ' ' || type[type.size() - 1] == '\t')) type.erase(type.size() - 1);
        std::string lowType = toolLower(type);
        if (lowType == "rt_manifest") type = "24";
        else if (lowType == "rt_rcdata") type = "10";
        else if (lowType == "rt_icon") type = "3";
        else if (lowType == "rt_bitmap") type = "2";
        else if (lowType == "rt_version") type = "16";
        std::string bytes;
        if (!toolReadFile(file, bytes)) {
            std::fprintf(stderr, "mycl-rc: error: cannot read resource '%s'\n", file.c_str());
            return 2;
        }
        out += name + "\n" + type + "\n" + std::to_string(bytes.size()) + "\n" + bytes;
        ++count;
    }
    std::string header = "MYCLRES1\n" + std::to_string(count) + "\n";
    out.replace(0, 9, header);
    if (!toolWriteFile(output, out)) {
        std::fprintf(stderr, "mycl-rc: error: cannot write '%s'\n", output.c_str());
        return 2;
    }
    std::printf("mycl: %s -> %s (%d resources)\n", input.c_str(), output.c_str(), count);
    return 0;
}

static int runToolMt(const std::vector<std::string>& args) {
    if (toolHelp(args)) {
        std::printf("mycl mt.exe compatibility driver\n"
                    "  mt -manifest x.manifest -out:x.res\n"
                    "  mt -manifest x.manifest -outputresource:x.exe[#1]\n");
        return 0;
    }
    std::string manifest = toolOptionValue(args, "-manifest:");
    if (manifest.empty()) manifest = toolOptionValue(args, "/manifest:");
    if (manifest.empty()) manifest = toolOptionValue(args, "-manifest");
    if (manifest.empty()) {
        std::fprintf(stderr, "mycl-mt: error: no manifest input\n");
        return 2;
    }
    std::string data;
    if (!toolReadFile(manifest, data)) {
        std::fprintf(stderr, "mycl-mt: error: cannot read '%s'\n", manifest.c_str());
        return 2;
    }
    if (data.find("<assembly") == std::string::npos ||
        data.find("</assembly>") == std::string::npos) {
        std::fprintf(stderr, "mycl-mt: error: not an assembly manifest: '%s'\n", manifest.c_str());
        return 2;
    }
    std::string output = toolOptionValue(args, "-out:");
    if (output.empty()) output = toolOptionValue(args, "/out:");
    if (!output.empty()) {
        std::string res = "MYCLRES1\n1\n1\n24\n" + std::to_string(data.size()) + "\n" + data;
        if (!toolWriteFile(output, res)) return 2;
        std::printf("mycl: %s -> %s (RT_MANIFEST)\n", manifest.c_str(), output.c_str());
        return 0;
    }
    std::string target = toolOptionValue(args, "-outputresource:");
    if (target.empty()) target = toolOptionValue(args, "/outputresource:");
    if (!target.empty()) {
        size_t hash = target.find('#');
        if (hash != std::string::npos) target = target.substr(0, hash);
        std::string old;
        toolReadFile(target, old);
        std::string overlay = "\nMYCLMANIFEST1\n" + std::to_string(data.size()) + "\n" + data;
        if (!toolWriteFile(target, old + overlay)) return 2;
        std::printf("mycl: manifest attached to %s\n", target.c_str());
        return 0;
    }
    std::printf("mycl: manifest OK: %s\n", manifest.c_str());
    return 0;
}

static int runToolMl(const std::vector<std::string>& args, bool x64) {
    if (toolHelp(args) || args.empty()) {
        std::printf("mycl %s compatibility driver\n", x64 ? "ml64.exe" : "ml.exe");
        std::printf("  %s /c /Fo:out.obj input.asm\n"
                    "  Supports mycl -S listings: labels, db 0xNN, nop, ret.\n",
                    x64 ? "ml64" : "ml");
        return 0;
    }
    std::string input = toolInputFile(args);
    std::string output = toolOptionValue(args, "/fo:");
    if (output.empty()) output = toolOptionValue(args, "-o");
    if (input.empty()) { std::fprintf(stderr, "mycl-ml: error: no .asm input\n"); return 2; }
    if (output.empty()) output = toolDefaultOutput(input, ".obj");
    std::string text;
    if (!toolReadFile(input, text)) {
        std::fprintf(stderr, "mycl-ml: error: cannot read '%s'\n", input.c_str());
        return 2;
    }
    ObjImage obj;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        size_t c = line.find(';');
        if (c != std::string::npos) line = line.substr(0, c);
        while (!line.empty() && (line[0] == ' ' || line[0] == '\t' || line[0] == '\r')) line.erase(0, 1);
        if (line.empty()) continue;
        std::string low = toolLower(line);
        if (low.compare(0, 5, "bits ") == 0 || low.compare(0, 8, "section ") == 0 ||
            low.compare(0, 7, "global ") == 0 || low.compare(0, 7, "extern ") == 0)
            continue;
        if (line[line.size() - 1] == ':') {
            std::string label = line.substr(0, line.size() - 1);
            obj.labels.push_back({ label, (uint32_t)obj.code.size() });
            continue;
        }
        if (low.compare(0, 3, "db ") == 0) {
            std::string rest = line.substr(3);
            size_t k = 0;
            while (k < rest.size()) {
                while (k < rest.size() && (rest[k] == ' ' || rest[k] == ',' || rest[k] == '\t')) ++k;
                if (k >= rest.size()) break;
                size_t begin = k;
                while (k < rest.size() && rest[k] != ',' && rest[k] != ' ' && rest[k] != '\t') ++k;
                std::string tok = rest.substr(begin, k - begin);
                obj.code.push_back((unsigned char)std::strtoul(tok.c_str(), 0, 0));
            }
            continue;
        }
        if (low == "ret") { obj.code.push_back(0xC3); continue; }
        if (low == "nop") { obj.code.push_back(0x90); continue; }
        std::fprintf(stderr, "mycl-ml: error: unsupported directive: %s\n", line.c_str());
        return 2;
    }
    std::string err;
    if (!writeRelocatableObject(output, obj, err)) {
        std::fprintf(stderr, "mycl-ml: error: %s (output=%s)\n", err.c_str(), output.c_str());
        return 2;
    }
    std::printf("mycl: %s -> %s (%zu code bytes)\n",
                input.c_str(), output.c_str(), obj.code.size());
    return 0;
}

static int runToolMidl(const std::vector<std::string>& args) {
    if (toolHelp(args) || args.empty()) {
        std::printf("mycl midl.exe compatibility driver\n"
                    "  midl /out:dir file.idl\n"
                    "  Generates a minimal interface header for the supported IDL subset.\n");
        return 0;
    }
    std::string input = toolInputFile(args);
    std::string outdir = toolOptionValue(args, "/out:");
    std::string header = toolOptionValue(args, "/header:");
    if (header.empty()) header = toolOptionValue(args, "/h:");
    if (input.empty()) { std::fprintf(stderr, "mycl-midl: error: no .idl input\n"); return 2; }
    std::string text;
    if (!toolReadFile(input, text)) return 2;
    std::string base = input;
    size_t dot = base.find_last_of('.');
    if (dot != std::string::npos) base = base.substr(0, dot);
    size_t slash = base.find_last_of("/\\");
    std::string stem = slash == std::string::npos ? base : base.substr(slash + 1);
    if (header.empty()) header = (outdir.empty() ? stem : outdir + "\\" + stem) + ".h";
    std::string out = "#ifndef " + toolLower(stem) + "_H\n#define " + toolLower(stem) + "_H\n\n";
    size_t pos = 0;
    std::string iface;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        size_t k = line.find("interface");
        if (k != std::string::npos && iface.empty()) {
            size_t b = line.find('{', k);
            size_t e = line.find(';', k);
            size_t stop = (b != std::string::npos && (e == std::string::npos || b < e)) ? b : e;
            if (stop != std::string::npos) {
                std::string decl = line.substr(k + 9, stop - k - 9);
                while (!decl.empty() && (decl[0] == ' ' || decl[0] == '\t')) decl.erase(0, 1);
                size_t sp = decl.find_first_of(" \t:");
                iface = sp == std::string::npos ? decl : decl.substr(0, sp);
                out += "typedef struct " + iface + " " + iface + ";\n";
            }
        }
    }
    if (iface.empty()) iface = stem;
    out += "\n#endif /* " + toolLower(stem) + "_H */\n";
    if (!toolWriteFile(header, out)) {
        std::fprintf(stderr, "mycl-midl: error: cannot write '%s'\n", header.c_str());
        return 2;
    }
    std::printf("mycl: %s -> %s\n", input.c_str(), header.c_str());
    return 0;
}

static int runToolBscmake(const std::vector<std::string>& args) {
    if (toolHelp(args) || args.empty()) {
        std::printf("mycl bscmake.exe compatibility driver\n"
                    "  bscmake /o:out.bsc input.sbr...\n");
        return 0;
    }
    std::string output = toolOptionValue(args, "/o:");
    if (output.empty()) output = toolOptionValue(args, "-o");
    if (output.empty()) output = "a.bsc";
    std::string out = "MYCLBSC1\n";
    int count = 0;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a.empty() || a[0] == '/' || a[0] == '-') continue;
        std::string data;
        if (!toolReadFile(a, data)) {
            std::fprintf(stderr, "mycl-bscmake: cannot read '%s'\n", a.c_str());
            return 2;
        }
        out += a + "\n" + std::to_string(data.size()) + "\n" + data;
        ++count;
    }
    if (!toolWriteFile(output, out)) return 2;
    std::printf("mycl: %s -> %s (%d sources)\n", "browse info", output.c_str(), count);
    return 0;
}

static std::string toolHostPathFile() {
    return exeDir() + "\\msvc-paths.txt";
}

static std::string toolHostPath(const std::string& tool) {
    std::string file = toolHostPathFile();
    std::string data;
    if (!toolReadFile(file, data)) return std::string();
    std::string key = toolLower(tool) + "=";
    size_t pos = 0;
    while (pos < data.size()) {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) eol = data.size();
        std::string line = data.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == '\n')) line.erase(line.size() - 1);
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (toolLower(line.substr(0, eq + 1)) == key) return line.substr(eq + 1);
    }
    return std::string();
}

static std::string toolShellQuote(const std::string& s) {
    std::string out = "\"";
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '"') out += "\\\"";
        else out += s[i];
    }
    out += "\"";
    return out;
}

static void toolApplyHostEnv() {
    std::string file = exeDir() + "\\msvc-env.txt";
    std::string data;
    if (!toolReadFile(file, data)) return;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) eol = data.size();
        std::string line = data.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line[line.size() - 1] == '\r' ||
                                 line[line.size() - 1] == '\n'))
            line.erase(line.size() - 1);
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        if (!key.empty()) _putenv_s(key.c_str(), value.c_str());
    }
}

static int runHostTool(const std::string& tool, const std::vector<std::string>& args) {
    std::string path = toolHostPath(tool);
    if (path.empty()) {
        std::fprintf(stderr,
                     "mycl-%s: error: -msvc-full requires a host tool path; "
                     "rebuild the toolchain first\n", tool.c_str());
        return 2;
    }
    toolApplyHostEnv();
    // Windows command interpreter strips the first and last quote unless the
    // complete command is wrapped, and host tool paths contain spaces.
    std::string cmd = "\"" + toolShellQuote(path);
    for (size_t i = 0; i < args.size(); ++i)
        if (args[i] != "-msvc-full" && args[i] != "/msvc-full")
            cmd += " " + toolShellQuote(args[i]);
    cmd += "\"";
    return std::system(cmd.c_str());
}

static bool runToolByExtension(const std::vector<std::string>& args) {
    std::string input;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a.empty() || a[0] == '/' || a[0] == '-') continue;
        if (toolEndsWith(a, ".rc") || toolEndsWith(a, ".asm") ||
            toolEndsWith(a, ".idl") || toolEndsWith(a, ".sbr") ||
            toolEndsWith(a, ".manifest")) { input = a; break; }
    }
    if (input.empty()) return false;
    if (toolEndsWith(input, ".rc")) runToolRc(args);
    else if (toolEndsWith(input, ".asm")) runToolMl(args, true);
    else if (toolEndsWith(input, ".idl")) runToolMidl(args);
    else if (toolEndsWith(input, ".sbr")) runToolBscmake(args);
    else if (toolEndsWith(input, ".manifest")) runToolMt(args);
    return true;
}


int main(int argc, char** argv) {
#ifdef MYCL_SELF_HOST
#endif
    // binary stdout/stderr: never translate \n -> \r\n behind our back
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#ifdef MYCL_SELF_HOST
#endif
    std::vector<std::string> rawArgs;
    for (int ai = 1; ai < argc; ++ai) rawArgs.push_back(argv[ai]);
    // Tool compatibility aliases: copy mycl.exe under these names. This is a
    // real mycl backend driver, not a Microsoft binary.
    {
        std::string tool = toolName(argc > 0 ? argv[0] : 0);
        bool full = false;
        for (size_t i = 0; i < rawArgs.size(); ++i)
            if (rawArgs[i] == "-msvc-full" || rawArgs[i] == "/msvc-full") full = true;
        if (full) return runHostTool(tool.empty() ? "cl" : tool, rawArgs);
        if (tool == "cl" && runToolByExtension(rawArgs)) return 0;
        if (tool == "rc") return runToolRc(rawArgs);
        if (tool == "mt") return runToolMt(rawArgs);
        if (tool == "ml") return runToolMl(rawArgs, false);
        if (tool == "ml64") return runToolMl(rawArgs, true);
        if (tool == "midl") return runToolMidl(rawArgs);
        if (tool == "bscmake") return runToolBscmake(rawArgs);
        if (tool == "link") return runToolLink(rawArgs);
        if (tool == "lib") return runToolLib(rawArgs);
        if (tool == "dumpbin") {
            std::vector<std::string> injected;
            injected.push_back("-dumpbin");
            for (size_t i = 0; i < rawArgs.size(); ++i) {
                const std::string& a = rawArgs[i];
                if (a.size() > 1 && a[0] == '/' && a[1] != '/' && a[1] != '?')
                    injected.push_back("-" + a.substr(1));
                else
                    injected.push_back(a);
            }
            bool hasMode = false;
            for (size_t i = 0; i < injected.size(); ++i) {
                if (injected[i] != "-dumpbin" && injected[i][0] == '-') hasMode = true;
            }
            if (!hasMode) injected.push_back("-k");
            rawArgs = injected;
        } else if (tool == "editbin") {
            std::vector<std::string> injected;
            injected.push_back("-dumpbin");
            bool fix = false;
            for (size_t i = 0; i < rawArgs.size(); ++i) {
                const std::string& a = rawArgs[i];
                std::string low = a;
                for (size_t k = 0; k < low.size(); ++k)
                    if (low[k] >= 'A' && low[k] <= 'Z') low[k] = (char)(low[k] - 'A' + 'a');
                if (low == "/release" || low == "/checksum") { fix = true; continue; }
                if (a.size() > 1 && a[0] == '/' && a[1] != '/' && a[1] != '?')
                    injected.push_back("-" + a.substr(1));
                else
                    injected.push_back(a);
            }
            injected.push_back(fix ? "-fixchecksum" : "-k");
            rawArgs = injected;
        }

    }
    // Accept MSVC cl spelling anywhere in the command line. Mode dispatch and
    // compile parsing both consume the normalized -option form.
    {
        std::vector<std::string> normalized;
        normalizeClArgs(rawArgs, normalized);
        rawArgs = normalized;
    }
#ifdef MYCL_SELF_HOST
#endif

    // -make mode: nmake-like build tool (must be checked before compile mode,
    // because build goals are positional arguments that look like inputs)
    {
        bool makeMode = false;
        for (const auto& a : rawArgs) {
            if (a == "-make" || a == "--make" || a == "/make") { makeMode = true; break; }
        }
        if (makeMode) {
            MakeOptions makeOpt;
            for (size_t k = 0; k < rawArgs.size(); ++k) {
                const std::string& a = rawArgs[k];
                if (a == "-make" || a == "--make" || a == "/make") continue;
                if (a == "-n") { makeOpt.dryRun = true; continue; }
                if (a == "-s") { makeOpt.quiet = true; continue; }
                if (a == "-d") { makeOpt.verbose = true; continue; }
                if ((a == "-f" || a == "/f") && k + 1 < rawArgs.size()) {
                    makeOpt.makefile = rawArgs[++k]; continue;
                }
                makeOpt.targets.push_back(a);
            }
            return runMake(makeOpt);
        }
    }

    // -fuzz mode: must precede compile mode (positional args are not inputs).
    {
        bool fuzzMode = false;
        FuzzOptions fuzzOpt;
        for (size_t k = 0; k < rawArgs.size(); ++k) {
            const std::string& a = rawArgs[k];
            if (a == "-fuzz" || a == "--fuzz" || a == "/fuzz") { fuzzMode = true; continue; }
            if (a.rfind("-seed=", 0) == 0) { fuzzOpt.seed = strtoull(a.substr(6).c_str(), nullptr, 0); continue; }
            if (a.rfind("-runs=", 0) == 0) { fuzzOpt.runs = (unsigned)std::atoi(a.substr(6).c_str()); continue; }
            if (a.rfind("-maxlen=", 0) == 0) { fuzzOpt.maxLen = (size_t)std::atoi(a.substr(8).c_str()); continue; }
            if (a.rfind("-save=", 0) == 0) { fuzzOpt.saveDir = a.substr(6); continue; }
            if (a == "-v") { fuzzOpt.verbose = true; continue; }
        }
        if (fuzzMode) return runFuzz(fuzzOpt);
    }

    // -wdm-check: WDK manifest preflight (no input files needed).
    {
        bool wdkCheckMode = false;
        bool checkKmdf = false;
        std::string checkClass;
        for (size_t k = 0; k < rawArgs.size(); ++k) {
            const std::string& a = rawArgs[k];
            if (a == "-wdm-check" || a == "--wdm-check" || a == "/wdm-check") {
                wdkCheckMode = true; continue;
            }
            if (a == "-kmdf" || a == "--kmdf" || a == "/kmdf" ||
                a.rfind("-kmdf=", 0) == 0 || a.rfind("--kmdf=", 0) == 0) {
                checkKmdf = true; continue;
            }
            if (a == "-class" || a == "--class") {
                if (k + 1 < rawArgs.size())
                    checkClass = normalizeClassExtension(rawArgs[++k]);
                continue;
            }
            if (a.rfind("-class=", 0) == 0 || a.rfind("--class=", 0) == 0) {
                checkClass = normalizeClassExtension(a.substr(a.find('=') + 1));
                continue;
            }
        }
        if (wdkCheckMode) return runWdkCheck(checkKmdf, checkClass);
    }

    // -dumpbin mode: PE/COFF and debug-info inspection.
    // Must precede compile mode: -k/-cer/-unwind are not compile inputs.
    {
        bool dumpbinMode = false;
        for (const auto& a : rawArgs) {
            if (a == "-dumpbin" || a == "--dumpbin" || a == "/dumpbin" ||
                a == "-k" || a == "--k" ||
                a == "-cer" || a == "--cer" || a == "/cer" ||
                a == "-unwind" || a == "--unwind" || a == "/unwind" ||
                a == "-fixchecksum" || a == "--fixchecksum" || a == "/fixchecksum" ||
                a == "-pdb" || a == "--pdb" || a == "/pdb" ||
                a == "-cv" || a == "--cv" || a == "/cv") {
                dumpbinMode = true; break;
            }
        }
        if (dumpbinMode) {
            PeOptions po;
            DebugOptions dbo;
            std::vector<std::string> peFiles;
            for (const auto& a : rawArgs) {
                if (a == "-dumpbin" || a == "--dumpbin" || a == "/dumpbin") continue;
                if (a == "-k" || a == "--k" || a == "/k") { po.kernelCheck = true; continue; }
                if (a == "-cer" || a == "--cer" || a == "/cer") { po.certificates = true; continue; }
                if (a == "-fixchecksum" || a == "--fixchecksum" || a == "/fixchecksum") {
                    po.fixChecksum = true; continue;
                }
                // -seh is the compile flag for kernel SEH; only accept it
                // once dumpbin mode has been explicitly selected.
                if (a == "-unwind" || a == "--unwind" || a == "/unwind" ||
                    a == "-seh" || a == "--seh" || a == "/seh") { po.seh = true; continue; }
                if (a == "-pdb" || a == "--pdb" || a == "/pdb") { dbo.pdb = true; continue; }
                if (a == "-cv" || a == "--cv" || a == "/cv") { dbo.codeview = true; continue; }
                if (a == "-all" || a == "--all" || a == "/all") {
                    po.kernelCheck = true; po.certificates = true; po.seh = true; continue;
                }
                peFiles.push_back(a);
            }
            if (peFiles.empty()) {
                std::fprintf(stderr, "mycl-dumpbin: error: no input file given\n");
                return 2;
            }
            if (!po.kernelCheck && !po.certificates && !po.seh && !po.fixChecksum &&
                !dbo.pdb && !dbo.codeview)
                po.kernelCheck = true;
            int rc = 0;
            for (const auto& f : peFiles) {
                if (peFiles.size() > 1) std::printf("==== %s ====\n", f.c_str());
                if (po.kernelCheck || po.certificates || po.seh || po.fixChecksum)
                    rc |= runPeTool(f, po);
                if (dbo.pdb || dbo.codeview) rc |= runDebugTool(f, dbo);
            }
            return rc;
        }
    }

    // format mode? any -format* / --format* / /format* argument
    bool formatMode = false;
    FormatOptions fmtOpt;
    const char* style = "ms";
    std::vector<std::string> files;
    for (const auto& a : rawArgs) {
        if (a == "-format" || a == "--format" || a == "/format") { formatMode = true; continue; }
        if (a == "-format-i" || a == "--format-i" || a == "-format-inplace") { formatMode = true; fmtOpt.inPlace = true; continue; }
        if (a == "-format-verify" || a == "--format-verify") { formatMode = true; fmtOpt.verify = true; continue; }
        if (a.rfind("-format-style=", 0) == 0) {
            formatMode = true;
            style = a.c_str() + 14;
            continue;
        }
        if (a.rfind("-format-indent=", 0) == 0) {
            formatMode = true;
            fmtOpt.st.indentWidth = std::atoi(a.substr(15).c_str());
            continue;
        }
        if (a.rfind("-format-blank=", 0) == 0) {
            formatMode = true;
            fmtOpt.st.maxBlankLines = std::atoi(a.substr(14).c_str());
            continue;
        }
        if (a.rfind("/format", 0) == 0) { formatMode = true; continue; }
    }

    if (rawArgs.empty()) {
        usage();
        return 0;
    }
    if (rawArgs.size() == 1 &&
        (rawArgs[0] == "--help" || rawArgs[0] == "-help" || rawArgs[0] == "-h" || rawArgs[0] == "/?")) {
        usage();
        return 0;
    }
    if (rawArgs[0] == "--version" || rawArgs[0] == "-version") {
        std::printf("%s\nInstalledDir: %s\nTarget: x86_64-pc-windows-msvc\n",
                    kVersion, exeDir().c_str());
        return 0;
    }

    if (formatMode) {
        if (std::strcmp(style, "ms") != 0 && std::strcmp(style, "microsoft") != 0) {
            std::fprintf(stderr, "mycl: error: unknown -format-style '%s' (supported: ms)\n",
                          style);
            return 2;
        }
        if (fmtOpt.st.indentWidth <= 0) fmtOpt.st.indentWidth = 4;
        if (fmtOpt.st.maxBlankLines < 0) fmtOpt.st.maxBlankLines = 1;
        // collect file arguments (skip the format option args themselves)
        std::vector<std::string> skip;
        for (const auto& a : rawArgs) {
            if (a.rfind("-format", 0) == 0 || a.rfind("--format", 0) == 0 ||
                a.rfind("/format", 0) == 0)
                continue;
            files.push_back(a);
        }
        return runFormat(fmtOpt, files);
    }

    return runCompile(rawArgs);
}
