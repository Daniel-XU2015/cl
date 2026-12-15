// native.cpp - mycl's default compilation pipeline.
// Source -> (Tokenizer) -> NFront parser/AST -> (X64 encoder) -> PE/COFF/asm.
// No external compiler, assembler or linker is invoked.
#include "native.h"

#include "nfront.h"
#include "pe.h"
#include "pegen.h"
#include "x64.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;


namespace {

bool readSource(const std::string& path, std::string& data, std::string& err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        err = "cannot read '" + path + "'";
        return false;
    }
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
    std::fclose(f);
    return true;
}

// Minimal local-header expansion for the native frontend. The tokenizer skips
// preprocessor directives, so structs declared in project headers (notably
// JobOptions) were invisible during self-hosting: their std::string members
// stayed null and every empty()/c_str() call degraded to a stub. We only expand
// quoted includes; angle-bracket system headers remain deliberately omitted.
static bool isWdkShimHeader(const std::string& name) {
    return name == "wdm.h" || name == "ntddk.h" || name == "ntifs.h" ||
           name == "wdmsec.h" || name == "ntstrsafe.h";
}

static bool isLocalWdkHeader(const std::string& name) {
    return name == "wdm.h" || name == "ntddk.h" || name == "ntifs.h";
}

static fs::path findLocalWdkHeader(const std::string& sourcePath,
                                   const std::vector<std::string>& includeDirs,
                                   const std::string& name) {
    std::error_code ec;
    fs::path beside = fs::path(sourcePath).parent_path() / name;
    if (fs::exists(beside, ec) && !ec) return beside;
    for (size_t i = 0; i < includeDirs.size(); ++i) {
        fs::path candidate = fs::path(includeDirs[i]) / name;
        if (fs::exists(candidate, ec) && !ec) return candidate;
    }
    fs::path here = fs::current_path(ec) / name;
    if (!ec && fs::exists(here)) return here;
    return fs::path();
}

static fs::path wdkShimPath(const std::string& sourcePath,
                            const std::vector<std::string>& includeDirs) {
    std::error_code ec;
    // The shim lives next to mycl's own sources; this works when mycl is run
    // from the repository root, which is how driver builds are invoked.
    fs::path here = fs::current_path(ec) / "src" / "mycl_wdk_shim.h";
    if (!ec && fs::exists(here)) return here;
    for (const auto& d : includeDirs) {
        fs::path candidate = fs::path(d) / "mycl_wdk_shim.h";
        if (fs::exists(candidate, ec) && !ec) return candidate;
    }
    fs::path beside = fs::path(sourcePath).parent_path() / "mycl_wdk_shim.h";
    if (fs::exists(beside, ec) && !ec) return beside;
    return fs::path();
}


// ---------------- minimal preprocessor ----------------
struct MacroDef {
    bool functionLike = false;
    std::vector<std::string> params;
    std::string body;
};
typedef std::map<std::string, MacroDef> MacroTable;

