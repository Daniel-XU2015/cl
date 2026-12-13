// fuzz.cpp - grammar-flavoured random + directed adversarial cases for the
// formatter. Every case is run twice so format(format(x)) == format(x) is
// verified, and a budget inside the formatter guarantees termination.
#include "fuzz.h"
#include "formatter.h"
#include "robust.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

const char* kFragments[] = {
    "int x = 1;", "return x;", "if (x) { x++; }", "else { x--; }",
    "for (int i = 0; i < 10; ++i) {}", "while (x) --x;", "do { ++x; } while (x);",
    "class Foo { public: int a; };", "struct S { int b; };", "namespace n { }",
    "template <class T> T bigger(T a, T b) { return a > b ? a : b; }",
    "#include <cstdio>", "#include \"local.h\"", "#define X 1", "#pragma once",
    "// comment\n", "/* block */", "int* p = nullptr;", "delete p;",
    "int a[] = {1, 2, 3};", "switch (x) { case 1: break; default: break; }",
    "try { throw 1; } catch (int e) {}", "auto f = [](){ return 0; };",
    "std::vector<int> v;", "x = a < b && c > d;", "foo<bar<baz>>(1);",
    "#if defined(X)\n#endif", "using namespace std;", "extern \"C\" void g();",
    "   ", "\n\n", "enum E { A, B };", "u8\"utf8\"", "R\"tag(raw)tag\"",
    nullptr
};

const char* kBytes[] = {
    "<", ">", ">>", "<<", "{", "}", "(", ")", ";", ",", ":", "?", "=",
    "*", "&", "+", "-", "/", "#", "\\", "\"", "'", "0x", "1e", "::",
    "template", "class", "int", "return", "if", "else", "for", "while",
    "include", "define", "pragma", "new", "delete", "operator", "nullptr",
    "\xff", "\x80", "\xc0", "\xed\xa0\x80", "\xf4\x90\x80\x80",
    nullptr
};

std::string genRandom(robust::Rng& rng, size_t maxLen, bool byteMode) {
    size_t budget = 1 + rng.below((uint32_t)maxLen);
    std::string s;
    while (s.size() < budget) {
        uint32_t pick = rng.below(10);
        if (pick < 5) {
            for (int i = 0; kFragments[i]; ++i) {
                if ((uint32_t)i == rng.below(6)) { s += kFragments[i]; break; }
            }
        } else {
            // Raw-byte mode: include malformed UTF-8 to exercise graceful
            // rejection. Text mode: only ASCII tokens so the idempotency
            // property is actually exercised rather than short-circuited.
            int count = 0;
            for (int i = 0; kBytes[i]; ++i)
                if (byteMode || ((unsigned char)kBytes[i][0] < 0x80)) ++count;
            int target = (int)rng.below((uint32_t)count);
            for (int i = 0; kBytes[i]; ++i) {
                bool eligible = byteMode || ((unsigned char)kBytes[i][0] < 0x80);
                if (eligible && target-- == 0) { s += kBytes[i]; break; }
            }
        }
        if ((s.size() % 32) < 3) s += '\n';
    }
    return s;
}

// Directed cases from the brief. Each is intentionally adversarial.
std::vector<std::string> directedCases() {
    std::vector<std::string> v;
    v.push_back("#include \"missing.h\"\n#include <broken\nint x = ;\n"); // bad header
    v.push_back("#include \"self.h\"\n#include \"self.h\"\n"                // circular include
                "#include <self.h>\nint main(){return 0;}\n");
    v.push_back(std::string(1024 * 1024, 'A') + " = 1;\n");               // 1 MB token
    v.push_back("int a = 1; // \xff\xfe\x80\xc0\xaf\nint b = 2;\n");       // invalid UTF-8
    v.push_back(std::string(200000, '<'));                                 // quadratic trigger
    v.push_back(std::string(200000, '{'));                                 // deep nesting
    v.push_back("/* never closed " + std::string(100000, 'x'));            // unterminated comment
    v.push_back("\"unterminated string\n");                                // unterminated literal
    v.push_back("template <class T" + std::string(100000, '>') + "\n");    // template flood
    v.push_back("#define " + std::string(500000, 'X') + "\n");             // huge directive
    v.push_back(std::string("a>>") + std::string(50000, '<'));              // mixed angle flood
    v.push_back("R\"tag(no closer\n");                                     // broken raw string
    return v;
}

struct Outcome {
    std::string first;
    std::string error;
};

Outcome formatOnce(const std::string& src) {
    Outcome o;
    FormatStyle st;
    o.first = Formatter::format(src, st, o.error);
    return o;
}

void saveCase(const std::string& dir, const std::string& name,
              const std::string& data) {
    if (dir.empty()) return;
    std::string p = dir + "/" + name;
    FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) return;
    std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
}

} // namespace

static bool fuzzCheck(const std::string& src, const std::string& tag,
                      const std::string& saveDir, unsigned& checked,
                      unsigned& graceful, unsigned& idemFail) {
        ++checked;
        Outcome a = formatOnce(src);
        if (!a.error.empty()) { ++graceful; return true; } // hard error is OK
        Outcome b = formatOnce(a.first);
        if (!b.error.empty()) {
            std::fprintf(stderr, "FUZZ FAIL [%s]: second pass errored: %s\n",
                         tag.c_str(), b.error.c_str());
            saveCase(saveDir, tag + ".first", a.first);
            ++idemFail;
            return false;
        }
        if (b.first != a.first) {
            std::fprintf(stderr,
                "FUZZ FAIL [%s]: not idempotent (in=%u out1=%u out2=%u)\n",
                tag.c_str(), (unsigned)src.size(), (unsigned)a.first.size(),
                (unsigned)b.first.size());
            saveCase(saveDir, tag + ".input", src);
            saveCase(saveDir, tag + ".first", a.first);
            saveCase(saveDir, tag + ".second", b.first);
            ++idemFail;
            return false;
        }
        return true;
}

int runFuzz(const FuzzOptions& opt) {
    FormatStyle st;
    robust::Rng rng;
    rng.s_ = opt.seed ? opt.seed : (uint64_t)0x9E3779B97F4A7C15;
    unsigned checked = 0, graceful = 0, errors = 0, idemFail = 0;


    const auto directed = directedCases();
    for (size_t i = 0; i < directed.size(); ++i)
        fuzzCheck(directed[i], "directed-" + std::to_string(i), opt.saveDir, checked, graceful, idemFail);

    for (unsigned r = 0; r < opt.runs; ++r) {
        std::string src = genRandom(rng, opt.maxLen, (r % 2) == 0);
        if (!fuzzCheck(src, "rnd-" + std::to_string(r), opt.saveDir, checked, graceful, idemFail)) {
            if (opt.verbose)
                std::fprintf(stderr, "  seed=%llu run=%u\n",
                             (unsigned long long)opt.seed, r);
        }
    }

    std::printf("fuzz: seed=%llu runs=%u checked=%u graceful-errors=%u "
                "idempotency-failures=%u\n",
                (unsigned long long)opt.seed, opt.runs, checked, graceful, idemFail);
    (void)errors; (void)st;
    return idemFail == 0 ? 0 : 1;
}
