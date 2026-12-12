// make.cpp - small nmake-like build tool for mycl -make
//
// Supported subset:
//   VAR = value               variable definition (expanded with $(VAR))
//   target: dep1 dep2         rule; tab-indented lines are recipes
//   # comment                 comments (outside recipes)
//   .PHONY: target            phony targets
//   @cmd                      suppress echo for that recipe line
//   -cmd                      ignore errors for that recipe line
// Incremental rebuild via filesystem timestamps.
#include "make.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {

struct Rule {
    std::string target;
    std::vector<std::string> deps;
    std::vector<std::string> recipe;
    bool phony = false;
};

struct MakefileData {
    std::map<std::string, std::string> vars;
    std::vector<Rule> rules;
};

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string expand(const std::string& s, const std::map<std::string, std::string>& vars) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '(') {
            size_t close = s.find(')', i + 2);
            if (close != std::string::npos) {
                std::string name = s.substr(i + 2, close - i - 2);
                auto it = vars.find(name);
                out += (it == vars.end()) ? std::string() : it->second;
                i = close + 1;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

std::vector<std::string> splitWords(const std::string& s) {
    std::istringstream iss(s);
    std::vector<std::string> v;
    std::string w;
    while (iss >> w) v.push_back(w);
    return v;
}

bool parseMakefile(const std::string& path, MakefileData& data, std::string& err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { err = "cannot open makefile '" + path + "'"; return false; }
    std::string content;
    char buf[8192]; size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) content.append(buf, n);
    std::fclose(f);

    // logical lines (join backslash continuations, strip CR)
    std::vector<std::string> lines;
    std::string cur;
    bool cont = false;
    for (size_t i = 0; i < content.size(); ++i) {
        char c = content[i];
        if (c == '\r') continue;
        if (c == '\n') {
            if (cont) { cur += ' '; cont = false; continue; }
            lines.push_back(cur); cur.clear();
            continue;
        }
        cur += c;
        if (c == '\\' && i + 1 < content.size() && content[i + 1] == '\n') cont = true;
    }
    if (!cur.empty()) lines.push_back(cur);

    long long currentRule = -1; // index into data.rules
    for (const std::string& raw : lines) {
        // recipe line (tab-indented) belongs to the previous rule
        if (!raw.empty() && raw[0] == '\t') {
            std::string cmd = raw.substr(1);
            if (!cmd.empty()) {
                if (currentRule >= 0) data.rules[(size_t)currentRule].recipe.push_back(cmd);
                else { err = "recipe line without a rule"; return false; }
            }
            continue;
        }
        std::string line = trim(raw);
        if (line.empty() || line[0] == '#') continue;
        currentRule = -1;

        size_t eq = line.find('=');
        size_t colon = line.find(':');
        if (eq != std::string::npos && (colon == std::string::npos || eq < colon)) {
            std::string name = trim(line.substr(0, eq));
            std::string value = trim(line.substr(eq + 1));
            // strip trailing inline comment for variable values
            size_t h = value.find('#');
            if (h != std::string::npos) value = trim(value.substr(0, h));
            data.vars[name] = expand(value, data.vars);
            continue;
        }
        if (colon == std::string::npos) continue;
        std::string lhs = expand(trim(line.substr(0, colon)), data.vars);
        std::string rhs = expand(trim(line.substr(colon + 1)), data.vars);
        // inline comment in dep list
        size_t h = rhs.find('#');
        if (h != std::string::npos) rhs = trim(rhs.substr(0, h));

        if (lhs == ".PHONY") {
            for (const auto& t : splitWords(rhs)) {
                Rule r; r.target = t; r.phony = true;
                data.rules.push_back(r);
            }
            continue;
        }
        // allow multiple targets on one rule line
        std::vector<std::string> tgts = splitWords(lhs);
        for (const auto& t : tgts) {
            Rule r;
            r.target = t;
            r.deps = splitWords(rhs);
            data.rules.push_back(r);
        }
        currentRule = (long long)data.rules.size() - 1; // recipe attaches to last target
    }
    return true;
}

const Rule* findRule(const MakefileData& data, const std::string& target) {
    const Rule* fallback = nullptr;
    for (const auto& r : data.rules) {
        if (r.target != target) continue;
        // prefer the real rule over a bare `.PHONY:` marker
        if (!r.deps.empty() || !r.recipe.empty()) return &r;
        if (!fallback) fallback = &r;
    }
    return fallback;
}

long long mtime(const std::string& path) {
    std::error_code ec;
    auto t = fs::last_write_time(fs::path(path), ec);
    if (ec) return -1;
    return (long long)t.time_since_epoch().count();
}

bool isPhony(const MakefileData& data, const std::string& target) {
    const Rule* r = findRule(data, target);
    return r && r->phony;
}

enum class BuildResult { UpToDate, Rebuilt, MissingRule, Failed };

struct BuildContext {
    const MakefileData& data;
    const MakeOptions& opt;
    std::set<std::string> visiting;
    std::set<std::string> built;
};

BuildResult buildTarget(BuildContext& ctx, const std::string& target) {
    const Rule* rule = findRule(ctx.data, target);
    if (!rule) {
        // no rule but file exists -> treat as source, up to date
        if (mtime(target) >= 0) return BuildResult::UpToDate;
        std::fprintf(stderr, "mycl-make: *** No rule to make target '%s'.\n", target.c_str());
        return BuildResult::MissingRule;
    }
    if (ctx.visiting.count(target)) {
        std::fprintf(stderr, "mycl-make: *** Circular dependency dropped for '%s'.\n",
                     target.c_str());
        return BuildResult::Failed;
    }
    ctx.visiting.insert(target);

    long long targetTime = rule->phony ? -1 : mtime(target);
    bool needRebuild = rule->phony || targetTime < 0;

    for (const auto& dep : rule->deps) {
        BuildResult dr = buildTarget(ctx, dep);
        if (dr == BuildResult::Failed || dr == BuildResult::MissingRule)
            return dr;
        if (isPhony(ctx.data, dep)) needRebuild = true;
        else {
            long long dt = mtime(dep);
            if (dt > targetTime) needRebuild = true;
        }
    }

    if (!needRebuild) {
        if (!ctx.opt.quiet)
            std::printf("mycl-make: '%s' is up to date.\n", target.c_str());
        ctx.visiting.erase(target);
        return BuildResult::UpToDate;
    }

    bool anyFailed = false;
    for (const std::string& rc : rule->recipe) {
        std::string cmd = expand(rc, ctx.data.vars); // expand make variables in recipes
        bool ignoreError = false;
        bool noEcho = ctx.opt.quiet;
        if (!cmd.empty() && cmd[0] == '-') { ignoreError = true; cmd = cmd.substr(1); }
        if (!cmd.empty() && cmd[0] == '@') { noEcho = true; cmd = cmd.substr(1); }
        if (!noEcho || ctx.opt.verbose) std::printf("%s\n", cmd.c_str());
        if (ctx.opt.dryRun) continue;

        // Execute via the shell (recipes may contain redirection etc.)
        int status = std::system(cmd.c_str());
        if (status != 0 && !ignoreError) {
            std::fprintf(stderr, "mycl-make: *** [%s] Error %d\n", target.c_str(), status);
            anyFailed = true;
            break;
        }
    }
    if (!anyFailed) ctx.built.insert(target);
    ctx.visiting.erase(target);
    return anyFailed ? BuildResult::Failed : BuildResult::Rebuilt;
}

} // namespace

int runMake(const MakeOptions& opt) {
    MakefileData data;
    std::string err;
    if (!parseMakefile(opt.makefile, data, err)) {
        std::fprintf(stderr, "mycl-make: %s\n", err.c_str());
        return 2;
    }
    std::vector<std::string> goals = opt.targets;
    if (goals.empty()) {
        // first non-special rule target is the default goal
        for (const auto& r : data.rules) {
            if (r.target.rfind(".", 0) == 0) continue;
            goals.push_back(r.target);
            break;
        }
    }
    if (goals.empty()) {
        std::fprintf(stderr, "mycl-make: no targets\n");
        return 2;
    }
    BuildContext ctx{data, opt, {}, {}};
    for (const auto& g : goals) {
        BuildResult r = buildTarget(ctx, g);
        if (r == BuildResult::Failed || r == BuildResult::MissingRule) return 2;
    }
    return 0;
}