bool ppSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool ppIdentStart(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
bool ppIdentChar(char c) {
    return ppIdentStart(c) || (c >= '0' && c <= '9');
}
std::string ppTrim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && ppSpace(s[b])) ++b;
    while (e > b && ppSpace(s[e - 1])) --e;
    return s.substr(b, e - b);
}
std::string ppIdentAt(const std::string& s, size_t pos, size_t* end) {
    if (pos >= s.size() || !ppIdentStart(s[pos])) { if (end) *end = pos; return std::string(); }
    size_t e = pos + 1;
    while (e < s.size() && ppIdentChar(s[e])) ++e;
    if (end) *end = e;
    return s.substr(pos, e - pos);
}
void ppSkipSpaces(const std::string& s, size_t& pos) {
    while (pos < s.size() && ppSpace(s[pos])) ++pos;
}
std::string ppReplaceIdentifier(const std::string& s, const std::string& name,
                                const std::string& value) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (ppIdentStart(s[i])) {
            size_t e = i + 1;
            while (e < s.size() && ppIdentChar(s[e])) ++e;
            if (s.substr(i, e - i) == name) out += value;
            else out += s.substr(i, e - i);
            i = e;
        } else {
            out += s[i];
            ++i;
        }
    }
    return out;
}
std::string ppExpand(const std::string& text, MacroTable& macros, int depth) {
    if (depth > 12) return text;
    std::string out;
    size_t i = 0;
    char quote = 0;
    while (i < text.size()) {
        char c = text[i];
        if (quote) {
            out += c;
            if (c == quote && (i == 0 || text[i - 1] != '\\')) quote = 0;
            ++i;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; out += c; ++i; continue; }
        if (!ppIdentStart(c)) { out += c; ++i; continue; }
        size_t end = i;
        std::string name = ppIdentAt(text, i, &end);
        typename MacroTable::iterator it = macros.find(name);
        if (it == macros.end()) { out += name; i = end; continue; }
        MacroDef def = it->second;
        if (!def.functionLike) {
            out += ppExpand(def.body, macros, depth + 1);
            i = end;
            continue;
        }
        size_t j = end;
        ppSkipSpaces(text, j);
        if (j >= text.size() || text[j] != '(') { out += name; i = end; continue; }
        std::vector<std::string> args;
        std::string arg;
        int paren = 0;
        char aq = 0;
        size_t k = j + 1;
        for (; k < text.size(); ++k) {
            char ch = text[k];
            if (aq) {
                arg += ch;
                if (ch == aq && (k == 0 || text[k - 1] != '\\')) aq = 0;
                continue;
            }
            if (ch == '"' || ch == '\'') { aq = ch; arg += ch; continue; }
            if (ch == '(') { ++paren; arg += ch; continue; }
            if (ch == ')') {
                if (paren == 0) {
                    if (!arg.empty() || !args.empty()) args.push_back(arg);
                    break;
                }
                --paren;
                arg += ch;
                continue;
            }
            if (ch == ',' && paren == 0) { args.push_back(arg); arg.clear(); continue; }
            arg += ch;
        }
        std::string body = def.body;
        for (size_t a = 0; a < def.params.size() && a < args.size(); ++a)
            body = ppReplaceIdentifier(body, def.params[a], args[a]);
        out += ppExpand(body, macros, depth + 1);
        i = (k < text.size()) ? k + 1 : text.size();
    }
    return out;
}
std::string ppReplaceDefined(const std::string& s, MacroTable& macros) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        size_t d = s.find("defined", i);
        if (d == std::string::npos) { out += s.substr(i); break; }
        out += s.substr(i, d - i);
        size_t j = d + 7;
        ppSkipSpaces(s, j);
        bool parens = false;
        if (j < s.size() && s[j] == '(') { parens = true; ++j; ppSkipSpaces(s, j); }
        size_t end = j;
        std::string name = ppIdentAt(s, j, &end);
        if (name.empty()) { out += "defined"; i = d + 7; continue; }
        if (parens) { ppSkipSpaces(s, end); if (end < s.size() && s[end] == ')') ++end; }
        out += macros.find(name) != macros.end() ? "1" : "0";
        i = end;
    }
    return out;
}
std::string ppZeroUnknownIdents(const std::string& s) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (ppIdentStart(s[i])) {
            size_t e = i + 1;
            while (e < s.size() && ppIdentChar(s[e])) ++e;
            std::string name = s.substr(i, e - i);
            if (name == "true" || name == "TRUE") out += "1";
            else if (name == "false" || name == "FALSE") out += "0";
            else out += "0";
            i = e;
        } else { out += s[i]; ++i; }
    }
    return out;
}
long long ppEvalPrimary(const std::string& s, size_t& pos) {
    ppSkipSpaces(s, pos);
    if (pos >= s.size()) return 0;
    if (s[pos] == '(') {
        ++pos;
        long long v = ppEvalPrimary(s, pos);
        ppSkipSpaces(s, pos);
        if (pos < s.size() && s[pos] == ')') ++pos;
        return v;
    }
    if (s[pos] == '+' || s[pos] == '-' || s[pos] == '!') {
        char op = s[pos++];
        long long v = ppEvalPrimary(s, pos);
        return op == '-' ? -v : (op == '!' ? (v == 0 ? 1 : 0) : v);
    }
    if (s[pos] == '\'') {
        ++pos;
        long long v = 0;
        if (pos < s.size()) v = (unsigned char)s[pos++];
        if (pos < s.size() && s[pos] == '\'') ++pos;
        return v;
    }
    size_t e = pos;
    while (e < s.size() && ((s[e] >= '0' && s[e] <= '9') ||
                            (s[e] >= 'a' && s[e] <= 'f') ||
                            (s[e] >= 'A' && s[e] <= 'F') || s[e] == 'x')) ++e;
    if (e == pos) { ++pos; return 0; }
    std::string num = s.substr(pos, e - pos);
    pos = e;
    char* end = 0;
    return (long long)std::strtoull(num.c_str(), &end, 0);
}
long long ppEvalMul(const std::string& s, size_t& pos) {
    long long v = ppEvalPrimary(s, pos);
    for (;;) {
        ppSkipSpaces(s, pos);
        if (pos >= s.size()) return v;
        char op = s[pos];
        if (op != '*' && op != '/' && op != '%') return v;
        ++pos;
        long long r = ppEvalPrimary(s, pos);
        if (op == '*') v *= r;
        else if (op == '/') v = r ? v / r : 0;
        else v = r ? v % r : 0;
    }
}
long long ppEvalAdd(const std::string& s, size_t& pos) {
    long long v = ppEvalMul(s, pos);
    for (;;) {
        ppSkipSpaces(s, pos);
        if (pos >= s.size()) return v;
        char op = s[pos];
        if (op != '+' && op != '-') return v;
        ++pos;
        long long r = ppEvalMul(s, pos);
        v = (op == '+') ? v + r : v - r;
    }
}
long long ppEvalCmp(const std::string& s, size_t& pos) {
    long long v = ppEvalAdd(s, pos);
    for (;;) {
        ppSkipSpaces(s, pos);
        if (pos + 1 >= s.size()) return v;
        std::string op = s.substr(pos, 2);
        if (op != "==" && op != "!=" && op != "<=" && op != ">=" && op != "<" && op != ">") return v;
        if (op.size() == 2) pos += 2; else ++pos;
        long long r = ppEvalAdd(s, pos);
        if (op == "==") v = (v == r);
        else if (op == "!=") v = (v != r);
        else if (op == "<=") v = (v <= r);
        else if (op == ">=") v = (v >= r);
        else if (op == "<") v = (v < r);
        else v = (v > r);
    }
}
long long ppEvalExpr(const std::string& expr, MacroTable& macros) {
    std::string e = ppReplaceDefined(expr, macros);
    e = ppExpand(e, macros, 0);
    e = ppZeroUnknownIdents(e);
    // Basic && / || are handled without a full expression grammar.
    size_t orPos = e.find("||");
    if (orPos != std::string::npos) {
        size_t p1 = 0, p2 = orPos;
        return (ppEvalExpr(e.substr(p1, p2 - p1), macros) != 0 ||
                ppEvalExpr(e.substr(orPos + 2), macros) != 0) ? 1 : 0;
    }
    size_t andPos = e.find("&&");
    if (andPos != std::string::npos) {
        return (ppEvalExpr(e.substr(0, andPos), macros) != 0 &&
                ppEvalExpr(e.substr(andPos + 2), macros) != 0) ? 1 : 0;
    }
    size_t pos = 0;
    return ppEvalCmp(e, pos) != 0 ? 1 : 0;
}
struct PPCond {
    bool parentActive;
    bool active;
    bool taken;
};
bool ppDirectiveIs(const std::string& line, size_t q, const char* name) {
    size_t n = 0;
    while (name[n]) ++n;
    if (line.compare(q, n, name) != 0) return false;
    if (q + n >= line.size()) return true;
    return ppSpace(line[q + n]) || line[q + n] == '(';
}

