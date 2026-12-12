// bootstrap.cpp - self-hosting loop with functional fixed-point detection.
#include "bootstrap.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace {

std::string readFile(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return std::string();
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    std::fclose(f);
    return s;
}

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) --e;
    return s.substr(b, e - b);
}

// Reads just the three variables the self-build needs. Comments stripped.
bool readBuildVars(const std::string& path, std::string& src,
                   std::string& cflags, std::string& cc) {
    std::string text = readFile(path);
    if (text.empty()) return false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = trim(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));
        if (key == "SRC") src = val;
        else if (key == "CFLAGS") cflags = val;
        else if (key == "CC") cc = val;
    }
    return !src.empty();
}

std::string quote(const std::string& s) {
    if (s.empty()) return "\"\"";
    if (s.find(' ') == std::string::npos) return s;
    return "\"" + s + "\"";
}

std::string capture(const std::string& cmd) {
    FILE* p = _popen(cmd.c_str(), "rb");
    if (!p) return std::string();
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
    _pclose(p);
    return out;
}

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

// Runs a fixed probe suite against a candidate compiler and hashes the output.
// Errors are intentionally included: the suite is compared, not judged.
uint64_t fingerprint(const std::string& exe) {
    static const char* probes[] = {
        "--version",
        "-print-crt",
        "-format samples/messy.cpp",
        "-format samples/blank_comment.cpp",
        "-k C:/Windows/System32/ntoskrnl.exe",
        "-cer C:/Windows/System32/ntoskrnl.exe",
        "-dumpbin -all C:/Windows/System32/drivers/1394ohci.sys"
    };
    std::string all;
    for (const char* probe : probes)
        all += capture(quote(exe) + " " + probe);
    return fnv1a(all);
}

std::string selfPath() {
    char buf[2048];
    DWORD n = GetModuleFileNameA(nullptr, buf, sizeof buf - 1);
    buf[n] = 0;
    return std::string(buf);
}

} // namespace

int runBootstrap(const BootstrapOptions& opt) {
    std::string src, cflags, cc;
    if (!readBuildVars(opt.makefile, src, cflags, cc)) {
        std::fprintf(stderr, "mycl-bootstrap: cannot read SRC from %s\n",
                     opt.makefile.c_str());
        return 2;
    }
    std::string compiler = selfPath();
    std::printf("[bootstrap] makefile : %s\n", opt.makefile.c_str());
    std::printf("[bootstrap] sources  : %s\n", src.c_str());
    std::printf("[bootstrap] flags    : %s\n", cflags.empty() ? "(none)" : cflags.c_str());
    std::printf("[bootstrap] seed     : %s\n", compiler.c_str());

    uint64_t prev = 0;
    std::string lastExe;
    std::vector<std::string> generations;

    for (int gen = 1; gen <= opt.maxGenerations; ++gen) {
        std::string out = "mycl_g" + std::to_string(gen) + ".exe";
        std::string cmd = quote(compiler) + " " + cflags + " " + src + " -o " + out;
        std::printf("[bootstrap] generation %d -> %s\n", gen, out.c_str());
        if (opt.verbose) std::printf("[bootstrap]   %s\n", cmd.c_str());

        int rc = std::system(cmd.c_str());
        if (rc != 0) {
            std::fprintf(stderr, "mycl-bootstrap: generation %d failed (exit %d)\n",
                         gen, rc);
            return 1;
        }
        uint64_t h = fingerprint(out);
        std::printf("[bootstrap]   fingerprint = %016llx\n", (unsigned long long)h);

        generations.push_back(out);
        if (gen >= 2 && h == prev) {
            std::printf("[bootstrap] FIXED POINT at generation %d "
                        "(functional fingerprint unchanged)\n", gen);
            // Promote the fixed-point compiler to the well-known name.
            DeleteFileA("mycl_boot.exe");
            if (!CopyFileA(out.c_str(), "mycl_boot.exe", FALSE))
                std::fprintf(stderr, "mycl-bootstrap: warning: cannot promote %s\n",
                             out.c_str());
            else
                std::printf("[bootstrap] promoted %s -> mycl_boot.exe\n", out.c_str());
            if (!opt.keepAll) {
                for (size_t i = 0; i + 1 < generations.size(); ++i)
                    std::remove(generations[i].c_str());
            }
            return 0;
        }
        prev = h;
        lastExe = out;
        compiler = out;
    }

    std::fprintf(stderr,
        "mycl-bootstrap: no fixed point within %d generations (last: %s)\n",
        opt.maxGenerations, lastExe.c_str());
    return 1;
}