bool expandIncludeFile(const std::string& path,
                       const std::vector<std::string>& includeDirs,
                       MacroTable& macros, std::set<std::string>& seen,
                       bool allowLocalHeaders, std::string& out, std::string& err) {
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(fs::path(path), ec);
    if (ec) canon = fs::path(path);
    if (!seen.insert(canon.u8string()).second) return true;

    std::string data;
    if (!readSource(path, data, err)) return false;
    std::istringstream in(data);
    std::string line;
    std::vector<PPCond> conds;
    bool active = true;
    while (std::getline(in, line)) {
        size_t p = line.find_first_not_of(" \t");
        if (p != std::string::npos && line[p] == '#') {
            size_t q = line.find_first_not_of(" \t", p + 1);
            if (q == std::string::npos) continue;
            if (ppDirectiveIs(line, q, "ifdef") || ppDirectiveIs(line, q, "ifndef")) {
                bool isIfDef = ppDirectiveIs(line, q, "ifdef");
                bool parent = active;
                bool take = false;
                if (parent) {
                    size_t r = q + (isIfDef ? 5 : 6);
                    ppSkipSpaces(line, r);
                    size_t end = r;
                    std::string name = ppIdentAt(line, r, &end);
                    bool defined = macros.find(name) != macros.end();
                    take = isIfDef ? defined : !defined;
                }
                PPCond c; c.parentActive = parent; c.active = parent && take; c.taken = c.active;
                conds.push_back(c);
                active = active && c.active;
                continue;
            }
            if (ppDirectiveIs(line, q, "if")) {
                bool parent = active;
                bool take = false;
                if (parent) take = ppEvalExpr(line.substr(q + 2), macros) != 0;
                PPCond c; c.parentActive = parent; c.active = parent && take; c.taken = c.active;
                conds.push_back(c);
                active = active && c.active;
                continue;
            }
            if (ppDirectiveIs(line, q, "elif")) {
                if (conds.empty()) { err = "unmatched #elif"; return false; }
                PPCond& c = conds[conds.size() - 1];
                bool take = false;
                if (c.parentActive && !c.taken)
                    take = ppEvalExpr(line.substr(q + 4), macros) != 0;
                c.active = c.parentActive && !c.taken && take;
                if (c.active) c.taken = true;
                active = c.active;
                for (size_t i = 0; i < conds.size(); ++i) active = active && conds[i].active;
                continue;
            }
            if (ppDirectiveIs(line, q, "else")) {
                if (conds.empty()) { err = "unmatched #else"; return false; }
                PPCond& c = conds[conds.size() - 1];
                c.active = c.parentActive && !c.taken;
                c.taken = true;
                active = c.active;
                for (size_t i = 0; i < conds.size(); ++i) active = active && conds[i].active;
                continue;
            }
            if (ppDirectiveIs(line, q, "endif")) {
                if (conds.empty()) { err = "unmatched #endif"; return false; }
                conds.pop_back();
                active = true;
                for (size_t i = 0; i < conds.size(); ++i) active = active && conds[i].active;
                continue;
            }
            if (!active) continue;
            if (ppDirectiveIs(line, q, "define")) {
                size_t r = q + 6;
                ppSkipSpaces(line, r);
                size_t end = r;
                std::string name = ppIdentAt(line, r, &end);
                if (name.empty()) continue;
                MacroDef def;
                if (end < line.size() && line[end] == '(') {
                    def.functionLike = true;
                    size_t k = end + 1;
                    while (k < line.size() && line[k] != ')') {
                        ppSkipSpaces(line, k);
                        size_t pe = k;
                        std::string param = ppIdentAt(line, k, &pe);
                        if (!param.empty()) { def.params.push_back(param); k = pe; }
                        if (k < line.size() && line[k] == ',') ++k;
                        else break;
                    }
                    ppSkipSpaces(line, k);
                    if (k < line.size() && line[k] == ')') ++k;
                    def.body = ppTrim(line.substr(k));
                } else {
                    def.body = ppTrim(line.substr(end));
                }
                macros[name] = def;
                continue;
            }
            if (ppDirectiveIs(line, q, "undef")) {
                size_t r = q + 5;
                ppSkipSpaces(line, r);
                size_t end = r;
                std::string name = ppIdentAt(line, r, &end);
                if (!name.empty()) macros.erase(name);
                continue;
            }
            if (ppDirectiveIs(line, q, "error")) {
                err = ppTrim(line.substr(q + 5));
                return false;
            }
            if (ppDirectiveIs(line, q, "include")) {
                size_t r = q + 7;
                ppSkipSpaces(line, r);
                if (r < line.size() && (line[r] == '"' || line[r] == '<')) {
                    char close = line[r] == '"' ? '"' : '>';
                    size_t e = line.find(close, r + 1);
                    if (e != std::string::npos) {
                        std::string name = line.substr(r + 1, e - r - 1);
                        fs::path hit;
                        if (isWdkShimHeader(name)) {
                            if (isLocalWdkHeader(name))
                                hit = findLocalWdkHeader(path, includeDirs, name);
                            if (hit.empty())
                                hit = wdkShimPath(path, includeDirs);
                            if (hit.empty()) {
                                err = "cannot find mycl WDK shim for '" + name + "'";
                                return false;
                            }
                        } else if ((name == "driver.h" || name == "native.h") ||
                                   (allowLocalHeaders && line[r] == '"')) {
                            auto tryPath = [&](const fs::path& candidate) {
                                if (!hit.empty()) return;
                                std::error_code cec;
                                if (fs::exists(candidate, cec) && !cec) hit = candidate;
                            };
                            tryPath(fs::path(path).parent_path() / name);
                            for (const auto& d : includeDirs) tryPath(fs::path(d) / name);
                        }
                        if (!hit.empty()) {
                            std::string expanded;
                            if (!expandIncludeFile(hit.u8string(), includeDirs,
                                                   macros, seen, allowLocalHeaders,
                                                   expanded, err))
                                return false;
                            out += expanded;
                            continue;
                        }
                    }
                }
                continue; // #pragma / #line and unknown directives are ignored.
            }
            continue;
        }
        if (!active) continue;
        out += ppExpand(line, macros, 0);
        out += '\n';
    }
    if (!conds.empty()) { err = "unterminated conditional directive"; return false; }
    return true;
}

bool hasSelfHostDefine(const std::vector<std::string>& defines) {
    for (size_t i = 0; i < defines.size(); ++i) {
        if (defines[i] == "MYCL_SELF_HOST" ||
            defines[i].rfind("MYCL_SELF_HOST=", 0) == 0) return true;
    }
    return false;
}

bool expandLocalIncludes(const std::string& path,
                         const std::vector<std::string>& includeDirs,
                         const std::vector<std::string>& defines,
                         const std::vector<std::string>& undefs,
                         bool allowLocalHeaders, std::string& out, std::string& err) {
    MacroTable macros;
    for (size_t i = 0; i < defines.size(); ++i) {
        const std::string& d = defines[i];
        size_t eq = d.find('=');
        MacroDef m;
        m.body = (eq == std::string::npos) ? "1" : d.substr(eq + 1);
        macros[d.substr(0, eq)] = m;
    }
    for (size_t i = 0; i < undefs.size(); ++i) macros.erase(undefs[i]);
    std::set<std::string> seen;
    return expandIncludeFile(path, includeDirs, macros, seen,
                             allowLocalHeaders, out, err);
}

bool writeTextOut(const std::string& out, const std::string& text, std::string& err) {
    if (out.empty()) {
        std::fwrite(text.data(), 1, text.size(), stdout);
        return true;
    }
    FILE* f = std::fopen(out.c_str(), "wb");
    if (!f) {
        err = "cannot open '" + out + "' for writing";
        return false;
    }
    size_t n = std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    if (n != text.size()) {
        err = "short write to '" + out + "'";
        return false;
    }
    return true;
}

void printSubset(const JobOptions& job) {
    // Machine consumers expect exactly one JSON object on stderr.
    if (job.diagnostics == "json" || job.diagnostics == "caret") return;
    std::fprintf(stderr,
        "mycl: note: the native front end implements a C/C++ subset; "
        "use -check to inspect supported syntax\n");
}

std::string asmListing(const std::vector<uint8_t>& code) {
    std::string s =
        "; mycl pure backend x64 listing\n"
        "BITS 64\n"
        "section .text\n"
        "global main\n"
        "main:\n";
    char line[96];
    for (size_t i = 0; i < code.size(); ++i) {
        if (i % 12 == 0) {
            if (i) s += '\n';
            std::snprintf(line, sizeof line, "    db ");
            s += line;
        } else {
            s += ',';
        }
        std::snprintf(line, sizeof line, "0x%02X", code[i]);
        s += line;
    }
    s += '\n';
    return s;
}

std::string defaultOut(const std::string& input, const std::string& ext) {
    return fs::path(input).replace_extension(ext).string();
}

DiagMode diagModeOf(const JobOptions& job) {
    if (job.diagnostics == "json") return DiagMode::Json;
    if (job.diagnostics == "plain") return DiagMode::Plain;
    return DiagMode::Caret;  // default: rich caret diagnostics
}

void formatFrontError(const JobOptions& job, const NFront& front,
                      const std::string& input, std::string& err) {
    const std::string raw = err;
    DiagResult d = front.diagnostic(diagModeOf(job), input);
    err = job.diagnostics == "json" ? d.json : d.message;
    if (err.empty())
        err = raw.empty() ? std::string("unknown front-end error") : raw;
}

// Prints a diagnostic. Front-end caret/JSON strings are already fully
// formatted (they include file/line/column), so emit them verbatim.
void emitDiag(const JobOptions& job, const std::string& input,
              const std::string& err, bool frontDiag) {
    if (frontDiag && diagModeOf(job) != DiagMode::Plain) {
        std::fprintf(stderr, "%s\n", err.c_str());
    } else if (!input.empty()) {
        std::fprintf(stderr, "mycl: error: %s: %s\n", input.c_str(), err.c_str());
    } else {
        std::fprintf(stderr, "mycl: error: %s\n", err.c_str());
    }
}

// Compiles one source into an unlinked relocatable object (raw .text plus
// relocations, labels, .rdata and imports). This is the -c path and is also
// reused by the multi-TU link pipeline.
bool compileToObject(const std::string& input, const JobOptions& job,
                     ObjImage& obj, std::string& err) {
    std::string src;
    if (!expandLocalIncludes(input, job.includes, job.defines, job.undefs,
                        !hasSelfHostDefine(job.defines), src, err)) return false;
    NFront front;
    if (!front.parse(src, err, false)) { formatFrontError(job, front, input, err); printSubset(job); return false; }
    X64 as;
    if (!front.emit(as, err)) { formatFrontError(job, front, input, err); return false; }

    obj.code = as.code();
    obj.rdata = front.rdata();
    obj.dataLabels = front.dataLabels();
    obj.dataFixups = front.dataFixups();
    obj.sehFunctions = front.sehFunctions();
    for (const auto& r : as.relocations())
        obj.relocs.push_back({ (uint32_t)r.offset, r.addend, r.label });
    for (const auto& kv : as.labels())
        obj.labels.push_back({ kv.first, (uint32_t)kv.second });
    if (front.usesHeap()) {
        obj.imports.push_back({ "KERNEL32.dll", "GetProcessHeap", "__iat_GetProcessHeap" });
        obj.imports.push_back({ "KERNEL32.dll", "HeapAlloc", "__iat_HeapAlloc" });
        obj.imports.push_back({ "KERNEL32.dll", "HeapFree", "__iat_HeapFree" });
    }
    if (job.driverMode) {
        for (size_t i = 0; i < obj.imports.size(); ++i) {
            if (!obj.imports[i].dll.empty() &&
                !isKernelModeImportDll(obj.imports[i].dll)) {
                err = "driver safety: user-mode import '" + obj.imports[i].name +
                      "' from '" + obj.imports[i].dll + "' would crash the kernel";
                return false;
            }
        }
    }
    return true;
}

int compileOne(const std::string& input, const JobOptions& job, std::string& err) {
    std::string src;
    if (!expandLocalIncludes(input, job.includes, job.defines, job.undefs,
                        !hasSelfHostDefine(job.defines), src, err)) return 2;

    if (job.preprocess) {
        std::fprintf(stderr, "mycl: note: -E emits the current source text; no external preprocessor\n");
        if (!writeTextOut(job.output, src, err)) return 2;
        if (!job.output.empty())
            std::printf("mycl: %s -> %s (preprocessed)\n", input.c_str(), job.output.c_str());
        return 0;
    }

    NFront front;
    // Only a final executable link requires main(). Library TUs (/c), syntax
    // checks (/Zs), analysis (/analyze) and DLL builds (/LD) may have no main.
    const bool requireEntry = !job.compileOnly && !job.syntaxOnly &&
                              !job.checkOnly && !job.dllMode && !job.shared;
    if (!front.parse(src, err, requireEntry)) {
        formatFrontError(job, front, input, err);
        printSubset(job);
        return 2;
    }
    if (job.syntaxOnly || job.checkOnly) {
        std::printf("mycl: syntax OK: %s\n", input.c_str());
        return 0;
    }

    X64 as;
    if (!front.emit(as, err)) { formatFrontError(job, front, input, err); return 2; }

    // Static data lives in .rdata, while X64 relocations are calculated as
    // label - (codeOffset + 4). Bind data labels with the .rdata/.text RVA
    // delta before linking so RIP-relative references resolve correctly.
    std::vector<uint8_t> rdata = front.rdata();
    std::vector<std::pair<std::string, uint64_t>> peLabels;
    std::vector<ImportSymbol> imports;
    if (front.usesHeap()) {
        imports.push_back({ "KERNEL32.dll", "GetProcessHeap", "__iat_GetProcessHeap" });
        imports.push_back({ "KERNEL32.dll", "HeapAlloc", "__iat_HeapAlloc" });
        imports.push_back({ "KERNEL32.dll", "HeapFree", "__iat_HeapFree" });
    }
    // __try/__except needs the language-specific exception handler. x64 SEH
    // resolves it through UNWIND_INFO, so import it and let the PE builder
    // store its IAT slot RVA in .xdata. Kernel mode uses ntoskrnl, user mode
    // resolves the same export from msvcrt.dll.
    bool hasSeh = front.hasSeh();
    if (hasSeh)
        imports.push_back(job.driverMode
            ? ImportSymbol{ "ntoskrnl.exe", "__C_specific_handler", "__iat_C_specific_handler" }
            : ImportSymbol{ "msvcrt.dll", "__C_specific_handler", "__iat_C_specific_handler" });
    PeLayout layout = computePeLayout(as.pos(), imports, rdata.size());
    uint32_t rdataDelta = layout.rdataRVA - layout.textRVA;
    for (const auto& kv : front.dataLabels()) {
        peLabels.push_back({ kv.first, kv.second });
        as.bind(kv.first, (size_t)kv.second + layout.rdataUserBase + rdataDelta);
    }
    // IAT offsets are already absolute within .rdata (they precede user data),
    // so unlike user data labels they must NOT be shifted by rdataUserBase.
    for (const auto& kv : layout.iatOffsets)
        as.bind(kv.first, (size_t)kv.second + rdataDelta);
    std::vector<uint8_t> code = as.link();

    if (job.assembleOnly) {
        std::string out = job.output.empty() ? defaultOut(input, ".asm") : job.output;
        if (!writeTextOut(out, asmListing(code), err)) return 2;
        std::printf("mycl: %s -> %s (%zu code bytes; pure backend listing)\n",
                    input.c_str(), out.c_str(), code.size());
        return 0;
    }

    if (job.compileOnly) {
        // Emit the relocatable object used by the pure multi-TU linker.
        ObjImage obj;
        if (!compileToObject(input, job, obj, err)) return 2;
        obj.imports = imports;
        std::string out = job.output.empty() ? defaultOut(input, ".obj") : job.output;
        if (!writeRelocatableObject(out, obj, err)) return 2;
        std::printf("mycl: %s -> %s (%zu code bytes; relocatable object)\n",
                    input.c_str(), out.c_str(), obj.code.size());
        return 0;
    }

    PeBuildOptions po;
    // WDM/KMDF drivers require IMAGE_SUBSYSTEM_NATIVE (1). Subsystem 8 is
    // IMAGE_SUBSYSTEM_NATIVE_WINDOWS (EFI/early-boot) and fails kernel load
    // with STATUS_INSUFFICIENT_RESOURCES (sc start error 1450).
    po.subsystem = job.driverMode ? 1 : (job.guiSubsystem ? 2 : 3);
    // Kernel drivers live in the system image region (0x1C0000000), not the
    // user-mode 0x140000000 base. Using a user base makes the kernel loader
    // reject the image with STATUS_INSUFFICIENT_RESOURCES.
    if (job.driverMode) po.imageBase = (uint64_t)0x1C0000000;
    po.entryLabel = job.driverMode ? "DriverEntry" : "main";
    po.entryRVA = 0x1000;
    po.dll = job.dllMode || job.shared;
    po.computeChecksum = true;

    std::vector<uint8_t> image;
    po.imports = imports;
    if (hasSeh) po.sehFunctions = front.sehFunctions();
    if (!buildPeImage(code, peLabels, rdata, front.dataFixups(), po, image, err)) return 2;
    std::string out = job.output.empty() ? defaultOut(input, ".exe") : job.output;
    if (!writeFileBytes(out, image, err)) return 2;
    std::printf("mycl: %s -> %s (%zu bytes code, %zu bytes PE; pure backend)\n",
                input.c_str(), out.c_str(), code.size(), image.size());
    return 0;
}

} // namespace

static bool isObjectInput(const std::string& p) {
    return p.size() >= 4 && p.compare(p.size() - 4, 4, ".obj") == 0;
}

static bool isLibraryInput(const std::string& p) {
    return p.size() >= 4 && p.compare(p.size() - 4, 4, ".lib") == 0;
}

int runNativeBuild(const JobOptions& job) {
    if (job.dryRun) {
        for (const auto& input : job.inputs) {
            std::string ext = job.compileOnly ? ".obj" :
                              job.assembleOnly ? ".asm" :
                              (job.syntaxOnly || job.checkOnly) ? "" : ".exe";
            std::string out = job.output.empty() ? (ext.empty() ? std::string() : defaultOut(input, ext))
                                                 : job.output;
            std::printf("mycl: dry-run pure backend: %s -> %s\n", input.c_str(),
                        out.empty() ? "(no output)" : out.c_str());
        }
        return 0;
    }
    if (job.inputs.empty()) {
        std::fprintf(stderr, "mycl: error: no input files\n");
        return 2;
    }
    // All linked executables go through the relocatable-object path. That
    // keeps single-TU and multi-TU builds identical, and lets the linker
    // generate import thunks for CRT/Win32 calls instead of leaving them as
    // unresolved rel32 targets. Prebuilt .obj inputs are read as-is.
    if (!job.compileOnly && !job.assembleOnly && !job.preprocess &&
        !job.syntaxOnly && !job.checkOnly) {
        std::vector<ObjImage> objs;
        size_t inputCount = job.inputs.size();
        for (size_t inputIdx = 0; inputIdx < inputCount; ++inputIdx) {
            std::string input = job.inputs[inputIdx];
            std::string err;
            ObjImage obj;
            if (isLibraryInput(input)) {
                std::vector<ObjImage> members;
                if (!readLibrary(input, members, err)) {
                    emitDiag(job, input, err, true);
                    return 2;
                }
                for (size_t m = 0; m < members.size(); ++m) {
                    if (job.driverMode) {
                        for (size_t k = 0; k < members[m].imports.size(); ++k) {
                            if (!isKernelModeImportDll(members[m].imports[k].dll)) {
                                std::fprintf(stderr,
                                             "mycl: driver safety: library '%s' imports "
                                             "user-mode DLL '%s'\n",
                                             input.c_str(),
                                             members[m].imports[k].dll.c_str());
                                return 2;
                            }
                        }
                    }
                    objs.push_back(std::move(members[m]));
                }
                continue;
            }
            if (isObjectInput(input)) {
                if (!readRelocatableObject(input, obj, err)) {
                    emitDiag(job, input, err, true);
                    return 2;
                }
            } else {
                if (!compileToObject(input, job, obj, err)) {
                    emitDiag(job, input, err, true);
                    return 2;
                }
            }
            // A kernel image that imports user-mode DLLs will crash on load.
            // Catch it before emitting the .sys so the build fails loudly.
            if (job.driverMode) {
                for (size_t k = 0; k < obj.imports.size(); ++k) {
                    if (obj.imports[k].dll.empty()) continue;
                    if (!isKernelModeImportDll(obj.imports[k].dll)) {
                        std::fprintf(stderr,
                                     "mycl: driver safety: '%s' imports user-mode DLL "
                                     "'%s' (%s); this would crash the kernel\n",
                                     input.c_str(), obj.imports[k].name.c_str(),
                                     obj.imports[k].dll.c_str());
                        return 2;
                    }
                }
            }
            objs.push_back(std::move(obj));
        }
        PeBuildOptions po;
    // WDM/KMDF drivers require IMAGE_SUBSYSTEM_NATIVE (1). Subsystem 8 is
    // IMAGE_SUBSYSTEM_NATIVE_WINDOWS (EFI/early-boot) and fails kernel load
    // with STATUS_INSUFFICIENT_RESOURCES (sc start error 1450).
    po.subsystem = job.driverMode ? 1 : (job.guiSubsystem ? 2 : 3);
    if (job.driverMode) po.imageBase = (uint64_t)0x1C0000000;  // kernel image region
    po.entryLabel = job.driverMode ? "DriverEntry" : "main";
        po.entryRVA = 0x1000;
        po.dll = job.dllMode || job.shared;
        po.computeChecksum = true;
        std::vector<uint8_t> image;
        std::string err;
        if (!linkImages(objs, po, image, err)) {
            std::fprintf(stderr, "mycl: link error: %s\n", err.c_str());
            return 2;
        }
        std::string defaultExe = job.driverMode ? "a.sys" : "a.exe";
        if (job.inputs.size() == 1 && !isObjectInput(job.inputs[0]))
            defaultExe = defaultOut(job.inputs[0], job.driverMode ? ".sys" : ".exe");
        std::string out = job.output.empty() ? defaultExe : job.output;
        if (!writeFileBytes(out, image, err)) {
            std::fprintf(stderr, "mycl: error: %s\n", err.c_str());
            return 2;
        }
        std::printf("mycl: linked %zu translation units -> %s (%zu bytes; pure backend)\n",
                    objs.size(), out.c_str(), image.size());
        return 0;
    }

    int rc = 0;
    for (const auto& input : job.inputs) {
        std::string err;
        int one = compileOne(input, job, err);
        if (!err.empty())
            emitDiag(job, input, err, true);
        rc |= one;
    }
    return rc;
}
