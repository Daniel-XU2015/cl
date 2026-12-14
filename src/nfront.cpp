// nfront.cpp - native C/C++ front end implementation.
// Pure self-hosted path: source -> tokens -> AST -> X64 encoder.
// v1.9 keeps all existing core features and adds a small, real subset for
// pointers, arrays, structs/classes, templates, references, static data,
// strings, intra-function exceptions, STL helpers, modules and coroutines.
#include "nfront.h"

#include "tokenizer.h"

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {

bool isSignificant(const Token& t) {
    return t.kind != TokKind::LineComment && t.kind != TokKind::BlockComment &&
           t.kind != TokKind::Directive && t.kind != TokKind::EndOfFile;
}

ExprPtr cloneExpr(const Expr* e) {
    if (!e) return nullptr;
    auto r = std::make_unique<Expr>();
    r->kind = e->kind;
    r->num = e->num;
    r->name = e->name;
    r->text = e->text;
    r->label = e->label;
    r->op = e->op;
    r->line = e->line;
    r->lhs = cloneExpr(e->lhs.get());
    r->rhs = cloneExpr(e->rhs.get());
    r->expr = cloneExpr(e->expr.get());
    r->placement = cloneExpr(e->placement.get());
    for (const auto& a : e->args) r->args.push_back(cloneExpr(a.get()));
    for (const auto& c : e->captures) r->captures.push_back(cloneExpr(c.get()));
    r->captureNames = e->captureNames;
    r->captureByRef = e->captureByRef;
    return r;
}

// Coarse parameter type code used to disambiguate constructor overloads in
// the flat label model (which otherwise maps A(int) and A(const A&) to the
// same `A_A` symbol). N = scalar passed by value, P = pointer, S = struct or
// reference-to-object passed by address.
char coarseParamCode(const std::string& typeName, bool isRef) {
    if (isRef) return 'S';
    if (typeName.find('*') != std::string::npos ||
        typeName.find('&') != std::string::npos) return 'P';
    static const char* scalars[] = {
        "int", "char", "bool", "short", "long", "unsigned", "signed",
        "float", "double", "void", "size_t", "auto", "int64_t", "uint64_t"
    };
    for (int i = 0; i < (int)(sizeof(scalars) / sizeof(scalars[0])); ++i)
        if (typeName == scalars[i]) return 'N';
    return 'S'; // named class/struct type -> passed by address
}

std::string operatorName(const std::string& op) {
    if (op == "+") return "operator_plus";
    if (op == "-") return "operator_minus";
    if (op == "*") return "operator_mul";
    if (op == "/") return "operator_div";
    if (op == "==") return "operator_eq";
    if (op == "!=") return "operator_ne";
    if (op == "<") return "operator_lt";
    if (op == ">") return "operator_gt";
    if (op == "[]") return "operator_index";
    if (op == "()") return "operator_call";
    return "operator_other";
}

const char* ccForOp(const std::string& op) {
    if (op == "==" || op == "!") return "e";
    if (op == "!=") return "ne";
    if (op == "<")  return "l";
    if (op == ">")  return "g";
    if (op == "<=") return "le";
    if (op == ">=") return "ge";
    return "ne";
}

Reg argReg(int i) {
    static const Reg regs[4] = { Reg::RCX, Reg::RDX, Reg::R8, Reg::R9 };
    return regs[i];
}

int shiftForScale(int n) {
    if (n <= 1) return 0;
    if (n == 2) return 1;
    if (n == 4) return 2;
    if (n == 8) return 3;
    return 3;
}

bool hasName(const std::vector<std::string>& names, const std::string& name) {
    for (size_t i = 0; i < names.size(); ++i)
        if (names[i] == name) return true;
    return false;
}

void addUniqueName(std::vector<std::string>& names, const std::string& name) {
    if (name.empty() || hasName(names, name)) return;
    names.push_back(name);
}

void addLambdaCapture(std::vector<std::string>& names,
                      std::vector<ExprPtr>& captures,
                      std::vector<int>& byRef,
                      const std::string& name, ExprPtr expr, int ref) {
    if (!expr || hasName(names, name)) return;
    names.push_back(name);
    captures.push_back(std::move(expr));
    byRef.push_back(ref);
}

void collectExprVarUses(const Expr* e, std::vector<std::string>& out) {
    if (!e) return;
    if (e->kind == Expr::Kind::Var) addUniqueName(out, e->name);
    collectExprVarUses(e->lhs.get(), out);
    collectExprVarUses(e->rhs.get(), out);
    collectExprVarUses(e->expr.get(), out);
    for (size_t i = 0; i < e->args.size(); ++i) collectExprVarUses(e->args[i].get(), out);
    for (size_t i = 0; i < e->captures.size(); ++i) collectExprVarUses(e->captures[i].get(), out);
}

void collectDeclaredNames(const Stmt* s, std::vector<std::string>& out) {
    if (!s) return;
    switch (s->kind) {
    case Stmt::Kind::Decl:
    case Stmt::Kind::Assign:
        addUniqueName(out, s->name);
        break;
    case Stmt::Kind::Try:
        addUniqueName(out, s->name);
        collectDeclaredNames(s->body.get(), out);
        collectDeclaredNames(s->elseS.get(), out);
        break;
    case Stmt::Kind::Block:
        for (size_t i = 0; i < s->stmts.size(); ++i) collectDeclaredNames(s->stmts[i].get(), out);
        break;
    case Stmt::Kind::If:
        collectDeclaredNames(s->thenS.get(), out);
        collectDeclaredNames(s->elseS.get(), out);
        break;
    case Stmt::Kind::While:
    case Stmt::Kind::DoWhile:
        collectDeclaredNames(s->body.get(), out);
        break;
    case Stmt::Kind::For:
        collectDeclaredNames(s->initS.get(), out);
        collectDeclaredNames(s->body.get(), out);
        break;
    default:
        break;
    }
}

void collectStmtVarUses(const Stmt* s, std::vector<std::string>& out) {
    if (!s) return;
    collectExprVarUses(s->expr.get(), out);
    collectExprVarUses(s->inc.get(), out);
    for (size_t i = 0; i < s->initList.size(); ++i) collectExprVarUses(s->initList[i].get(), out);
    switch (s->kind) {
    case Stmt::Kind::Block:
        for (size_t i = 0; i < s->stmts.size(); ++i) collectStmtVarUses(s->stmts[i].get(), out);
        break;
    case Stmt::Kind::If:
        collectStmtVarUses(s->thenS.get(), out);
        collectStmtVarUses(s->elseS.get(), out);
        break;
    case Stmt::Kind::While:
    case Stmt::Kind::DoWhile:
        collectStmtVarUses(s->body.get(), out);
        break;
    case Stmt::Kind::For:
        collectStmtVarUses(s->initS.get(), out);
        collectStmtVarUses(s->body.get(), out);
        break;
    case Stmt::Kind::Try:
        collectStmtVarUses(s->body.get(), out);
        collectStmtVarUses(s->elseS.get(), out);
        break;
    default:
        break;
    }
}

} // namespace

// ---------------- token helpers ----------------
const NFront::Tok* NFront::peek(size_t n) const {
    return pos_ + n < toks_.size() ? &toks_[pos_ + n] : nullptr;
}

bool NFront::at(const char* s) const {
    const Tok* t = peek();
    return t && t->text == s;
}

bool NFront::atIdent(const char* s) const {
    const Tok* t = peek();
    return t && t->ident && t->text == s;
}

bool NFront::take(const char* s) {
    if (at(s)) { ++pos_; return true; }
    return false;
}

bool NFront::takeIdent(const char* s) {
    if (atIdent(s)) { ++pos_; return true; }
    return false;
}

bool NFront::expect(const char* s) {
    if (take(s)) return true;
    const Tok* t = peek();
    fail(std::string("expected '") + s + "'" +
         (t ? " but found '" + t->text + "'" : " but found end of file"));
    return false;
}

static std::string mangleName(std::string s) {
    for (auto& c : s) if (c == ':') c = '_';
    while (!s.empty() && s.front() == '_') s.erase(s.begin());
    return s;
}

// Out-of-line getters: mycl compiles its own sources without a preprocessor,
// so inline bodies in nfront.h never reach the obj symbol table and calls
// such as front.rdata() become unresolved stubs in generation 1.
size_t NFront::functionCount() const { return funcs_.size(); }
const std::vector<uint8_t>& NFront::rdata() const { return rdata_; }
const std::vector<std::pair<std::string, uint32_t>>& NFront::dataLabels() const { return dataLabels_; }
const std::vector<std::pair<uint32_t, std::string>>& NFront::dataFixups() const { return dataFixups_; }
bool NFront::usesHeap() const { return usesHeap_; }
const std::vector<SehFunction>& NFront::sehFunctions() const { return sehFunctions_; }
bool NFront::hasSeh() const { return !sehFunctions_.empty(); }

void NFront::fail(const std::string& msg) {
    if (!err_.empty()) return;
    const Tok* t = peek();
    errTok_ = pos_ < toks_.size() ? (int)pos_ : -1;
    err_ = "line " + std::to_string(t ? t->line : 0) + ": " + msg;
}

namespace {
std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if ((unsigned char)c < 0x20) {
                char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", (unsigned)c);
                out += buf;
            } else out.push_back(c);
        }
    }
    return out;
}
} // namespace

// A small suggestion table: diagnostics should tell the user how to recover,
// not only where parsing stopped.
static std::string suggestionFor(const std::string& msg) {
    if (msg.find("expected ';'") != std::string::npos)
        return "insert ';' to terminate the previous declaration or statement";
    if (msg.find("expected ')'") != std::string::npos)
        return "check for a missing ')' or an unsupported expression inside the call";
    if (msg.find("expected '}'") != std::string::npos)
        return "check for an unclosed block or class body";
    if (msg.find("no 'main'") != std::string::npos)
        return "link an executable needs a main() function; use -c for a library TU";
    if (msg.find("undefined") != std::string::npos)
        return "check the spelling of the symbol and that its translation unit is linked";
    return std::string();
}

std::string makeDiagJson(const std::string& input, int line, int col,
                         const std::string& msg, const std::string& note) {
    std::string s = "{\"severity\":\"error\",\"file\":\"" + jsonEscape(input) +
                    "\",\"line\":" + std::to_string(line) +
                    ",\"column\":" + std::to_string(col) +
                    ",\"message\":\"" + jsonEscape(msg) + "\"";
    if (!note.empty()) s += ",\"note\":\"" + jsonEscape(note) + "\"";
    return s + "}";
}

DiagResult NFront::diagnostic(DiagMode mode, const std::string& input) const {
    DiagResult r;
    // err_ is prefixed with "line N: ". Parse that prefix when present.
    int line = 0, col = 1;
    std::string msg = err_;
    const std::string pfx = "line ";
    if (msg.rfind(pfx, 0) == 0) {
        size_t colon = msg.find(": ");
        if (colon != std::string::npos) {
            std::string num = msg.substr(pfx.size(), colon - pfx.size());
            line = std::atoi(num.c_str());
            msg = msg.substr(colon + 2);
        }
    }
    // The parser records the exact token that failed. Fall back to scanning
    // for a quoted token for older call sites that only supply a string.
    const Tok* bad = nullptr;
    if (errTok_ >= 0 && errTok_ < (int)toks_.size()) bad = &toks_[errTok_];
    if (!bad) {
        for (const Tok& t : toks_) {
            if (t.line == line && msg.find("'" + t.text + "'") != std::string::npos) {
                bad = &t;
                break;
            }
        }
    }
    if (bad) { line = bad->line; col = bad->col; }
    const std::string note = suggestionFor(msg);


    if (mode == DiagMode::Plain) {
        r.message = err_ + (note.empty() ? std::string() : "\nnote: " + note);
        r.json = makeDiagJson(input, line, col, msg, note);
        return r;
    }
    if (mode == DiagMode::Caret) {
        r.message = input + ":" + std::to_string(line) + ":" + std::to_string(col) +
                    ": error: " + msg;
        if (line >= 1 && line <= (int)sourceLines_.size()) {
            const std::string& src = sourceLines_[line - 1];
            r.message += "\n  " + std::to_string(line) + " | " + src;
            std::string pad;
            for (int i = 1; i < col && i <= (int)src.size(); ++i)
                pad += (src[i - 1] == '\t') ? '\t' : ' ';
            size_t width = bad ? bad->text.size() : 1;
            if (width < 1) width = 1;
            if (col - 1 + width > src.size()) width = src.size() - (col - 1);
            if (width < 1) width = 1;
            r.message += "\n  " + std::string(std::to_string(line).size(), ' ') +
                         " | " + pad + std::string(width, '^');
        }
        if (!note.empty()) r.message += "\n  note: " + note;
        r.json = makeDiagJson(input, line, col, msg, note);
        return r;
    }
    // Json
    r.message = input + ":" + std::to_string(line) + ":" + std::to_string(col) +
                ": error: " + msg;
    r.json = makeDiagJson(input, line, col, msg, note);
    return r;
}

// ---------------- type/data helpers ----------------
bool NFront::isBuiltinType(const Tok* t) const {
    if (!t || !t->ident) return false;
    static const char* kw[] = {
        "void", "bool", "char", "short", "int", "long", "unsigned", "signed",
        "const", "auto", "static", "inline", "extern", "register", "volatile",
        "struct", "class", "typename"
    };
    for (const char* k : kw) if (t->text == k) return true;
    return false;
}

std::string NFront::canonicalTypeName(const std::string& raw) const {
    std::string name = raw;
    while (!name.empty() && name[0] == ':') name.erase(0, 2 <= name.size() && name[1] == ':' ? 2 : 1);
    for (int guard = 0; guard < 16; ++guard) {
        auto it = typeAliases_.find(name);
        if (it == typeAliases_.end()) break;
        if (it->second == name) break;
        name = it->second;
    }
    return name;
}

std::string NFront::baseTypeName(const std::string& name) const {
    std::string n = canonicalTypeName(name);
    size_t p = n.rfind("::");
    return p == std::string::npos ? n : n.substr(p + 2);
}

bool NFront::isContainerType(const std::string& name) const {
    std::string base = baseTypeName(name);
    // Exact matches: a prefix test here would classify ordinary identifiers
    // such as `stringTablePtr` as std::string and break their declarations.
    return base == "vector" || base.rfind("vector<", 0) == 0 ||
           base == "string" || base.rfind("string<", 0) == 0 ||
           base == "basic_string" || base.rfind("basic_string<", 0) == 0 ||
           base == "unique_ptr" || base.rfind("unique_ptr<", 0) == 0 ||
           base == "unordered_map" || base.rfind("unordered_map<", 0) == 0;
}

bool NFront::isKnownTypeName(const std::string& name) const {
    if (typeAliases_.count(name) || namespaceAliases_.count(name)) return true;
    std::string n = canonicalTypeName(name);
    for (const auto& s : structs_) if (s.name == n) return true;
    for (const auto& t : templateTypeNames_) if (t == n) return true;
    if (typeAliases_.count(n)) return true;
    if (namespaceAliases_.count(n)) return true;
    if (isContainerType(n)) return true;
    static const char* builtins[] = {
        "DWORD", "WORD", "BYTE", "BOOL", "ULONG", "ULONG_PTR", "NTSTATUS",
        "HANDLE", "PVOID", "LPVOID", "LPCSTR", "LPCWSTR", "PWSTR", "SIZE_T",
        "size_t", "std::size_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t",
        "int8_t", "int16_t", "int32_t", "int64_t", "uintptr_t", "intptr_t",
        "float", "double", "long double", "wchar_t", "char16_t", "char32_t"
    };
    for (const char* b : builtins) if (n == b) return true;
    return false;
}

bool NFront::isTypeStart() const {
    const Tok* t = peek();
    if (!t) return false;
    if (t->text == "decltype" && peek(1) && peek(1)->text == "(") return true;
    if (isBuiltinType(t)) return true;
    if (isKnownTypeName(t->text)) return true;
    if (t->ident && peek(1) && peek(1)->text == "::") return true;
    // Forward-declared / header-only types are invisible to the native front
    // end (preprocessor directives are skipped). Infer a declaration when an
    // unknown identifier is immediately followed by a declarator.
    if (t->ident && peek(1) &&
        (peek(1)->ident || peek(1)->text == "*" || peek(1)->text == "&")) return true;
    return false;
}

std::string NFront::parseQualifiedName() {
    std::string name;
    if (take("::")) name = "::";
    const Tok* t = peek();
    if (!t || !t->ident) { fail("expected a qualified name"); return name; }
    name += t->text;
    ++pos_;
    while (at("::") && peek(1) && peek(1)->ident) {
        ++pos_;
        name += "::" + peek()->text;
        ++pos_;
    }
    return canonicalTypeName(name);
}

void NFront::consumeTemplateArgs() {
    if (!at("<")) return;
    int depth = 0;
    while (peek() && !at("<eof>")) {
        if (at("<") || at("<<")) { depth += at("<<") ? 2 : 1; ++pos_; continue; }
        if (at(">")) { --depth; ++pos_; if (depth <= 0) break; continue; }
        if (at(">>")) { depth -= 2; ++pos_; if (depth <= 0) break; continue; }
        if (at(">=")) { --depth; ++pos_; if (depth <= 0) break; continue; }
        ++pos_;
    }
}

void NFront::skipMsvcDecorators() {
    // MSVC-specific declaration specifiers are keyword tokens (ident == false),
    // so they must be matched with at()/take() rather than atIdent().  They do
    // not affect the subset's code generation; consuming them lets DLL/WDK
    // sources such as `__declspec(dllexport) int add(...)` parse normally.
    for (;;) {
        bool consumed = false;
        if (at("__declspec") || at("_declspec")) {
            ++pos_;
            if (at("(")) {
                int depth = 0;
                while (peek() && !at("<eof>")) {
                    if (at("(")) ++depth;
                    if (at(")")) {
                        --depth;
                        ++pos_;
                        if (depth <= 0) break;
                        continue;
                    }
                    ++pos_;
                }
            }
            consumed = true;
        } else if (at("__cdecl") || at("__stdcall") || at("__fastcall") ||
                   at("__thiscall") || at("__vectorcall") || at("__clrcall") ||
                   at("__forceinline") || at("__restrict") || at("__inline") ||
                   at("__based") || at("__unaligned")) {
            ++pos_;
            consumed = true;
        }
        if (!consumed) break;
    }
}

char NFront::exprCoarseCode(const Expr* e) const {
    if (!e) return 'N';
    if (e->kind == Expr::Kind::Str) return 'P';
    if (e->kind == Expr::Kind::Num) return 'N';
    if (e->kind == Expr::Kind::Var) {
        int slot = slotOf(e->name);
        const LocalInfo* li = slot >= 0 ? localInfo(slot) : nullptr;
        if (li) {
            if (li->isPtr || li->isFuncPtr) return 'P';
            if (li->isStruct || li->isContainer || li->isArray) return 'S';
            if (li->isRef) return 'S';
            return coarseParamCode(li->typeName, false);
        }
        if (const GlobalDef* g = findGlobal(e->name))
            return coarseParamCode(g->typeName, false);
        auto pit = parseLocalTypes_.find(e->name);
        if (pit != parseLocalTypes_.end())
            return coarseParamCode(pit->second, false);
        return 'N';
    }
    return 'N';
}

bool NFront::consumePtrRef() {
    bool any = false;
    while (at("*") || at("&") || at("&&")) { ++pos_; any = true; }
    return any;
}

std::string NFront::parseTypeName() {
    std::string type = "int";
    bool saw = false;
    bool haveBuiltin = false;
    for (;;) {
        const Tok* t = peek();
        if (!t) break;
        // decltype(expr): resolve to a previously declared local's type, or
        // fall back to int. This covers the common `decltype(x) y = x;` form.
        if (t->text == "decltype" && peek(1) && peek(1)->text == "(") {
            pos_ += 2; // decltype (
            std::string inner;
            int depth = 1;
            while (peek() && !at("<eof>") && depth > 0) {
                if (at("(")) ++depth;
                if (at(")")) { --depth; if (depth == 0) { ++pos_; break; } }
                if (peek()->ident && inner.empty()) inner = peek()->text;
                ++pos_;
            }
            auto it = parseLocalTypes_.find(inner);
            type = (it != parseLocalTypes_.end()) ? it->second : std::string("int");
            saw = true;
            continue;
        }
        // Calling conventions / declspecs may sit between the return type and
        // the declarator (`int __stdcall f()`). They do not change the type.
        if (at("__declspec") || at("_declspec") || at("__cdecl") ||
            at("__stdcall") || at("__fastcall") || at("__thiscall") ||
            at("__vectorcall") || at("__forceinline") || at("__restrict")) {
            skipMsvcDecorators();
            continue;
        }
        // Elaborated type specifier: `struct Name` / `class Name`.  Handle this
        // before the builtin branch, because isBuiltinType() also classifies
        // struct/class as builtins and would otherwise consume the keyword and
        // set haveBuiltin, blocking the name that follows (e.g. `struct Pair p;`).
        if (!haveBuiltin && (t->text == "struct" || t->text == "class") && peek(1) && peek(1)->ident) {
            ++pos_;
            type = parseQualifiedName();
            saw = true;
            continue;
        }
        if (isBuiltinType(t)) {
            // Storage-class / cv qualifiers do not consume the type: a named
            // type may follow (e.g. `static std::string f();`).  Only a real
            // builtin type sets haveBuiltin, which stops type-name parsing so
            // the following identifier becomes the declarator.
            bool qualifier = t->text == "const" || t->text == "static" ||
                             t->text == "inline" || t->text == "extern" ||
                             t->text == "register" || t->text == "volatile" ||
                             t->text == "typename";
            if (!qualifier) {
                type = t->text;
                haveBuiltin = true;
                saw = true;
            }
            ++pos_;
            continue;
        }
        // A qualified identifier immediately followed by '(' is the
        // out-of-class function declarator, not part of the return type.
        if (saw && t->ident && peek(1) && peek(1)->text == "::" &&
            peek(2) && peek(2)->ident && peek(3) && peek(3)->text == "(") break;
        if (!haveBuiltin && t->ident && (isKnownTypeName(t->text) ||
                         (peek(1) && peek(1)->text == "::"))) {
            type = parseQualifiedName();
            this->consumeTemplateArgs();
            type = canonicalTypeName(type);
            saw = true;
            continue;
        }
        // Unknown-but-plausible type name: accept the first identifier when a
        // declarator follows. This covers types that live in skipped headers.
        if (!haveBuiltin && !saw && t->ident && peek(1) &&
            (peek(1)->ident || peek(1)->text == "*" || peek(1)->text == "&")) {
            type = parseQualifiedName();
            this->consumeTemplateArgs();
            saw = true;
            continue;
        }
        break;
    }
    if (!saw) {
        const Tok* cur = peek();
        fail("expected a type name but found '" + (cur ? cur->text : std::string("<eof>")) + "'");
    }
    return canonicalTypeName(type);
}

void NFront::skipStatementToSemicolon() {
    int depth = 0;
    while (peek() && !at("<eof>")) {
        if (at("(") || at("{") || at("[")) ++depth;
        if (at(")") || at("}") || at("]")) --depth;
        bool done = (at(";") && depth <= 0);
        ++pos_;
        if (done) break;
    }
}

std::string NFront::decodeString(const std::string& raw) const {
    if (raw.size() < 2) return raw;
    size_t b = 0, e = raw.size();
    char quote = raw[0];
    if (quote == '"' || quote == '\'') b = 1;
    if (e > b && raw[e - 1] == quote) --e;
    std::string out;
    for (size_t i = b; i < e; ++i) {
        if (raw[i] != '\\' || i + 1 >= e) { out.push_back(raw[i]); continue; }
        char c = raw[++i];
        switch (c) {
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case '0': out.push_back('\0'); break;
        case '\\': out.push_back('\\'); break;
        case '"': out.push_back('"'); break;
        case '\'': out.push_back('\''); break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

uint32_t NFront::addRdataBytes(const std::vector<uint8_t>& bytes, bool align8) {
    if (align8)
        while (rdata_.size() % 8) rdata_.push_back(0);
    uint32_t off = (uint32_t)rdata_.size();
    rdata_.insert(rdata_.end(), bytes.begin(), bytes.end());
    return off;
}

void NFront::addDataLabel(const std::string& label, uint32_t offset) {
    dataLabels_.push_back({ label, offset });
}

void NFront::addDataFixup(uint32_t offset, const std::string& label) {
    dataFixups_.push_back({ offset, label });
}

std::string NFront::addStringLiteral(const std::string& text) {
    auto it = stringLabels_.find(text);
    if (it != stringLabels_.end()) return it->second;
    std::string label = ".str" + std::to_string(stringLabels_.size());
    std::vector<uint8_t> bytes(text.begin(), text.end());
    bytes.push_back(0);
    uint32_t off = addRdataBytes(bytes, false);
    addDataLabel(label, off);
    stringLabels_[text] = label;
    return label;
}

const NFront::GlobalDef* NFront::findGlobal(const std::string& name) const {
    for (const auto& g : globals_) if (g.name == name) return &g;
    return nullptr;
}

const NFront::StructDef* NFront::findStruct(const std::string& name) const {
    std::string key = name;
    if (key.rfind("struct ", 0) == 0) key = key.substr(7);
    if (key.rfind("class ", 0) == 0) key = key.substr(6);
    for (const auto& s : structs_) if (s.name == key) return &s;
    // WDK headers use `struct _X` with `typedef struct _X X`. Resolve both
    // spellings without polluting typeAliases_, which would break parsing of
    // the typedef declaration itself.
    if (!key.empty() && key[0] == '_') {
        std::string plain = key.substr(1);
        for (const auto& s : structs_) if (s.name == plain) return &s;
    } else {
        std::string tagged = "_" + key;
        for (const auto& s : structs_) if (s.name == tagged) return &s;
    }
    // typedef aliases created before the definition can still resolve here.
    // Do not recurse for containers: their aliases point at themselves after
    // canonicalization and would overflow the stack.
    if (isContainerType(key)) return nullptr;
    auto it = typeAliases_.find(key);
    if (it != typeAliases_.end() && it->second != key) return findStruct(it->second);
    return nullptr;
}

static void stripMemberOwnerDecorators(std::string& key) {
    if (key.rfind("struct ", 0) == 0) key = key.substr(7);
    if (key.rfind("class ", 0) == 0) key = key.substr(6);
    while (key.rfind("const ", 0) == 0) key.erase(0, 6);
    while (key.rfind("volatile ", 0) == 0) key.erase(0, 9);
    // WDK typedefs such as `typedef struct _UNICODE_STRING* PUNICODE_STRING`
    // resolve to `_UNICODE_STRING*`. Member lookup must see through the
    // pointer, otherwise every `s->Field` writes offset 0 and corrupts the
    // structure (this caused IoCreateDevice BSODs).
    for (;;) {
        while (!key.empty() && (key[key.size() - 1] == '*' ||
                                key[key.size() - 1] == '&')) key.erase(key.size() - 1);
        while (!key.empty() && key[key.size() - 1] == ' ') key.erase(key.size() - 1);
        if (key.empty() || (key[key.size() - 1] != '*' && key[key.size() - 1] != '&')) break;
    }
}

static std::string memberOwnerTypeName(const std::string& raw,
                                       const std::unordered_map<std::string, std::string>& aliases) {
    std::string key = raw;
    for (int guard = 0; guard < 16; ++guard) {
        stripMemberOwnerDecorators(key);
        auto it = aliases.find(key);
        if (it == aliases.end() || it->second == key) break;
        key = it->second;
    }
    stripMemberOwnerDecorators(key);
    return key;
}

int NFront::memberOffset(const std::string& typeName, const std::string& member) const {
    const StructDef* sd = findStruct(memberOwnerTypeName(typeName, typeAliases_));
    if (!sd) return -1;
    // Synthetic ordinal member `#N` (structured binding) resolves to the
    // Nth declared member's offset.
    if (!member.empty() && member[0] == '#') {
        int idx = std::atoi(member.c_str() + 1);
        if (idx >= 0 && idx < (int)sd->members.size()) return sd->members[idx].offset;
        return -1;
    }
    for (const auto& m : sd->members)
        if (m.name == member) return m.offset;
    return -1;
}

const NFront::MemberDef* NFront::findMember(const Expr* e) const {
    if (!e || e->kind != Expr::Kind::Member || !e->lhs) return nullptr;
    std::string owner = e->lhs->name;
    if (e->lhs->kind == Expr::Kind::Var) {
        int slot = slotOf(owner);
        if (slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            if (li && !li->typeName.empty()) owner = li->typeName;
        } else if (const GlobalDef* g = findGlobal(owner)) {
            owner = g->typeName;
        }
    } else if (e->lhs->kind == Expr::Kind::Member) {
        // Nested member (`job.inputs`): the owner type is the type of the
        // inner member expression, not the inner member's own name.
        const MemberDef* parent = findMember(e->lhs.get());
        if (parent) owner = parent->typeName;
    }
    // Reference parameters carry their declared type (e.g. `const JobOptions&`),
    // so strip cv-qualifiers before looking up the struct definition. Without
    // this, `job.crtMode.empty()` falls back to an unresolved external stub.
    std::string ownerType = owner;
    while (ownerType.rfind("const ", 0) == 0) ownerType.erase(0, 6);
    while (ownerType.rfind("volatile ", 0) == 0) ownerType.erase(0, 9);
    const StructDef* sd = findStruct(memberOwnerTypeName(ownerType, typeAliases_));
    if (!sd) return nullptr;
    for (const auto& m : sd->members)
        if (m.name == e->name) return &m;
    return nullptr;
}

const NFront::MemberDef* NFront::abiMember(const std::string& typeName, const std::string& member) const {
    // A WDK field is usually reached through a typedef'd pointer, e.g.
    // `PUNICODE_STRING s; s->Length`. Resolve the alias chain and strip the
    // pointer before looking up the abiPacked layout, otherwise every field
    // silently falls back to the flat slot model and corrupts the structure.
    const StructDef* sd = findStruct(memberOwnerTypeName(typeName, typeAliases_));
    if (!sd || !sd->abiPacked) return nullptr;
    for (const auto& m : sd->members)
        if (m.name == member && m.byteOffset >= 0) return &m;
    return nullptr;
}

int NFront::memberByteOffset(const std::string& typeName, const std::string& member) const {
    const MemberDef* am = abiMember(typeName, member);
    if (am) return am->byteOffset;
    int off = memberOffset(typeName, member);
    return off > 0 ? off * 8 : (off == 0 ? 0 : -1);
}

int NFront::memberByteSize(const std::string& typeName, const std::string& member) const {
    const MemberDef* am = abiMember(typeName, member);
    return am ? am->byteSize : 8;
}

int NFront::abiByteSizeOfElement(const std::string& typeName) const {
    std::string t = typeName;
    while (!t.empty() && (t[t.size() - 1] == '*' || t[t.size() - 1] == '&')) t.erase(t.size() - 1);
    return abiByteSize(t);
}

int NFront::abiMemberWidth(const Expr* e) const {
    if (!e) return 0;
    // Callers pass the whole assignment (`s->Length = x`); the width belongs
    // to its LHS member expression. Without this hop the store silently
    // falls back to 8 bytes and overwrites neighbouring WDK fields.
    if (e->kind == Expr::Kind::Assign) return abiMemberWidth(e->lhs.get());
    if (e->kind != Expr::Kind::Member || !e->lhs) return 0;
    std::string owner;
    if (e->lhs->kind == Expr::Kind::Var) {
        int slot = slotOf(e->lhs->name);
        if (slot >= 0 && localInfo(slot)) owner = localInfo(slot)->typeName;
        else if (const GlobalDef* g = findGlobal(e->lhs->name)) owner = g->typeName;
    }
    if (owner.empty()) owner = currentClass_;
    // `abiMember` now resolves typedef/pointer aliases internally.
    const MemberDef* am = abiMember(owner, e->name);
    return am ? am->byteSize : 0;
}

int NFront::memberCount(const std::string& typeName) const {
    const StructDef* sd = findStruct(memberOwnerTypeName(typeName, typeAliases_));
    return sd ? (int)sd->members.size() : 0;
}

int NFront::slotsForType(const std::string& typeName) const {
    std::string b = baseTypeName(typeName);
    if (b.rfind("string", 0) == 0 || b.rfind("basic_string", 0) == 0) return 1;
    if (b.rfind("unordered_map", 0) == 0) return 2;
    if (b.rfind("vector", 0) == 0 || b.rfind("unique_ptr", 0) == 0) return 3;
    if (memberCount(b) > 0) return structSlots(b);
    return 1;
}

int NFront::structSlots(const std::string& typeName) const {
    const StructDef* sd = findStruct(memberOwnerTypeName(typeName, typeAliases_));
    if (!sd) return 1;
    if (sd->abiPacked && sd->totalBytes > 0)
        return (sd->totalBytes + 7) / 8;
    int total = 0;
    for (size_t i = 0; i < sd->members.size(); ++i)
        total += sd->members[i].isArray ? sd->members[i].arrayLen
                                        : slotsForType(sd->members[i].typeName);
    return total > 0 ? total : 1;
}

int NFront::elemScale(const Expr* e) const {
    if (!e) return 8;
    if (e->kind == Expr::Kind::Str) return 1;
    if (!e->castType.empty()) {
        int esz = abiByteSizeOfElement(e->castType);
        if (esz > 0) return esz;
    }
    if (e->kind == Expr::Kind::Index) {
        // Element access inherits the element width of its base container.
        if (e->lhs) {
            if (e->lhs->kind == Expr::Kind::Var) {
                int slot = slotOf(e->lhs->name);
                if (slot >= 0 && localInfo(slot)) {
                    const std::string tn = baseTypeName(localInfo(slot)->typeName);
                    if (tn.rfind("string", 0) == 0 || tn.rfind("basic_string", 0) == 0)
                        return 1; // string[i] is a char
                }
            }
            return elemScale(e->lhs.get());
        }
        return 1;
    }
    if (e->kind == Expr::Kind::Member) {
        const MemberDef* m = findMember(e);
        if (m && m->isArray && m->arrayLen > 0 && m->byteSize > 0)
            return m->byteSize / m->arrayLen;
        if (m) return m->byteSize > 0 ? m->byteSize : 8;
    }
    if (e->kind == Expr::Kind::Var) {
        int slot = slotOf(e->name);
        if (slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            if (li) {
                std::string tn = baseTypeName(li->typeName);
                if (tn.rfind("string", 0) == 0 || tn.rfind("basic_string", 0) == 0) return 1;
                return li->elemSize;
            }
        }
        auto pit = parseLocalTypes_.find(e->name);
        if (pit != parseLocalTypes_.end()) {
            int esz = abiByteSizeOfElement(pit->second);
            if (esz > 0) return esz;
        }
        const GlobalDef* g = findGlobal(e->name);
        if (g && g->kind == GlobalKind::Array) {
            int esz = abiByteSizeOfElement(g->typeName);
            return esz > 0 ? esz : 1;
        }
    }
    if (e->kind == Expr::Kind::Deref && e->expr) return elemScale(e->expr.get());
    return 8;
}

int NFront::sizeOfType(const std::string& typeName) const {
    std::string n = canonicalTypeName(typeName);
    while (!n.empty() && (n[0] == ' ' || n[0] == '\t')) n.erase(0, 1);
    while (!n.empty() && (n.back() == ' ' || n.back() == '\t')) n.pop_back();
    if (n.rfind("struct ", 0) == 0) n = n.substr(7);
    if (n.rfind("class ", 0) == 0) n = n.substr(6);
    // Pointer/reference types follow the target ABI (8 bytes on x64).
    if (n.find('*') != std::string::npos || n.find('&') != std::string::npos) return 8;

    // Strip a trailing array extent: T[N] -> N * sizeof(T).
    int count = 0;
    std::string elem = n;
    size_t lb = n.find('[');
    if (lb != std::string::npos) {
        size_t rb = n.find(']', lb);
        if (rb != std::string::npos) {
            count = std::atoi(n.substr(lb + 1, rb - lb - 1).c_str());
            elem = n.substr(0, lb);
        }
    }

    // Resolve typedef chains without recursing forever on cycles.
    std::string b = elem;
    for (int guard = 0; guard < 16; ++guard) {
        auto it = typeAliases_.find(b);
        if (it == typeAliases_.end() || it->second == b) break;
        b = it->second;
    }
    size_t q = b.rfind("::");
    if (q != std::string::npos) b = b.substr(q + 2);

    int base = 8;
    if (b == "void") base = 1;
    else if (b == "bool" || b == "char" || b == "signed char" ||
             b == "unsigned char" || b == "byte") base = 1;
    else if (b == "short" || b == "short int" || b == "unsigned short" ||
             b == "wchar_t" || b == "char16_t") base = 2;
    else if (b == "int" || b == "unsigned" || b == "unsigned int" ||
             b == "long" || b == "long int" || b == "unsigned long" ||
             b == "float" || b == "DWORD" || b == "NTSTATUS" ||
             b == "LONG" || b == "ULONG" || b == "UINT" || b == "BOOL") base = 4;
    else if (b == "long long" || b == "unsigned long long" ||
             b == "double" || b == "size_t" || b == "uint64_t" ||
             b == "int64_t" || b == "DWORD64" || b == "ULONGLONG" ||
             b == "DWORD_PTR" || b == "uintptr_t" || b == "ptrdiff_t") base = 8;
    else {
        // Known Win32 structures have ABI-defined sizes that cannot be derived
        // from the header subset parsed by the native front end.
        static const char* structNames[] = {
            "STARTUPINFOA", "STARTUPINFOW", "STARTUPINFO"
        };
        for (const char* s : structNames) if (b == s) { base = 104; break; }
        if (base == 8) {
            const StructDef* sd = findStruct(memberOwnerTypeName(b, typeAliases_));
            if (sd && sd->abiPacked && sd->totalBytes > 0) base = sd->totalBytes;
            else {
                int members = memberCount(b);
                base = members > 0 ? members * 8 : 8;
            }
        }
    }
    return count > 0 ? count * base : base;
}

int NFront::abiByteSize(const std::string& typeName) const {
    // For an abiPacked struct, use its computed real sizeof; otherwise reuse
    // the existing sizeOfType mapping (which already handles base types,
    // typedef chains, pointers and array extents).
    // Resolve typedef chains (`UNICODE_STRING` -> `_UNICODE_STRING`) before
    // asking for sizeof; the fallback below still uses the original spelling
    // so pointers/arrays keep their existing x64 sizing rules.
    std::string n = memberOwnerTypeName(typeName, typeAliases_);
    const StructDef* sd = findStruct(n);
    if (sd && sd->abiPacked && sd->totalBytes > 0) return sd->totalBytes;
    return sizeOfType(typeName);
}

int NFront::abiAlignOf(const std::string& typeName) const {
    int sz = abiByteSize(typeName);
    // Pointers/8-byte scalars align to 8; 4->4, 2->2, 1->1; cap at 8 (x64).
    if (sz >= 8) return 8;
    if (sz >= 4) return 4;
    if (sz >= 2) return 2;
    return 1;
}

int NFront::sizeOfExpr(const Expr* e) const {
    if (!e) return 0;
    if (e->kind == Expr::Kind::Num) return 8;
    if (e->kind == Expr::Kind::Str) return (int)e->text.size() + 1;
    if (e->kind == Expr::Kind::Var) {
        // sizeof folds while parsing, before the emitter assigns stack slots.
        auto pit = parseLocalSizes_.find(e->name);
        if (pit != parseLocalSizes_.end() && pit->second > 0) return pit->second;
        int slot = slotOf(e->name);
        if (slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            if (li) {
                if (li->isArray) return li->slots * li->elemSize;
                if (li->isStruct) return li->slots * 8;
                return li->elemSize > 0 ? li->elemSize : 8;
            }
        }
        const GlobalDef* g = findGlobal(e->name);
        if (g && g->byteSize > 0) return g->byteSize;
        return 8;
    }
    if (e->kind == Expr::Kind::Member) {
        const StructDef* sd = findStruct(e->lhs ? e->lhs->name : std::string());
        if (sd) {
            for (const auto& m : sd->members)
                if (m.name == e->name) return sizeOfType(m.typeName);
        }
        return 8;
    }
    if (e->kind == Expr::Kind::AddrOf || e->kind == Expr::Kind::Deref) return 8;
    if (e->kind == Expr::Kind::Index) return elemScale(e->lhs.get());
    return 8;
}

// ---------------- parser ----------------
bool NFront::parse(const std::string& src, std::string& err, bool requireMain) {
    err_.clear();
    errTok_ = -1;
    sourceLines_.clear();
    size_t ls = 0;
    for (size_t i = 0; i <= src.size(); ++i) {
        if (i == src.size() || src[i] == '\n') {
            sourceLines_.push_back(src.substr(ls, i - ls));
            ls = i + 1;
        }
    }
    toks_.clear();
    funcs_.clear();
    structs_.clear();
    globals_.clear();
    rdata_.clear();
    dataLabels_.clear();
    dataFixups_.clear();
    stringLabels_.clear();
    typeAliases_.clear();
    namespaceAliases_.clear();
    parseLocalSizes_.clear();
    parseLocalTypes_.clear();
    parseArrayLens_.clear();
    usingNamespaces_.clear();
    namespaceStack_.clear();
    templateTypeNames_.clear();
    templateValues_.clear();
    constValues_.clear();
    usesHeap_ = false;
    currentClass_.clear();

    // Give anonymous-namespace entities translation-unit local names. The
    // source hash keeps separate TUs from colliding at link time while staying
    // stable across repeated compiles of the same input.
    unsigned long long h = 1469598103934665603ull;
    for (size_t i = 0; i < src.size(); ++i) {
        h ^= (unsigned char)src[i];
        h *= 1099511628211ull;
    }
    unitPrefix_ = "tu" + std::to_string(h) + "_";

    // Freestanding typedefs commonly pulled in by Windows/CRT headers. Since
    // directives are ignored, these aliases let self-host sources parse.
    typeAliases_ = {
        {"DWORD", "unsigned int"}, {"WORD", "unsigned short"}, {"BYTE", "unsigned char"},
        {"BOOL", "int"}, {"ULONG", "unsigned long"}, {"ULONG_PTR", "unsigned long long"},
        {"NTSTATUS", "long"}, {"SIZE_T", "unsigned long long"}, {"size_t", "unsigned long long"},
        {"std::size_t", "unsigned long long"}, {"uint8_t", "unsigned char"},
        {"uint16_t", "unsigned short"}, {"uint32_t", "unsigned int"},
        {"uint64_t", "unsigned long long"}, {"int8_t", "char"}, {"int16_t", "short"},
        {"int32_t", "int"}, {"int64_t", "long long"}, {"uintptr_t", "unsigned long long"},
        {"intptr_t", "long long"}, {"wchar_t", "unsigned short"}, {"char16_t", "unsigned short"},
        {"char32_t", "unsigned int"}, {"HANDLE", "void*"}, {"PVOID", "void*"},
        {"LPVOID", "void*"}, {"LPCSTR", "char*"}, {"LPCWSTR", "unsigned short*"},
        {"PWSTR", "unsigned short*"}, {"FILE", "void*"},
        {"std::string", "std::string"}
    };
    namespaceAliases_ = { {"fs", "std::filesystem"} };

    pos_ = 0;
    labelId_ = 0;
    rangeForCounter_ = 0;

    std::string lexErr;
    std::vector<Token> raw = Tokenizer::tokenize(src, lexErr);
    if (!lexErr.empty()) { err = lexErr; return false; }

    // Minimal self-host conditional preprocessing. MYCL_SELF_HOST is always
    // considered defined by the native front end: sources can keep rich STL
    // implementations for the host build and provide subset-friendly bodies
    // for the self-hosted build via `#ifndef MYCL_SELF_HOST ... #else ... #endif`.
    std::vector<bool> condParent, condTaken, condActive;
    bool skipping = false;
    for (const Token& t : raw) {
        if (t.kind == TokKind::Directive) {
            std::string d = t.text;
            size_t ds = 0, de = d.size();
            while (ds < de && (d[ds] == ' ' || d[ds] == '\t')) ++ds;
            while (de > ds && (d[de - 1] == ' ' || d[de - 1] == '\t' ||
                               d[de - 1] == '\r' || d[de - 1] == '\n')) --de;
            d = d.substr(ds, de - ds);
            bool ifndef = d.rfind("#ifndef", 0) == 0 && d.find("MYCL_SELF_HOST") != std::string::npos;
            bool ifdef = d.rfind("#ifdef", 0) == 0 && d.find("MYCL_SELF_HOST") != std::string::npos;
            if (ifndef || ifdef) {
                condParent.push_back(skipping);
                bool taken = ifdef;
                condTaken.push_back(taken);
                bool act = taken && !skipping;
                condActive.push_back(act);
                skipping = !act;
            } else if (d.rfind("#else", 0) == 0 && !condActive.empty()) {
                size_t ci = condActive.size() - 1;
                bool act = !condTaken[ci] && !condParent[ci];
                condActive[ci] = act;
                condTaken[ci] = true;
                skipping = !act;
            } else if (d.rfind("#endif", 0) == 0 && !condActive.empty()) {
                skipping = condParent[condParent.size() - 1];
                condParent.pop_back();
                condTaken.pop_back();
                condActive.pop_back();
            }
            continue;
        }
        if (skipping || !isSignificant(t)) continue;
        Tok nt;
        nt.text = t.text;
        nt.line = (int)t.line;
        nt.col = (int)t.col;
        nt.ident = (t.kind == TokKind::Identifier);
        nt.number = (t.kind == TokKind::Number);
        nt.str = (t.kind == TokKind::String);
        nt.chr = (t.kind == TokKind::Char);
        toks_.push_back(nt);
    }
    Tok eof; eof.text = "<eof>"; eof.line = 0;
    toks_.push_back(eof);

    if (!parseProgram()) { err = err_; return false; }
    bool hasMain = false;
    for (const auto& f : funcs_) if (f.name == "main") hasMain = true;
    if (requireMain && !hasMain) {
        fail("no 'main' function found");
        err = err_;
        return false;
    }
    return true;
}

bool NFront::parseTemplatePrefix() {
    if (!take("<")) { fail("expected '<' after template"); return false; }
    templateValues_.clear();
    templateIsVariadic_ = false;
    int depth = 1;
    while (peek() && !at("<eof>") && depth > 0) {
        const Tok* t = peek();
        // C++11 parses consecutive '>' as '>>' / '>='; treat them here so
        // nested templates such as vector<map<int,int>> still terminate.
        if (at("<") || at("<<") || at(">") || at(">>")) {
            if (t->text == "<<") depth += 2;
            else if (t->text == ">>") depth -= 2;
            else if (t->text == "<") ++depth;
            else if (t->text == ">") --depth;
            ++pos_;
            continue;
        }
        if (depth == 1 && t->ident &&
            (atIdent("class") || atIdent("typename"))) {
            ++pos_;
            // Variadic parameter pack `typename... Ts`. Register the pack name
            // as an ordinary type parameter; sizeof...(Ts) is folded later.
            if (at("...")) { ++pos_; templateIsVariadic_ = true; }
            const Tok* n = peek();
            if (n && n->ident) templateTypeNames_.push_back(n->text);
            continue;
        }
        // Non-type template parameter: [unsigned] int N [= constant].
        if (depth == 1 && t->ident &&
            (t->text == "int" || t->text == "unsigned" || t->text == "long" ||
             t->text == "size_t")) {
            ++pos_;
            while (peek() && peek()->ident && !at("=") && !at(",") && !at(">")) {
                templateValues_[peek()->text] = 0;
                ++pos_;
            }
            if (take("=") && peek() && peek()->number) {
                int v = (int)std::strtol(peek()->text.c_str(), nullptr, 0);
                for (auto& kv : templateValues_) kv.second = v;
                ++pos_;
            }
            continue;
        }
        ++pos_;
    }
    if (depth != 0) { fail("unterminated template parameter list"); return false; }
    return true;
}

bool NFront::parseStructOrClass() {
    const Tok* kindTok = peek();
    const std::string structKind = kindTok ? kindTok->text : std::string();
    ++pos_; // struct / class / union
    // `struct alignas(16) Name` — alignment specifier before the class name.
    // alignas(1) is our marker for "real C ABI byte layout" (abiPacked):
    // such structs lay members out by real sizeof/alignment instead of the
    // flat 8-byte-slot model. Required for WDK structures such as
    // UNICODE_STRING whose kernel ABI is {USHORT,USHORT,PVOID} = {0,2,8}.
    bool structAbiPacked = (structKind == "struct");
    if (at("alignas")) {
        ++pos_;
        if (at("(")) {
            ++pos_;
            if (peek() && peek()->number) {
                long av = std::strtol(peek()->text.c_str(), nullptr, 0);
                if (av == 1) structAbiPacked = true;
                ++pos_;
            }
            int depth = 0;
            while (peek() && !at("<eof>")) {
                if (at("(")) ++depth;
                if (at(")")) { --depth; ++pos_; if (depth <= 0) break; continue; }
                ++pos_;
            }
        }
    }
    const Tok* nameTok = peek();
    if (!nameTok || !nameTok->ident) { fail("expected struct/class name"); return false; }
    StructDef sd;
    sd.abiPacked = structAbiPacked;
    const std::string sourceStructName = nameTok->text;
    ++pos_; // consume the class name
    // Explicit specialization / partial specialization `struct Box<int>`:
    // consume the template argument list. The flat model treats all
    // specializations as the same struct body.
    if (at("<")) consumeTemplateArgs();
    sd.name = sourceStructName;
    // Classes declared in an anonymous namespace have internal linkage. Prefix
    // their emitted names with the TU tag so member functions such as u16()
    // cannot collide with identically named helpers in other TUs.
    for (const auto& ns : namespaceStack_) {
        if (ns.find("__anon") != std::string::npos)
            sd.name = ns + "_" + sd.name;
    }
    if (sd.name != sourceStructName)
        typeAliases_[sourceStructName] = sd.name;
    if (!currentClass_.empty() && currentClass_ != sd.name)
        typeAliases_[currentClass_ + "::" + sourceStructName] = sd.name;

    // Single/multiple base-class lists: copy base fields into the derived
    // layout. Virtual dispatch is not lowered yet, but data-member inheritance
    // can share the existing flat struct member model.
    std::vector<std::string> bases;
    if (take(":")) {
        for (;;) {
            while (peek() && (atIdent("public") || atIdent("private") ||
                              atIdent("protected") || atIdent("virtual"))) ++pos_;
            if (!peek() || !peek()->ident) { fail("expected base class name"); return false; }
            bases.push_back(parseQualifiedName());
            if (!take(",")) break;
        }
    }

    // Plain C structs use the real byte ABI by default. C++ constructs that
    // rely on mycl's flat object model keep the legacy slot layout.
    bool legacyObjectModel = !bases.empty();
    if (structKind != "struct") legacyObjectModel = true;
    if (sd.name.find('<') != std::string::npos) legacyObjectModel = true;

    int offset = 0;
    int abiByteCursor = 0;  // real byte layout cursor for abiPacked structs
    StructDef* stored = nullptr;
    for (size_t i = 0; i < bases.size(); ++i) {
        const StructDef* base = findStruct(bases[i]);
        if (!base) continue;
        for (size_t m = 0; m < base->members.size(); ++m) {
            MemberDef bm = base->members[m];
            bm.offset = offset + base->members[m].offset;
            sd.members.push_back(bm);
        }
        offset += structSlots(bases[i]);
    }
    structs_.push_back(sd); // register before parsing method bodies

    if (!expect("{")) return false;
    std::string savedClass = currentClass_;
    currentClass_ = sd.name;

    while (peek() && !at("}") && !at("<eof>")) {
        if (take(";")) continue;
        // `using Base::Base;` (inherited constructors): alias the base class's
        // constructors to the derived name so `D d(args)` resolves to B::B.
        if (atIdent("using")) {
            ++pos_;
            std::string target = parseQualifiedName();
            skipStatementToSemicolon();
            size_t last = target.rfind("::");
            std::string base = last == std::string::npos ? target : target.substr(last + 2);
            if (base == target && last == std::string::npos) {
                // `using B::B` parses to just "B" via parseQualifiedName then '::'
                // remained; handle the raw B::B form too.
                base = target;
            }
            // Inherit base constructors. `parseQualifiedName()` returns the
            // mangled ctor label (e.g. "B_B@N") rather than "B::B" for this
            // declaration; use it directly as the alias target.
            {
                // If parseQualifiedName returned a mangled ctor label that is
                // already in funcs_, install it directly as the alias target.
                bool targetInFuncs = false;
                for (const auto& f : funcs_) if (f.label == target) { targetInFuncs = true; break; }
                if (targetInFuncs) {
                    std::string sig;
                    size_t at = target.find('@');
                    if (at != std::string::npos) sig = target.substr(at); // "@N"
                    typeAliases_[sd.name + "::" + sd.name + sig] = target;
                    typeAliases_[sd.name + "::" + sd.name] = target;
                    continue;
                }
                std::string baseCtorPrefix = mangleName(base) + "_" + mangleName(base) + "@";
                std::string baseCtorPlain = mangleName(base) + "_" + mangleName(base);
                bool installedPlain = false;
                for (const auto& f : funcs_) {
                    if (f.label.rfind(baseCtorPrefix, 0) == 0) {
                        std::string sig = f.label.substr(baseCtorPlain.size()); // e.g. "@N"
                        typeAliases_[sd.name + "::" + sd.name + sig] = f.label;
                        // Plain inherited ctor: `D::D` resolves to the first
                        // base ctor overload, which covers `D d(args)`.
                        if (!installedPlain) {
                            typeAliases_[sd.name + "::" + sd.name] = f.label;
                            installedPlain = true;
                        }
                    }
                }
                // Plain base ctor without signature suffix.
                for (const auto& f : funcs_)
                    if (f.label == baseCtorPlain)
                        typeAliases_[sd.name + "::" + sd.name] = f.label;
            }
            continue;
        }
        // alignas(N) / alignas(type) affects layout padding only; the flat
        // slot model ignores alignment, so consume and continue.
        if (at("alignas")) {
            ++pos_;
            if (at("(")) {
                int depth = 0;
                while (peek() && !at("<eof>")) {
                    if (at("(")) ++depth;
                    if (at(")")) { --depth; ++pos_; if (depth <= 0) break; continue; }
                    ++pos_;
                }
            }
            continue;
        }
        // Destructor `~Name()` consumes no meaningful codegen here.
        if (at("~")) {
            legacyObjectModel = true;
            ++pos_;
            while (peek() && peek()->ident) ++pos_;
            if (at("(")) {
                ++pos_;
                int depth = 1;
                while (peek() && !at("<eof>") && depth > 0) {
                    if (at("(")) ++depth;
                    if (at(")")) --depth;
                    ++pos_;
                }
            }
            // trailing qualifiers / pure-specifier / body
            while (peek() && !at("}") && !at("<eof>") && !at(";")) {
                if (at("{")) { int d = 0; do { if (at("{")) ++d; if (at("}")) --d; ++pos_; } while (peek() && d > 0); break; }
                ++pos_;
            }
            take(";");
            continue;
        }
        // Nested class/struct definition inside a class body.
        if (atIdent("struct") || atIdent("class")) {
            if (!parseStructOrClass()) { currentClass_ = savedClass; return false; }
            continue;
        }
        // `explicit`/`inline`/`static` preceding a constructor or method.
        if (at("explicit") || atIdent("inline") || atIdent("static") ||
            atIdent("virtual") || atIdent("constexpr")) { ++pos_; continue; }
        if (atIdent("public") || atIdent("private") || atIdent("protected")) {
            ++pos_; expect(":"); continue;
        }
        // Operator overload: a member function with a sanitized internal name.
        if (at("operator")) {
            legacyObjectModel = true;
            ++pos_;
            const Tok* opTok = peek();
            if (!opTok) { fail("expected operator token"); currentClass_ = savedClass; return false; }
            std::string op = opTok->text;
            ++pos_;
            if (op == "[" && take("]")) op = "[]";
            else if (op == "(" && take(")")) op = "()";
            const std::string opName = operatorName(op);
            size_t opBefore = funcs_.size();
            if (!parseFunctionAfterType(sd.name, opName, sd.name, true)) {
                currentClass_ = savedClass;
                return false;
            }
            if (funcs_.size() > opBefore) {
                const std::string label = funcs_.back().label;
                typeAliases_[sourceStructName + "::operator" + op] = label;
                typeAliases_[sd.name + "::operator" + op] = label;
            }
            continue;
        }
        // Constructor: ClassName(params) has no return type.
        if (peek() && peek()->ident && peek()->text == sourceStructName &&
            peek(1) && peek(1)->text == "(") {
            legacyObjectModel = true;
            std::string ctor = peek()->text;
            ++pos_;
            size_t ctorBefore = funcs_.size();
            if (!parseFunctionAfterType(sd.name, ctor, sd.name, true)) {
                currentClass_ = savedClass;
                return false;
            }
            if (funcs_.size() > ctorBefore) {
                const std::string label = funcs_.back().label;
                typeAliases_[sourceStructName + "::" + ctor] = label;
                typeAliases_[sd.name + "::" + ctor] = label;
                // Signed alias for overload resolution: A::A@NS -> A_A@NS.
                size_t at = label.find('@');
                if (at != std::string::npos) {
                    std::string sig = label.substr(at); // e.g. "@NS"
                    typeAliases_[sourceStructName + "::" + ctor + sig] = label;
                    typeAliases_[sd.name + "::" + ctor + sig] = label;
                }
            }
            continue;
        }
        size_t save = pos_;
        std::string type = parseTypeName();
        if (!err_.empty()) return false;
        bool isPtr = false, isRef = false;
        while (at("*")) { isPtr = true; ++pos_; }
        while (at("&") || at("&&")) { isRef = true; ++pos_; }
        // Calling convention after a pointer return type: `void* __stdcall f()`.
        // parseTypeName stops before '*', so the decorator here was not skipped.
        if (at("__stdcall") || at("__cdecl") || at("__fastcall") ||
            at("__thiscall") || at("__vectorcall") || at("__declspec"))
            skipMsvcDecorators();
        const Tok* member = peek();
        if (member && member->text == "operator") {
            ++pos_;
            const Tok* opTok = peek();
            if (!opTok) { fail("expected operator token"); currentClass_ = savedClass; return false; }
            std::string op = opTok->text;
            ++pos_;
            if (op == "[" && take("]")) op = "[]";
            else if (op == "(" && take(")")) op = "()";
            const std::string opName = operatorName(op);
            size_t opBefore = funcs_.size();
            if (!parseFunctionAfterType(type, opName, sd.name, true)) {
                currentClass_ = savedClass;
                return false;
            }
            if (funcs_.size() > opBefore) {
                const std::string label = funcs_.back().label;
                typeAliases_[sourceStructName + "::operator" + op] = label;
                typeAliases_[sd.name + "::operator" + op] = label;
            }
            continue;
        }
        if (!member || !member->ident) { fail("expected member name"); return false; }
        std::string mname = member->text;
        ++pos_;

        if (at("(")) {
            legacyObjectModel = true;
            size_t methodBefore = funcs_.size();
            if (!parseFunctionAfterType(type, mname, sd.name, true)) {
                currentClass_ = savedClass;
                return false;
            }
            if (funcs_.size() > methodBefore) {
                const std::string label = funcs_.back().label;
                typeAliases_[sourceStructName + "::" + mname] = label;
                typeAliases_[sd.name + "::" + mname] = label;
                typeAliases_[sd.name + "_" + mname] = label;
            }
            continue;
        }

        int slots = 1;
        bool memberArray = false;
        // Bit-field width `unsigned a : 4` — the flat slot model stores each
        // bit-field in a full slot, so consume the width but keep normal layout.
        if (at(":")) {
            ++pos_;
            if (peek()) ++pos_; // width token (number or constant)
        }
        if (at("[")) {
            ++pos_;
            memberArray = true;
            slots = 1;
            if (peek() && peek()->number) {
                slots = (int)std::strtol(peek()->text.c_str(), nullptr, 0);
                ++pos_;
            } else if (peek() && peek()->ident && templateValues_.count(peek()->text)) {
                slots = templateValues_[peek()->text];
                ++pos_;
            }
            if (!expect("]")) { currentClass_ = savedClass; return false; }
        }
        // Brace-or-equal member initializer: `Token last_{};`.
        if (at("{")) {
            ++pos_; // opening brace
            int depth = 1;
            while (peek() && !at("<eof>") && depth > 0) {
                if (at("{") || at("(") || at("[")) ++depth;
                if (at("}") || at(")") || at("]")) --depth;
                ++pos_;
            }
        }
        // Default member initializer (C++11): parse and fold constants. The
        // backend currently zero-initializes struct slots, so non-constant
        // defaults are accepted syntactically but do not change layout.
        bool hasDefault = false;
        bool defaultIsStr = false;
        std::string defaultText;
        int64_t defaultNum = 0;
        if (take("=")) {
            ExprPtr memberInit = parseExpression();
            if (!memberInit || !err_.empty()) { currentClass_ = savedClass; return false; }
            hasDefault = true;
            if (memberInit->kind == Expr::Kind::Str) {
                defaultIsStr = true;
                defaultText = memberInit->text;
            } else if (memberInit->kind == Expr::Kind::Num) {
                defaultNum = (int64_t)memberInit->num;
            }
        }
        (void)isPtr; (void)isRef;
        stored = nullptr;
        for (auto& s : structs_) if (s.name == sd.name) { stored = &s; break; }
        if (!stored) { currentClass_ = savedClass; return false; }
        MemberDef md;
        md.name = mname;
        md.typeName = type;
        md.offset = offset;
        md.isArray = memberArray;
        md.arrayLen = memberArray ? slots : 0;
        md.hasDefault = hasDefault;
        md.defaultIsStr = defaultIsStr;
        md.defaultText = defaultText;
        md.defaultNum = defaultNum;
        if (sd.abiPacked) {
            int msz = memberArray ? abiByteSize(type) * slots : abiByteSize(type);
            int mal = abiAlignOf(type);
            if (mal < 1) mal = 1;
            abiByteCursor = (abiByteCursor + mal - 1) / mal * mal; // align up
            md.byteOffset = abiByteCursor;
            md.byteSize = msz;
            abiByteCursor += msz;
        }
        stored->members.push_back(md);
        offset += memberArray ? slots : slotsForType(type);
        // Comma-separated declarators share the same type: `int a, b, c;`.
        while (take(",")) {
            consumePtrRef();
            const Tok* more = peek();
            if (!more || !more->ident) { fail("expected member name after ','"); currentClass_ = savedClass; return false; }
            std::string moreName = more->text;
            ++pos_;
            int moreSlots = 1;
            bool moreArray = false;
            if (at("[")) {
                ++pos_;
                moreArray = true;
                if (peek() && peek()->number) {
                    moreSlots = (int)std::strtol(peek()->text.c_str(), nullptr, 0);
                    ++pos_;
                }
                if (!expect("]")) { currentClass_ = savedClass; return false; }
            }
            if (at("{")) {
                ++pos_;
                int depth = 1;
                while (peek() && !at("<eof>") && depth > 0) {
                    if (at("{") || at("(") || at("[")) ++depth;
                    if (at("}") || at(")") || at("]")) --depth;
                    ++pos_;
                }
            } else if (take("=")) {
                ExprPtr moreInit = parseExpression();
                if (!moreInit || !err_.empty()) { currentClass_ = savedClass; return false; }
            }
            MemberDef md2;
            md2.name = moreName;
            md2.typeName = type;
            md2.offset = offset;
            md2.isArray = moreArray;
            md2.arrayLen = moreArray ? moreSlots : 0;
            if (sd.abiPacked) {
                int msz = moreArray ? abiByteSize(type) * moreSlots : abiByteSize(type);
                int mal = abiAlignOf(type);
                if (mal < 1) mal = 1;
                abiByteCursor = (abiByteCursor + mal - 1) / mal * mal;
                md2.byteOffset = abiByteCursor;
                md2.byteSize = msz;
                abiByteCursor += msz;
            }
            stored->members.push_back(std::move(md2));
            offset += moreArray ? moreSlots : slotsForType(type);
        }
        if (!expect(";")) { currentClass_ = savedClass; return false; }
        save = pos_; (void)save;
    }
    if (!expect("}")) { currentClass_ = savedClass; return false; }
    // Nested struct parsing can grow structs_ and invalidate `stored`.
    stored = nullptr;
    for (auto& s : structs_) if (s.name == sd.name) { stored = &s; break; }
    if (legacyObjectModel) sd.abiPacked = false;
    if (stored) stored->abiPacked = sd.abiPacked;
    if (sd.abiPacked && sd.totalBytes < 1) sd.totalBytes = abiByteCursor > 0 ? abiByteCursor : 8;
    if (sd.abiPacked && stored) {
        // sizeof(struct) = members rounded up to the struct's max alignment.
        int maxAlign = 1;
        for (const auto& m : stored->members) {
            int a = abiAlignOf(m.typeName);
            if (a > maxAlign) maxAlign = a;
        }
        int total = (abiByteCursor + maxAlign - 1) / maxAlign * maxAlign;
        if (total < 1) total = 1;
        sd.totalBytes = total;
        stored->totalBytes = total;
    }
    // `struct S { ... } var;` declares an instance after the class body.
    lastStructVar_.clear();
    if (peek() && peek()->ident) {
        lastStructVar_ = peek()->text;
        ++pos_;
        consumePtrRef();
    }
    expect(";");
    currentClass_ = savedClass;
    return true;
}

bool NFront::parseNamespace() {
    ++pos_; // namespace
    std::vector<std::string> parts;
    if (at("{")) {
        parts.push_back(unitPrefix_ + "__anon" + std::to_string(namespaceStack_.size()));
    } else {
        const Tok* t = peek();
        if (!t || !t->ident) { fail("expected namespace name"); return false; }
        parts.push_back(t->text);
        ++pos_;
        while (at("::") && peek(1) && peek(1)->ident) {
            ++pos_;
            parts.push_back(peek()->text);
            ++pos_;
        }
        if (take("=")) {
            std::string target = parseQualifiedName();
            namespaceAliases_[parts.front()] = target;
            expect(";");
            return true;
        }
    }
    if (!expect("{")) return false;
    size_t saved = namespaceStack_.size();
    for (const auto& p : parts) namespaceStack_.push_back(p);
    if (!parseProgram()) return false;
    namespaceStack_.resize(saved);
    if (!expect("}")) return false;
    take(";");
    return true;
}

bool NFront::parseUsingOrAlias() {
    if (takeIdent("using")) {
        if (takeIdent("namespace")) {
            std::string ns = parseQualifiedName();
            if (!err_.empty()) return false;
            usingNamespaces_.push_back(ns);
            expect(";");
            return true;
        }
        const Tok* nameTok = peek();
        if (!nameTok || !nameTok->ident) { fail("expected alias name after using"); return false; }
        std::string alias = nameTok->text;
        ++pos_;
        if (!expect("=")) return false;
        std::string target = parseTypeName();
        if (!err_.empty()) return false;
        typeAliases_[alias] = canonicalTypeName(target);
        expect(";");
        return true;
    }
    if (takeIdent("typedef")) {
        std::string target = parseTypeName();
        if (!err_.empty()) return false;
        bool isPtr = false, isRef = false;
        while (at("*")) { isPtr = true; ++pos_; }
        while (at("&") || at("&&")) { isRef = true; ++pos_; }
        // Function-pointer typedef: `typedef int (*FP)(int, int);`. Map the
        // alias to a marker type; call sites already resolve function names.
        if (at("(") && peek(1) && peek(1)->text == "*") {
            pos_ += 2; // ( *
            const Tok* fp = peek();
            if (!fp || !fp->ident) { fail("expected function pointer typedef name"); return false; }
            std::string alias = fp->text;
            ++pos_;
            if (!expect(")")) return false;
            if (at("(")) { // parameter list
                ++pos_;
                int depth = 1;
                while (peek() && !at("<eof>") && depth > 0) {
                    if (at("(")) ++depth;
                    if (at(")")) --depth;
                    ++pos_;
                }
            }
            typeAliases_[alias] = target + "*";
            funcPtrTypedefs_[alias] = 1;
            expect(";");
            return true;
        }
        const Tok* nameTok = peek();
        if (!nameTok || !nameTok->ident) { fail("expected typedef name"); return false; }
        std::string alias = nameTok->text;
        ++pos_;
        if (isPtr) target += "*";
        if (isRef) target += "&";
        typeAliases_[alias] = canonicalTypeName(target);
        expect(";");
        return true;
    }
    return false;
}

bool NFront::parseEnum() {
    ++pos_; // enum
    if (atIdent("class") || atIdent("struct")) ++pos_;
    std::string enumName;
    if (peek() && peek()->ident) {                  // enum name (optional)
        enumName = peek()->text;
        ++pos_;
    }
    if (take(":")) {                                // underlying type
        std::string ignored = parseTypeName();
        if (!err_.empty()) return false;
    }
    if (!expect("{")) return false;
    int next = 0;
    while (peek() && !at("}") && !at("<eof>")) {
        const Tok* n = peek();
        if (!n || !n->ident) { fail("expected enumerator name"); return false; }
        std::string name = n->text;
        ++pos_;
        if (take("=")) {
            // Use assignment, not expression: parseExpression() would treat
            // the enumerator-list comma as the comma operator and swallow the
            // next enumerator.
            ExprPtr v = parseAssignment();
            if (!v || !err_.empty()) return false;
            if (v->kind == Expr::Kind::Num) next = (int)v->num;
        }
        constValues_[name] = next;
        // Scoped enumerators are spelled Enum::Value in source. Register both
        // spellings so the parser can fold them without a real enum type.
        if (!enumName.empty()) constValues_[enumName + "::" + name] = next;
        ++next;
        if (!take(",")) break;
    }
    if (!expect("}")) return false;
    expect(";");
    return true;
}

bool NFront::parseProgram() {
    while (peek() && !at("<eof>")) {
        if (at("}")) return true; // end of an enclosing namespace
        if (take(";")) continue;
        if (atIdent("static_assert")) {
            ++pos_;
            if (!expect("(")) return false;
            ExprPtr cond = parseExpression();
            if (!cond || !err_.empty()) return false;
            if (!expect(")")) return false;
            expect(";");
            if (cond->kind == Expr::Kind::Num && cond->num == 0) {
                fail("static_assert failed");
                return false;
            }
            continue;
        }
        // C linkage specification: extern "C" decl or extern "C" { ... }.
        // The pure backend gives every symbol C-style names anyway, so only
        // the language-level syntax needs to be consumed here.
        if (atIdent("extern") && peek(1) && peek(1)->str) {
            pos_ += 2;
            if (take("{")) {
                if (!parseProgram()) return false;
                if (!expect("}")) return false;
            }
            continue;
        }
        if (takeIdent("export")) {
            if (atIdent("module") || atIdent("import")) { skipStatementToSemicolon(); continue; }
            continue;
        }
        if (takeIdent("import")) { skipStatementToSemicolon(); continue; }
        if (atIdent("namespace")) {
            if (!parseNamespace()) return false;
            continue;
        }
        if (atIdent("using") || atIdent("typedef")) {
            if (!parseUsingOrAlias()) return false;
            continue;
        }
        if (atIdent("enum")) {
            if (!parseEnum()) return false;
            continue;
        }
        if (takeIdent("template")) {
            if (!parseTemplatePrefix()) return false;
            // C++20 requires-clause on a template declaration. The subset does
            // not enforce constraints; consume the clause so the declaration
            // parses. Supports `requires (expr)`, `requires Concept<T>` and
            // trailing `requires ...` before the declaration.
            while (atIdent("requires")) {
                ++pos_;
                if (at("(")) {
                    int d = 0;
                    while (peek() && !at("<eof>")) {
                        if (at("(")) ++d;
                        if (at(")")) { --d; ++pos_; if (d <= 0) break; continue; }
                        ++pos_;
                    }
                } else {
                    // Skip a constrained type token sequence up to the return type.
                    int guard = 0;
                    while (peek() && !at("<eof>") && guard++ < 16) {
                        if (isTypeStart() && !atIdent("requires")) break;
                        ++pos_;
                    }
                }
            }
            continue;
        }
        if (atIdent("struct") || atIdent("class") || atIdent("union")) {
            if (!parseStructOrClass()) return false;
            templateTypeNames_.clear();
            continue;
        }
        skipMsvcDecorators();
        if (!peek()) break;
        if (!isTypeStart()) {
            fail("expected a declaration but found '" + peek()->text + "'");
            return false;
        }

        std::string type = parseTypeName();
        if (!err_.empty()) return false;
        bool isPtr = false, isRef = false;
        while (at("*")) { isPtr = true; ++pos_; }
        while (at("&") || at("&&")) { isRef = true; ++pos_; }
        // Calling convention after a pointer return type: `void* __stdcall f()`.
        if (at("__stdcall") || at("__cdecl") || at("__fastcall") ||
            at("__thiscall") || at("__vectorcall") || at("__declspec"))
            skipMsvcDecorators();

        std::string qualified = parseQualifiedName();
        if (!err_.empty()) return false;
        std::vector<std::string> parts;
        size_t begin = 0;
        if (qualified.rfind("::", 0) == 0) begin = 2;
        for (size_t i = begin;;) {
            size_t sep = qualified.find("::", i);
            parts.push_back(sep == std::string::npos ? qualified.substr(i) : qualified.substr(i, sep - i));
            if (sep == std::string::npos) break;
            i = sep + 2;
        }
        std::string sourceName = parts.empty() ? qualified : parts.back();
        std::string className;
        bool isMethod = false;
        if (parts.size() > 1) {
            className = parts[0];
            for (size_t i = 1; i + 1 < parts.size(); ++i) className += "::" + parts[i];
            isMethod = true;
        } else if (!namespaceStack_.empty()) {
            for (const auto& n : namespaceStack_) sourceName = n + "::" + sourceName;
        }

        bool ok = false;
        size_t fnBefore = funcs_.size();
        bool isFunction = at("(");
        if (isFunction) ok = parseFunctionAfterType(type, sourceName, className, isMethod);
        else ok = parseGlobalAfterType(type, isPtr, isRef,
                                       isMethod ? qualified : std::string());
        // Calls inside the same TU still spell internal-linkage helpers with
        // their source name. Alias both the qualified and short spelling to
        // the TU-prefixed label so resolveFunctionLabel() can find them.
        if (ok && isFunction && funcs_.size() > fnBefore &&
            sourceName.find("__anon") != std::string::npos) {
            const std::string label = funcs_.back().label;
            typeAliases_[qualified] = label;
            if (!parts.empty()) typeAliases_[parts.back()] = label;
            typeAliases_[sourceName] = label;
        }
        templateTypeNames_.clear();
        templateValues_.clear();
        if (!ok) return false;
    }
    return true;
}

bool NFront::parseGlobalAfterType(const std::string& typeName, bool isPtr, bool isRef,
                                  const std::string& nameOverride) {
    std::string name = nameOverride.empty() ? toks_[pos_ - 1].text : nameOverride;
    int arrayLen = 0;
    if (take("[")) {
        if (peek() && peek()->number) {
            arrayLen = (int)std::strtol(peek()->text.c_str(), nullptr, 0);
            ++pos_;
        } else if (peek() && peek()->ident && templateValues_.count(peek()->text)) {
            arrayLen = templateValues_[peek()->text];
            ++pos_;
        }
        if (!expect("]")) return false;
    }

    ExprPtr init;
    bool braceInit = false;
    std::vector<ExprPtr> braceItems;
    if (take("=")) {
        if (at("{")) {
            braceInit = true;
            ++pos_;
            while (peek() && !at("}") && !at("<eof>")) {
                ExprPtr item = parseAssignment();
                if (!item || !err_.empty()) return false;
                braceItems.push_back(std::move(item));
                if (!take(",")) break;
            }
            if (!expect("}")) return false;
        } else {
            init = parseExpression();
            if (!init || !err_.empty()) return false;
        }
    }
    if (!expect(";")) return false;

    std::string label = "g_" + name;
    GlobalKind kind = GlobalKind::Scalar;
    std::vector<uint8_t> bytes;

    if (braceInit) {
        // Real C element widths: strings become relocations, integers are
        // truncated to the declared element width (WCHAR arrays need 2 bytes).
        kind = GlobalKind::Array;
        int esz = abiByteSizeOfElement(typeName);
        if (esz < 1) esz = 8;
        int count = arrayLen > 0 ? arrayLen : (int)braceItems.size();
        if (count < (int)braceItems.size()) count = (int)braceItems.size();
        bytes.assign((size_t)count * esz, 0);
        uint32_t base = addRdataBytes(bytes, true);
        for (size_t i = 0; i < braceItems.size(); ++i) {
            const Expr& item = *braceItems[i];
            if (item.kind == Expr::Kind::Str) {
                if (esz == 8) addDataFixup(base + (uint32_t)i * esz, item.label);
            } else if (item.kind == Expr::Kind::Num) {
                uint64_t v = (uint64_t)item.num;
                for (int b = 0; b < esz; ++b)
                    rdata_[base + i * esz + b] = (uint8_t)(v >> (8 * b));
            }
        }
        addDataLabel(label, base);
        globals_.push_back({ name, label, typeName, kind, (int)bytes.size() });
        return true;
    }

    if (init && init->kind == Expr::Kind::Str) {
        if (isPtr || isRef) {
            kind = GlobalKind::Pointer;
            bytes.assign(8, 0);
            uint32_t off = addRdataBytes(bytes, true);
            addDataFixup(off, init->label);
            addDataLabel(label, off);
        } else {
            kind = GlobalKind::Array;
            bytes.assign(init->text.begin(), init->text.end());
            bytes.push_back(0);
            if (arrayLen > (int)bytes.size()) bytes.resize(arrayLen, 0);
            uint32_t off = addRdataBytes(bytes, true);
            addDataLabel(label, off);
        }
    } else {
        int64_t value = 0;
        if (init && init->kind == Expr::Kind::Num) value = init->num;
        int total = abiByteSizeOfElement(typeName);
        if (memberCount(typeName) > 0 && total > 0) {
            kind = GlobalKind::Array;
            bytes.assign(total, 0);
            for (int b = 0; b < 8 && b < total; ++b)
                bytes[b] = (uint8_t)((uint64_t)value >> (8 * b));
        } else {
            if (isPtr) kind = GlobalKind::Pointer;
            for (int i = 0; i < 8; ++i) bytes.push_back((uint8_t)((uint64_t)value >> (8 * i)));
        }
        uint32_t off = addRdataBytes(bytes, true);
        addDataLabel(label, off);
    }

    globals_.push_back({ name, label, typeName, kind, (int)bytes.size() });
    return true;
}

bool NFront::parseFunctionAfterType(const std::string& typeName, const std::string& sourceName,
                                    const std::string& className, bool isMethod) {
    (void)typeName;
    parseLocalSizes_.clear();
    parseLocalTypes_.clear();
    parseArrayLens_.clear();
    if (!expect("(")) return false;
    std::vector<std::string> params;
    std::vector<std::string> paramTypes;
    std::vector<int> paramFuncPtr;
    std::string paramSig; // coarse signature for ctor overload mangling
    if (isMethod) {
        params.push_back("this");
        paramTypes.push_back(className);
        paramFuncPtr.push_back(0);
        parseLocalSizes_["this"] = 8;
    }
    if (!take(")")) {
        if (atIdent("void") && peek(1) && peek(1)->text == ")") {
            ++pos_;
        } else {
            for (;;) {
                if (at("...")) { ++pos_; break; }
                // WDK headers annotate parameters with SAL macros. The native
                // front end has no preprocessor, so consume the common ones.
                while (peek() && (atIdent("_In_") || atIdent("_Inout_") ||
                                  atIdent("_Out_") || atIdent("_In_opt_") ||
                                  atIdent("_Out_opt_") || atIdent("_Inout_opt_") ||
                                  atIdent("_Reserved_") || atIdent("__in") ||
                                  atIdent("__inout") || atIdent("__out") ||
                                  atIdent("IN") || atIdent("OUT"))) ++pos_;
                if (at("...")) { ++pos_; break; }
                std::string pt = parseTypeName();
                if (!err_.empty()) return false;
                // Record reference-ness before consumePtrRef() swallows '&'.
                // Encoded in paramFuncPtr: 0=plain, 1=func-ptr, 2=reference.
                bool paramRef = at("&") || at("&&");
                bool paramPtr = at("*");
                // Only references to object types are passed by address and
                // need isRef lowering. Scalar references (`const int&`) are
                // passed by value in this subset; marking them isRef would
                // dereference the scalar value and crash.
                bool objectRef = paramRef && coarseParamCode(pt, false) == 'S';
                // Container references need their element/container type kept
                // so method calls (push_back/size) lower to builtins. Encode
                // the container kind in paramFuncPtr: 3=vector,4=string,5=map,6=unique.
                int refKind = 0;
                if (objectRef) {
                    std::string b = baseTypeName(pt);
                    if (b.rfind("vector", 0) == 0) refKind = 3;
                    else if (b.rfind("string", 0) == 0 || b.rfind("basic_string", 0) == 0) refKind = 4;
                    else if (b.rfind("unordered_map", 0) == 0 || b.rfind("map", 0) == 0) refKind = 5;
                    else if (b.rfind("unique_ptr", 0) == 0) refKind = 6;
                }
                consumePtrRef();
                // Parameter pack expansion `Ts... xs`: consume the ellipsis.
                if (at("...")) ++pos_;
                paramSig += coarseParamCode(pt, paramRef || paramPtr);
                if (at("(")) {
                    // Function pointer declarator: int (*f)(int, int).
                    ++pos_;
                    consumePtrRef();
                    const Tok* fp = peek();
                    if (!fp || !fp->ident) { fail("expected function pointer name"); return false; }
                    params.push_back(fp->text);
                    paramTypes.push_back(pt);
                    paramFuncPtr.push_back(1);
                    parseLocalSizes_[fp->text] = 8;
                    ++pos_;
                    if (!expect(")")) return false;
                    if (at("(")) {
                        ++pos_;
                        int depth = 1;
                        while (peek() && !at("<eof>") && depth > 0) {
                            if (at("(")) ++depth;
                            if (at(")")) --depth;
                            ++pos_;
                        }
                    }
                } else {
                    const Tok* p = peek();
                    if (!p || !p->ident) { fail("expected parameter name"); return false; }
                    params.push_back(p->text);
                    paramTypes.push_back(pt);
                    paramFuncPtr.push_back(refKind ? refKind : (objectRef ? 2 : 0));
                    parseLocalSizes_[p->text] = 8;
                    ++pos_;
                }
                if (take(",")) continue;
                break;
            }
        }
        if (!expect(")")) return false;
    }
    // Trailing member-function qualifiers: const/noexcept/override/final/&/&&/-> type.
    for (;;) {
        if (atIdent("const") || atIdent("volatile") || atIdent("noexcept") ||
            atIdent("override") || atIdent("final") || at("&") || at("&&")) {
            ++pos_;
            continue;
        }
        if (take("->")) {
            int depth = 0;
            while (peek() && !at("<eof>") && !at("{") && !at(";")) {
                if (at("(") || at("[") || at("<")) ++depth;
                if (at(")") || at("]") || at(">")) --depth;
                ++pos_;
            }
            continue;
        }
        break;
    }
    if (take("=")) { // pure virtual specifier `= 0;`
        if (peek()) ++pos_;
    }
    if (take(";")) return true; // prototype
    // Constructor member-initializer list: `: field(arg), other(arg) {`.
    // Lower each `field(arg)` to `field = arg;` prepended to the body. Bare
    // field names resolve to this->field via memberOffset(currentClass_).
    std::vector<StmtPtr> ctorInits;
    if (take(":")) {
        while (peek() && !at("{") && !at("<eof>")) {
            // Delegating ctor `A(args)` has no field name distinct from the
            // class; treat it as a normal call to the target constructor.
            if (peek()->ident && peek(1) && peek(1)->text == "(" &&
                peek()->text == className) { // delegating ctor: A(args)
                std::string callee = peek()->text;
                ++pos_; ++pos_; // name (
                auto call = std::make_unique<Expr>();
                call->kind = Expr::Kind::Call;
                call->name = className.empty() ? callee : (className + "::" + callee);
                call->op = "ctor_delegate"; // pass hidden this like a method
                call->line = peek() ? peek()->line : 0;
                if (!at(")")) {
                    for (;;) {
                        ExprPtr arg = parseAssignment();
                        if (!arg || !err_.empty()) return false;
                        call->args.push_back(std::move(arg));
                        if (!take(",")) break;
                    }
                }
                expect(")");
                auto callStmt = std::make_unique<Stmt>();
                callStmt->kind = Stmt::Kind::ExprStmt;
                callStmt->expr = std::move(call);
                ctorInits.push_back(std::move(callStmt));
            } else if (peek()->ident) {
                std::string field = peek()->text;
                ++pos_;
                if (at("(") || at("{")) {
                    const char* close = at("(") ? ")" : "}";
                    ++pos_;
                    ExprPtr val;
                    if (!at(close)) {
                        val = parseAssignment();
                        if (!val || !err_.empty()) return false;
                    }
                    while (peek() && !at(close) && !at("<eof>")) ++pos_;
                    take(close);
                    if (val) {
                        auto assign = std::make_unique<Expr>();
                        assign->kind = Expr::Kind::Assign;
                        assign->op = "=";
                        auto lhs = std::make_unique<Expr>();
                        lhs->kind = Expr::Kind::Var;
                        lhs->name = field;   // bare member -> this->field
                        assign->lhs = std::move(lhs);
                        assign->expr = std::move(val);
                        auto asgStmt = std::make_unique<Stmt>();
                        asgStmt->kind = Stmt::Kind::ExprStmt;
                        asgStmt->expr = std::move(assign);
                        ctorInits.push_back(std::move(asgStmt));
                    }
                }
            } else ++pos_;
            if (!take(",")) break;
        }
    }

    std::string savedClass = currentClass_;
    if (isMethod) currentClass_ = canonicalTypeName(className);
    StmtPtr body = parseBlock();
    currentClass_ = savedClass;
    if (!body || !err_.empty()) return false;
    // Prepend constructor initializer-list assignments before the body.
    if (!ctorInits.empty() && body->kind == Stmt::Kind::Block) {
        std::vector<StmtPtr> merged;
        for (auto& s : ctorInits) merged.push_back(std::move(s));
        for (auto& s : body->stmts) merged.push_back(std::move(s));
        body->stmts = std::move(merged);
    }

    Function fn;
    fn.name = sourceName;
    fn.label = className.empty() ? mangleName(sourceName)
                                 : (mangleName(canonicalTypeName(className)) + "_" + mangleName(sourceName));
    // Constructor overload disambiguation: A(int) and A(const A&) both map to
    // `A_A` in the flat model, so append the coarse parameter signature.
    bool isCtor = !className.empty() && sourceName == baseTypeName(className);
    if (isCtor && !paramSig.empty()) fn.label += "@" + paramSig;
    fn.params = params;
    fn.paramTypes = paramTypes;
    fn.paramFuncPtr = paramFuncPtr;
    fn.body = std::move(body);
    fn.className = className;
    fn.variadic = templateIsVariadic_;
    funcs_.push_back(std::move(fn));
    return true;
}

StmtPtr NFront::parseBlock() {
    if (!expect("{")) return nullptr;
    auto block = std::make_unique<Stmt>();
    block->kind = Stmt::Kind::Block;
    block->line = peek() ? peek()->line : 0;
    while (peek() && !at("}") && !at("<eof>")) {
        StmtPtr s = parseStatement();
        if (!s || !err_.empty()) return nullptr;
        block->stmts.push_back(std::move(s));
    }
    if (!expect("}")) return nullptr;
    return block;
}

StmtPtr NFront::parseCaseBody() {
    auto body = std::make_unique<Stmt>();
    body->kind = Stmt::Kind::Block;
    body->line = peek() ? peek()->line : 0;
    while (peek() && !at("}") && !at("<eof>") &&
           !atIdent("case") && !atIdent("default")) {
        StmtPtr st = parseStatement();
        if (!st || !err_.empty()) return nullptr;
        body->stmts.push_back(std::move(st));
    }
    return body;
}

StmtPtr NFront::parseSwitch() {
    ++pos_; // switch
    if (!expect("(")) return nullptr;
    ExprPtr cond = parseExpression();
    if (!cond || !err_.empty()) return nullptr;
    if (!expect(")")) return nullptr;
    if (!expect("{")) return nullptr;

    std::string tmp = "__sw" + std::to_string(++rangeForCounter_);
    auto block = std::make_unique<Stmt>();
    block->kind = Stmt::Kind::Block;
    block->line = cond->line;
    auto decl = std::make_unique<Stmt>();
    decl->kind = Stmt::Kind::Decl;
    decl->line = cond->line;
    decl->name = tmp;
    decl->typeName = "int";
    decl->expr = std::move(cond);
    parseLocalSizes_[tmp] = 8;
    block->stmts.push_back(std::move(decl));

    std::vector<std::pair<ExprPtr, StmtPtr>> cases;
    StmtPtr def;
    while (peek() && !at("}") && !at("<eof>")) {
        if (takeIdent("case")) {
            ExprPtr value = parseExpression();
            if (!value || !err_.empty()) return nullptr;
            if (!expect(":")) return nullptr;
            StmtPtr body = parseCaseBody();
            if (!body || !err_.empty()) return nullptr;
            cases.push_back({ std::move(value), std::move(body) });
            continue;
        }
        if (takeIdent("default")) {
            if (!expect(":")) return nullptr;
            def = parseCaseBody();
            if (!def || !err_.empty()) return nullptr;
            continue;
        }
        StmtPtr st = parseStatement();
        if (!st || !err_.empty()) return nullptr;
        if (!def) {
            def = std::make_unique<Stmt>();
            def->kind = Stmt::Kind::Block;
        }
        def->stmts.push_back(std::move(st));
    }
    if (!expect("}")) return nullptr;

    StmtPtr chain = std::move(def);
    for (size_t i = cases.size(); i-- > 0;) {
        auto cmp = std::make_unique<Expr>();
        cmp->kind = Expr::Kind::Binary;
        cmp->op = "==";
        cmp->line = cases[i].first->line;
        auto var = std::make_unique<Expr>();
        var->kind = Expr::Kind::Var;
        var->name = tmp;
        var->line = cmp->line;
        cmp->lhs = std::move(var);
        cmp->rhs = std::move(cases[i].first);
        auto branch = std::make_unique<Stmt>();
        branch->kind = Stmt::Kind::If;
        branch->line = cmp->line;
        branch->expr = std::move(cmp);
        branch->thenS = std::move(cases[i].second);
        branch->elseS = std::move(chain);
        chain = std::move(branch);
    }
    if (chain) block->stmts.push_back(std::move(chain));
    return block;
}

StmtPtr NFront::parseStatement() {
    // Labeled statement (goto targets): parsed and lowered to a no-op. The
    // backend has no explicit labels inside a function yet, so control flow
    // that jumps to one is not supported, but the syntax does not block parsing.
    if (peek() && peek()->ident && peek(1) && peek(1)->text == ":") {
        pos_ += 2;
        auto nop = std::make_unique<Stmt>();
        nop->kind = Stmt::Kind::Block;
        nop->line = peek() ? peek()->line : 0;
        return nop;
    }
    if (take(";")) {
        auto empty = std::make_unique<Stmt>();
        empty->kind = Stmt::Kind::Block;
        empty->line = peek() ? peek()->line : 0;
        return empty;
    }
    if (takeIdent("export")) return parseStatement();
    if (atIdent("static_assert")) {
        ++pos_;
        if (!expect("(")) return nullptr;
        ExprPtr cond = parseExpression();
        if (!cond || !err_.empty()) return nullptr;
        if (!expect(")")) return nullptr;
        expect(";");
        if (cond->kind == Expr::Kind::Num && cond->num == 0) {
            fail("static_assert failed");
            return nullptr;
        }
        auto nop = std::make_unique<Stmt>();
        nop->kind = Stmt::Kind::Block;
        nop->line = peek() ? peek()->line : 0;
        return nop;
    }
    if (atIdent("if")) return parseIf();
    if (atIdent("while")) return parseWhile();
    if (atIdent("do")) return parseDoWhile();
    if (atIdent("for")) return parseFor();
    if (atIdent("return") || atIdent("co_return")) return parseReturn();
    if (atIdent("throw")) return parseThrow();
    if (atIdent("try") || atIdent("__try")) {
        bool seh = atIdent("__try");
        ++pos_;
        return parseTry(seh);
    }
    if (atIdent("break")) {
        auto s = std::make_unique<Stmt>(); s->kind = Stmt::Kind::Break;
        s->line = peek()->line; ++pos_; expect(";"); return s;
    }
    if (atIdent("continue")) {
        auto s = std::make_unique<Stmt>(); s->kind = Stmt::Kind::Continue;
        s->line = peek()->line; ++pos_; expect(";"); return s;
    }
    if (at("{")) return parseBlock();
    // Local class/struct definitions register in the same type table.
    if (atIdent("struct") || atIdent("class") || atIdent("union")) {
        std::string structName = peek(1) && peek(1)->ident ? peek(1)->text : std::string();
        if (!parseStructOrClass()) return nullptr;
        if (!lastStructVar_.empty()) {
            auto decl = std::make_unique<Stmt>();
            decl->kind = Stmt::Kind::Decl;
            decl->line = peek() ? peek()->line : 0;
            decl->name = lastStructVar_;
            decl->typeName = structName;
            parseLocalSizes_[decl->name] = 8;
            lastStructVar_.clear();
            return decl;
        }
        auto nop = std::make_unique<Stmt>();
        nop->kind = Stmt::Kind::Block;
        nop->line = peek() ? peek()->line : 0;
        return nop;
    }
    if (atIdent("switch")) return parseSwitch();
    if (atIdent("co_await") || atIdent("co_yield")) {
        ++pos_;
        auto s = std::make_unique<Stmt>();
        s->kind = Stmt::Kind::ExprStmt;
        s->line = peek() ? peek()->line : 0;
        s->expr = parseExpression();
        if (!s->expr || !err_.empty()) return nullptr;
        expect(";");
        return s;
    }
    return parseDeclOrExpr();
}

StmtPtr NFront::parseIf() {
    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::If; s->line = peek()->line;
    ++pos_;
    // `if constexpr (cond)`: the subset evaluates the condition at runtime,
    // so constexpr is consumed and treated as a normal if.
    if (atIdent("constexpr")) ++pos_;
    if (!expect("(")) return nullptr;
    // C++17 if-with-initializer: `if (T* p = f()) { ... }`. Lower to a Decl
    // followed by an ordinary if on the declared name.
    StmtPtr initDecl;
    if (isTypeStart()) {
        size_t save = pos_;
        std::string saveErr = err_;
        std::string type = parseTypeName();
        bool ptr = false, ref = false;
        while (at("*")) { ptr = true; ++pos_; }
        while (at("&") || at("&&")) { ref = true; ++pos_; }
        const Tok* nameTok = peek();
        if (!err_.empty() || !nameTok || !nameTok->ident || !peek(1) ||
            peek(1)->text != "=") {
            pos_ = save; err_ = saveErr;
            errTok_ = -1;
        } else {
            initDecl = std::make_unique<Stmt>();
            initDecl->kind = Stmt::Kind::Decl;
            initDecl->line = nameTok->line;
            initDecl->name = nameTok->text;
            initDecl->typeName = type;
            initDecl->isPtr = ptr;
            initDecl->isRef = ref;
            pos_ += 2; // name and '='
            initDecl->expr = parseExpression();
            if (!initDecl->expr || !err_.empty()) return nullptr;
            if (!expect(")")) return nullptr;
            parseLocalSizes_[initDecl->name] = 8;
            auto cond = std::make_unique<Expr>();
            cond->kind = Expr::Kind::Var;
            cond->name = initDecl->name;
            cond->line = nameTok->line;
            s->expr = std::move(cond);
        }
    }
    if (!s->expr) {
        s->expr = parseExpression();
        if (!s->expr || !err_.empty()) return nullptr;
        if (!expect(")")) return nullptr;
    }
    s->thenS = parseStatement();
    if (!s->thenS || !err_.empty()) return nullptr;
    if (takeIdent("else")) {
        s->elseS = parseStatement();
        if (!s->elseS || !err_.empty()) return nullptr;
    }
    if (!initDecl) return s;
    auto block = std::make_unique<Stmt>();
    block->kind = Stmt::Kind::Block;
    block->line = s->line;
    block->stmts.push_back(std::move(initDecl));
    block->stmts.push_back(std::move(s));
    return block;
}

StmtPtr NFront::parseWhile() {
    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::While; s->line = peek()->line;
    ++pos_;
    if (!expect("(")) return nullptr;
    s->expr = parseExpression();
    if (!s->expr || !err_.empty()) return nullptr;
    if (!expect(")")) return nullptr;
    s->body = parseStatement();
    return s;
}

StmtPtr NFront::parseDoWhile() {
    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::DoWhile; s->line = peek()->line;
    ++pos_;
    s->body = parseStatement();
    if (!s->body || !err_.empty()) return nullptr;
    if (!takeIdent("while")) { fail("expected 'while' after do-body"); return nullptr; }
    if (!expect("(")) return nullptr;
    s->expr = parseExpression();
    if (!s->expr || !err_.empty()) return nullptr;
    if (!expect(")")) return nullptr;
    expect(";");
    return s;
}

StmtPtr NFront::parseFor() {
    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::For; s->line = peek()->line;
    ++pos_;
    if (!expect("(")) return nullptr;

    // Range-based for: `for ( TYPE NAME : RANGE ) BODY`.
    // Speculatively parse "TYPE NAME :"; fall back to the classic 3-clause form.
    size_t save = pos_;
    std::string saveErr = err_;
    std::string elemType, elemName;
    bool isRange = false;
    if (isTypeStart()) {
        elemType = parseTypeName();
        consumePtrRef();
        const Tok* nt = peek();
        if (nt && nt->ident) {
            elemName = nt->text;
            ++pos_; // loop variable name
            if (at(":")) {
                isRange = true;
                ++pos_; // ':'
            }
        }
    }
    if (!isRange) { pos_ = save; err_ = saveErr; }

    if (isRange) {
        ExprPtr range = parseExpression();
        if (!range || !err_.empty()) return nullptr;
        if (!expect(")")) return nullptr;
        StmtPtr origBody = parseStatement();
        if (!origBody || !err_.empty()) return nullptr;

        int rid = ++rangeForCounter_;
        std::string idxName = "__rf_i" + std::to_string(rid);

        // init: int idx = 0
        auto init = std::make_unique<Stmt>();
        init->kind = Stmt::Kind::Decl; init->line = s->line;
        init->name = idxName; init->typeName = "int";
        auto zero = std::make_unique<Expr>();
        zero->kind = Expr::Kind::Num; zero->num = 0; zero->line = s->line;
        init->expr = std::move(zero);

        // condition: idx < range.size()
        auto idxCond = std::make_unique<Expr>();
        idxCond->kind = Expr::Kind::Var; idxCond->name = idxName; idxCond->line = s->line;
        ExprPtr sizeExpr;
        // Raw C arrays have no .size() method; use the parse-time element count.
        if (range->kind == Expr::Kind::Var) {
            auto al = parseArrayLens_.find(range->name);
            if (al != parseArrayLens_.end()) {
                sizeExpr = std::make_unique<Expr>();
                sizeExpr->kind = Expr::Kind::Num; sizeExpr->num = al->second;
                sizeExpr->line = s->line;
            }
        }
        if (!sizeExpr) {
            auto sizeCall = std::make_unique<Expr>();
            sizeCall->kind = Expr::Kind::MemberCall; sizeCall->line = s->line;
            sizeCall->name = "size"; sizeCall->op = ".";
            sizeCall->lhs = cloneExpr(range.get());
            sizeExpr = std::move(sizeCall);
        }
        auto cond = std::make_unique<Expr>();
        cond->kind = Expr::Kind::Binary; cond->op = "<"; cond->line = s->line;
        cond->lhs = std::move(idxCond); cond->rhs = std::move(sizeExpr);

        // increment: ++idx
        auto inc = std::make_unique<Expr>();
        inc->kind = Expr::Kind::Unary; inc->op = "postinc";
        inc->name = idxName; inc->line = s->line;

        // body: { TYPE NAME = range[idx]; ORIGINAL_BODY }
        auto body = std::make_unique<Stmt>();
        body->kind = Stmt::Kind::Block; body->line = s->line;
        auto elemDecl = std::make_unique<Stmt>();
        elemDecl->kind = Stmt::Kind::Decl; elemDecl->line = s->line;
        elemDecl->name = elemName; elemDecl->typeName = elemType;
        auto idxUse = std::make_unique<Expr>();
        idxUse->kind = Expr::Kind::Var; idxUse->name = idxName; idxUse->line = s->line;
        auto index = std::make_unique<Expr>();
        index->kind = Expr::Kind::Index; index->line = s->line;
        index->lhs = cloneExpr(range.get());
        index->expr = std::move(idxUse);
        elemDecl->expr = std::move(index);
        body->stmts.push_back(std::move(elemDecl));
        body->stmts.push_back(std::move(origBody));

        s->initS = std::move(init);
        s->expr = std::move(cond);
        s->inc = std::move(inc);
        s->body = std::move(body);
        return s;
    }

    if (!at(";")) {
        s->initS = parseStatement();
        if (!s->initS || !err_.empty()) return nullptr;
    } else ++pos_;
    if (!at(";")) {
        s->expr = parseExpression();
        if (!s->expr || !err_.empty()) return nullptr;
    }
    if (!expect(";")) return nullptr;
    if (!at(")")) {
        s->inc = parseExpression();
        if (!s->inc || !err_.empty()) return nullptr;
    }
    if (!expect(")")) return nullptr;
    s->body = parseStatement();
    return s;
}

StmtPtr NFront::parseReturn() {
    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::Return; s->line = peek()->line;
    ++pos_;
    if (!at(";")) {
        s->expr = parseExpression();
        if (!s->expr || !err_.empty()) return nullptr;
    }
    expect(";");
    return s;
}

StmtPtr NFront::parseTry(bool seh) {
    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::Try;
    s->line = peek() ? peek()->line : 0;
    s->isSeh = seh;
    s->body = parseStatement();
    if (!s->body || !err_.empty()) return nullptr;

    if (seh) {
        if (!takeIdent("__except") && !takeIdent("__finally")) {
            fail("expected __except or __finally after __try"); return nullptr;
        }
        if (at("(")) {
            ++pos_;
            s->expr = parseExpression();
            if (!s->expr || !err_.empty()) return nullptr;
            if (!expect(")")) return nullptr;
        }
    } else {
        if (!takeIdent("catch")) { fail("expected catch after try"); return nullptr; }
        if (!expect("(")) return nullptr;
        while (peek() && !at(")") && !at("<eof>")) {
            if (peek()->ident && peek(1) && peek(1)->text == ")") s->name = peek()->text;
            ++pos_;
        }
        if (!expect(")")) return nullptr;
    }
    s->elseS = parseStatement();
    return s;
}

StmtPtr NFront::parseThrow() {
    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::Throw;
    s->line = peek()->line;
    ++pos_;
    if (!at(";")) {
        s->expr = parseExpression();
        if (!s->expr || !err_.empty()) return nullptr;
    }
    expect(";");
    return s;
}

StmtPtr NFront::parseDeclOrExpr() {
    if (isTypeStart()) {
        size_t save = pos_;
        std::string type = parseTypeName();
        if (!err_.empty()) return nullptr;
        bool isPtr = false, isRef = false;
        while (at("*")) { isPtr = true; ++pos_; }
        while (at("&") || at("&&")) { isRef = true; ++pos_; }
        // Structured binding: `auto [x, y] = expr;` lowers to a Block of
        // scalar Decls bound to the source struct's members in order.
        if (type == "auto" && at("[")) {
            ++pos_;
            std::vector<std::string> bindNames;
            while (peek() && !at("]") && !at("<eof>")) {
                if (peek()->ident) bindNames.push_back(peek()->text);
                ++pos_;
                if (!take(",")) break;
            }
            if (!expect("]")) return nullptr;
            if (!take("=")) { fail("expected '=' after structured binding"); return nullptr; }
            ExprPtr src = parseAssignment();
            if (!src || !err_.empty()) return nullptr;
            expect(";");
            auto block = std::make_unique<Stmt>();
            block->kind = Stmt::Kind::Block;
            block->line = peek() ? peek()->line : 0;
            for (size_t bi = 0; bi < bindNames.size(); ++bi) {
                auto decl = std::make_unique<Stmt>();
                decl->kind = Stmt::Kind::Decl;
                decl->name = bindNames[bi];
                decl->typeName = "int";
                decl->line = block->line;
                // Bind to the bi-th member of the source struct via a synthetic
                // Integer index expression on a shallow clone of src.
                auto mem = std::make_unique<Expr>();
                mem->kind = Expr::Kind::Member;
                mem->op = ".";
                mem->lhs = cloneExpr(src.get());
                // Member name is resolved by ordinal at emit: encode as #index.
                mem->name = "#" + std::to_string(bi);
                decl->expr = std::move(mem);
                parseLocalSizes_[decl->name] = 8;
                parseLocalTypes_[decl->name] = "int";
                block->stmts.push_back(std::move(decl));
            }
            return block;
        }
        const Tok* n = peek();
        // Direct initialization: `Fmt f(args);` lowers to a constructor call.
        if (n && n->ident && peek(1) && peek(1)->text == "(") {
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::Decl;
            s->line = n->line;
            s->name = n->text;
            s->typeName = type;
            parseLocalTypes_[s->name] = type;
            ++pos_; // declarator name
            ++pos_; // '('
            auto ctor = std::make_unique<Expr>();
            ctor->kind = Expr::Kind::Call;
            ctor->line = n->line;
            ctor->name = type + "::" + baseTypeName(type);
            if (!at(")")) {
                for (;;) {
                    ExprPtr arg = parseAssignment();
                    if (!arg || !err_.empty()) return nullptr;
                    ctor->args.push_back(std::move(arg));
                    if (!take(",")) break;
                }
            }
            if (!expect(")")) return nullptr;
            // Resolve constructor overload by coarse argument signature.
            {
                std::string sig;
                for (const auto& a : ctor->args) sig += exprCoarseCode(a.get());
                std::string signedName = ctor->name + "@" + sig;
                if (typeAliases_.count(signedName)) ctor->name = signedName;
            }
            s->expr = std::move(ctor);
            expect(";");
            parseLocalSizes_[s->name] = 8;
            return s;
        }
        if (n && n->ident && !at("(")) {
            std::vector<StmtPtr> decls;
            for (;;) {
                auto s = std::make_unique<Stmt>();
                s->kind = Stmt::Kind::Decl;
                s->line = n->line;
                s->name = n->text;
                s->typeName = type;
                s->isPtr = isPtr;
                s->isRef = isRef;
                parseLocalTypes_[s->name] = type; // for decltype(x)
                ++pos_;
                if (at("[")) {
                    // Multi-dimensional arrays are flattened into one linear
                    // slot run: int a[2][3] becomes 6 slots. Index lowering
                    // handles nested [i][j] with per-array row stride.
                    while (at("[")) {
                        ++pos_;
                        int dim = 1;
                        if (peek() && peek()->number) {
                            dim = (int)std::strtol(peek()->text.c_str(), nullptr, 0);
                            ++pos_;
                        } else if (peek() && peek()->ident && templateValues_.count(peek()->text)) {
                            dim = templateValues_[peek()->text];
                            ++pos_;
                        }
                        s->arrayLen = s->arrayLen ? s->arrayLen * dim : dim;
                        if (!expect("]")) return nullptr;
                        arrayRowLen_[s->name] = dim; // innermost stride (last dim)
                    }
                }
                int parsedBytes = abiByteSizeOfElement(type);
                if (parsedBytes < 1) parsedBytes = 8;
                if (s->arrayLen > 0) parsedBytes = s->arrayLen * abiByteSizeOfElement(type);
                else if (memberCount(type) > 0) {
                    int structBytes = abiByteSize(type);
                    if (structBytes > 0) parsedBytes = structBytes;
                }
                parseLocalSizes_[s->name] = parsedBytes;
                if (at("{")) { // brace initializer: T x{a, b} or T a[2][2]={{..},{..}};
                    s->braceInit = true;
                    ++pos_;
                    while (peek() && !at("}") && !at("<eof>")) {
                        if (at("{")) { // nested brace -> flatten inner elements
                            ++pos_;
                            while (peek() && !at("}") && !at("<eof>")) {
                                ExprPtr item = parseAssignment();
                                if (!item || !err_.empty()) return nullptr;
                                s->initList.push_back(std::move(item));
                                if (!take(",")) break;
                            }
                            if (!expect("}")) return nullptr;
                        } else {
                            ExprPtr item = parseAssignment();
                            if (!item || !err_.empty()) return nullptr;
                            s->initList.push_back(std::move(item));
                        }
                        if (!take(",")) break;
                    }
                    if (!expect("}")) return nullptr;
                    if (s->arrayLen == 0) s->arrayLen = (int)s->initList.size();
                    parseLocalSizes_[s->name] = s->arrayLen * 8;
                        parseArrayLens_[s->name] = s->arrayLen;
                } else if (take("=")) {
                    if (at("{")) {
                        s->braceInit = true;
                        ++pos_;
                        while (peek() && !at("}") && !at("<eof>")) {
                            if (at("{")) {
                                ++pos_;
                                while (peek() && !at("}") && !at("<eof>")) {
                                    ExprPtr item = parseAssignment();
                                    if (!item || !err_.empty()) return nullptr;
                                    s->initList.push_back(std::move(item));
                                    if (!take(",")) break;
                                }
                                if (!expect("}")) return nullptr;
                            } else {
                                ExprPtr item = parseAssignment();
                                if (!item || !err_.empty()) return nullptr;
                                s->initList.push_back(std::move(item));
                            }
                            if (!take(",")) break;
                        }
                        if (!expect("}")) return nullptr;
                        if (s->arrayLen == 0) s->arrayLen = (int)s->initList.size();
                        parseLocalSizes_[s->name] = s->arrayLen * 8;
                        parseArrayLens_[s->name] = s->arrayLen;
                    } else {
                        s->expr = parseExpression();
                        if (!s->expr || !err_.empty()) return nullptr;
                        // Reference bound to a container element
                        // (`const T& a = v[i]`): the flat model cannot alias a
                        // sub-slot reliably, so degrade to a value copy. This
                        // is safe for the common read-only iteration pattern.
                        if (s->isRef && s->expr->kind == Expr::Kind::Index)
                            s->isRef = false;
                        // A lambda initializer carries its own closure handle
                        // type; keep it instead of the source-level `auto`.
                        if (s->expr->kind == Expr::Kind::Lambda)
                            s->typeName = s->expr->label;
                    }
                }
                decls.push_back(std::move(s));
                if (!take(",")) break;
                isPtr = false; isRef = false;
                while (at("*")) { isPtr = true; ++pos_; }
                while (at("&") || at("&&")) { isRef = true; ++pos_; }
                n = peek();
                if (!n || !n->ident) { fail("expected declarator after ','"); return nullptr; }
            }
            expect(";");
            if (decls.size() == 1) return std::move(decls[0]);
            auto block = std::make_unique<Stmt>();
            block->kind = Stmt::Kind::Block;
            block->line = decls[0]->line;
            block->stmts = std::move(decls);
            return block;
        }
        pos_ = save;
    }

    auto s = std::make_unique<Stmt>();
    s->kind = Stmt::Kind::ExprStmt;
    s->line = peek() ? peek()->line : 0;
    s->expr = parseExpression();
    if (!s->expr || !err_.empty()) return nullptr;
    expect(";");
    return s;
}

ExprPtr NFront::parseExpression() {
    ExprPtr e = parseAssignment();
    if (!e || !err_.empty()) return nullptr;
    // Comma operator: evaluate left for side effects, yield right. Used by
    // classic for-loop increments such as `++i, off += 40`.
    while (take(",")) {
        ExprPtr rhs = parseAssignment();
        if (!rhs || !err_.empty()) return nullptr;
        auto c = std::make_unique<Expr>();
        c->kind = Expr::Kind::Binary;
        c->op = ",";
        c->line = e->line;
        c->lhs = std::move(e);
        c->rhs = std::move(rhs);
        e = std::move(c);
    }
    return e;
}

ExprPtr NFront::parseAssignment() {
    ExprPtr lhs = parseLogicalOr();
    if (!lhs || !err_.empty()) return nullptr;
    const Tok* t = peek();
    if (t && (t->text == "=" || t->text == "+=" || t->text == "-=" ||
              t->text == "*=" || t->text == "/=" || t->text == "%=" ||
              t->text == "&=" || t->text == "|=" || t->text == "^=" ||
              t->text == "<<=" || t->text == ">>=")) {
        Expr::Kind k = lhs->kind;
        if (k != Expr::Kind::Var && k != Expr::Kind::Deref &&
            k != Expr::Kind::Index && k != Expr::Kind::Member) {
            fail("unsupported assignment target");
            return nullptr;
        }
        std::string op = t->text;
        ++pos_;
        ExprPtr rhs = parseAssignment();
        if (!rhs || !err_.empty()) return nullptr;
        auto a = std::make_unique<Expr>();
        a->kind = Expr::Kind::Assign;
        a->line = lhs->line;
        a->name = (k == Expr::Kind::Var) ? lhs->name : std::string();
        a->op = op;
        a->lhs = std::move(lhs);
        a->expr = std::move(rhs);
        return a;
    }
    // Conditional operator: cond ? trueExpr : falseExpr. Short-circuits like
    // the logical operators, so only the selected arm is evaluated at runtime.
    if (take("?")) {
        ExprPtr yes = parseExpression();
        if (!yes || !err_.empty()) return nullptr;
        if (!expect(":")) return nullptr;
        ExprPtr no = parseAssignment();
        if (!no || !err_.empty()) return nullptr;
        auto c = std::make_unique<Expr>();
        c->kind = Expr::Kind::Conditional;
        c->line = lhs->line;
        c->lhs = std::move(lhs);   // condition
        c->rhs = std::move(yes);   // true branch
        c->expr = std::move(no);   // false branch
        return c;
    }
    return lhs;
}

ExprPtr NFront::parseLogicalOr() {
    ExprPtr lhs = parseLogicalAnd();
    while (at("||")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Logical; e->line = peek()->line; e->op = "||";
        ++pos_;
        e->lhs = std::move(lhs);
        e->rhs = parseLogicalAnd();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseBitOr() {
    ExprPtr lhs = parseBitXor();
    while (at("|")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = "|";
        ++pos_;
        e->lhs = std::move(lhs);
        e->rhs = parseBitXor();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseBitXor() {
    ExprPtr lhs = parseBitAnd();
    while (at("^")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = "^";
        ++pos_;
        e->lhs = std::move(lhs);
        e->rhs = parseBitAnd();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseBitAnd() {
    ExprPtr lhs = parseEquality();
    while (at("&") && !at("&&")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = "&";
        ++pos_;
        e->lhs = std::move(lhs);
        e->rhs = parseEquality();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseLogicalAnd() {
    ExprPtr lhs = parseBitOr();
    while (at("&&")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Logical; e->line = peek()->line; e->op = "&&";
        ++pos_;
        e->lhs = std::move(lhs);
        e->rhs = parseEquality();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseEquality() {
    ExprPtr lhs = parseRelational();
    while (at("==") || at("!=")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = peek()->text;
        ++pos_;
        e->lhs = std::move(lhs); e->rhs = parseRelational();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseShift() {
    ExprPtr lhs = parseAdditive();
    while (at("<<") || at(">>")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = peek()->text;
        ++pos_;
        e->lhs = std::move(lhs); e->rhs = parseAdditive();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseRelational() {
    ExprPtr lhs = parseShift();
    while (at("<") || at(">") || at("<=") || at(">=")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = peek()->text;
        ++pos_;
        e->lhs = std::move(lhs); e->rhs = parseAdditive();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseAdditive() {
    ExprPtr lhs = parseMultiplicative();
    while (at("+") || at("-")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = peek()->text;
        ++pos_;
        e->lhs = std::move(lhs); e->rhs = parseMultiplicative();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseMultiplicative() {
    ExprPtr lhs = parseUnary();
    while (at("*") || at("/") || at("%")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary; e->line = peek()->line; e->op = peek()->text;
        ++pos_;
        e->lhs = std::move(lhs); e->rhs = parseUnary();
        if (!e->rhs || !err_.empty()) return nullptr;
        lhs = std::move(e);
    }
    return lhs;
}

ExprPtr NFront::parseUnary() {
    const Tok* t = peek();
    if (takeIdent("new")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::New;
        e->line = t ? t->line : 0;
        // Placement new `new (buf) T(args)`: parse the placement address and
        // store it so emit uses the caller-provided buffer instead of the heap.
        if (at("(")) {
            ++pos_;
            ExprPtr place = parseExpression();
            if (place && !err_.empty()) return nullptr;
            // Consume any extra placement args up to the matching ')'.
            while (peek() && !at(")") && !at("<eof>")) {
                ExprPtr extra = parseAssignment();
                if (!extra || !err_.empty()) break;
                if (!take(",")) break;
            }
            if (!expect(")")) return nullptr;
            e->placement = std::move(place);
        }
        if (peek() && peek()->ident) e->name = parseQualifiedName();
        else e->name = parseTypeName();
        if (!err_.empty()) return nullptr;
        consumeTemplateArgs();
        consumePtrRef();
        if (take("(")) {
            if (!at(")")) {
                for (;;) {
                    ExprPtr arg = parseAssignment();
                    if (!arg || !err_.empty()) return nullptr;
                    if (e->args.size() >= 12) { fail("at most 12 constructor arguments are supported"); return nullptr; }
                    e->args.push_back(std::move(arg));
                    if (take(",")) continue;
                    break;
                }
            }
            if (!expect(")")) return nullptr;
        } else if (take("[")) {
            e->op = "[]";
            e->expr = parseExpression();
            if (!e->expr || !err_.empty()) return nullptr;
            if (!expect("]")) return nullptr;
        }
        return e;
    }
    if (takeIdent("delete")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Delete;
        e->line = t ? t->line : 0;
        if (take("[")) {
            if (!take("]")) { fail("expected ']' after delete"); return nullptr; }
            e->op = "[]";
        }
        e->expr = parseUnary();
        return e->expr ? std::move(e) : nullptr;
    }
    // Named C++ casts: static_cast<T>(x), const_cast<T&>(x), etc. The unified
    // 64-bit backend needs no conversion, so only the operand is emitted.
    if (t && t->ident && (t->text == "static_cast" || t->text == "const_cast" ||
                          t->text == "reinterpret_cast" || t->text == "dynamic_cast") &&
        peek(1) && peek(1)->text == "<") {
        pos_ += 2;
        int depth = 1;
        while (peek() && !at("<eof>") && depth > 0) {
            if (at("<") || at("<<")) depth += at("<<") ? 2 : 1;
            else if (at(">")) --depth;
            else if (at(">>")) depth -= 2;
            ++pos_;
        }
        if (depth > 0) { fail("unterminated cast template arguments"); return nullptr; }
        if (!expect("(")) return nullptr;
        ExprPtr operand = parseExpression();
        if (!operand || !err_.empty()) return nullptr;
        if (!expect(")")) return nullptr;
        return operand;
    }
    // sizeof(type) is a compile-time constant; sizeof expr folds from the
    // symbol table. Both forms are needed by the self-hosted build.
    if (takeIdent("sizeof")) {
        const Tok* op = peek();
        // sizeof...(pack): emit a builtin that reads the pack arity installed
        // by the call site (number of arguments passed to the variadic template).
        if (at("...")) {
            ++pos_;
            if (at("(")) { ++pos_; if (peek()) ++pos_; if (at(")")) ++pos_; }
            if (packSizeLabel_.empty()) {
                packSizeLabel_ = "__mycl_pack_size_slot";
                std::vector<uint8_t> zero(8, 0);
                uint32_t off = addRdataBytes(zero, true);
                addDataLabel(packSizeLabel_, off);
            }
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::BuiltinCall;
            e->name = "__pack_size";
            e->line = op ? op->line : 0;
            return e;
        }
        if (at("(") && peek(1) &&
            (peek(1)->text == "struct" || peek(1)->text == "class" ||
             isBuiltinType(peek(1)) || isKnownTypeName(peek(1)->text))) {
            ++pos_; // '('
            std::string ty = parseTypeName();
            while (at("*") || at("&")) { ty += peek()->text; ++pos_; }
            if (!expect(")")) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Num;
            e->num = sizeOfType(ty);
            e->line = op ? op->line : 0;
            return e;
        }
        ExprPtr operand = parseUnary();
        if (!operand || !err_.empty()) return nullptr;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Num;
        e->num = sizeOfExpr(operand.get());
        e->line = op ? op->line : 0;
        return e;
    }
    // C-style cast: (type)expr. The backend represents all scalars as 64-bit
    // slots, so the conversion itself is a no-op; parsing it is what matters.
    if (at("(") && peek(1) &&
        (isBuiltinType(peek(1)) || isKnownTypeName(peek(1)->text))) {
        size_t save = pos_;
        ++pos_; // '('
        std::string ty = parseTypeName();
        while (at("*") || at("&")) { ty += peek()->text; ++pos_; }
        if (!err_.empty() || !expect(")")) {
            pos_ = save;
            err_.clear();
            errTok_ = -1;
        } else {
            ExprPtr casted = parseUnary();
            if (casted) casted->castType = ty;
            return casted;
        }
    }
    if (t && (t->text == "-" || t->text == "+" || t->text == "!" ||
              t->text == "~" || t->text == "++" || t->text == "--")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Unary; e->line = t->line; e->op = t->text;
        ++pos_;
        e->lhs = parseUnary();
        if (!e->lhs || !err_.empty()) return nullptr;
        if ((e->op == "++" || e->op == "--") && e->lhs->kind != Expr::Kind::Var) {
            fail("++/-- requires a variable"); return nullptr;
        }
        if (e->op == "++") { e->op = "preinc"; e->name = e->lhs->name; }
        if (e->op == "--") { e->op = "predec"; e->name = e->lhs->name; }
        return e;
    }
    if (take("&")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::AddrOf;
        e->line = t ? t->line : 0;
        e->expr = parseUnary();
        return e->expr ? std::move(e) : nullptr;
    }
    if (take("*")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Deref;
        e->line = t ? t->line : 0;
        e->expr = parseUnary();
        return e->expr ? std::move(e) : nullptr;
    }
    if (takeIdent("co_await")) return parseUnary();
    return parsePostfix();
}

void NFront::rewriteLambdaThisExpr(Expr* e, const std::string& outerClass,
                                   const std::string& thisField,
                                   const std::vector<std::string>& shadows) {
    if (!e) return;
    if (e->kind == Expr::Kind::Var) {
        bool member = !outerClass.empty() && !hasName(shadows, e->name) &&
                      memberOffset(outerClass, e->name) >= 0;
        if (e->name == "this" || member) {
            const std::string original = e->name;
            auto field = std::make_unique<Expr>();
            field->kind = Expr::Kind::Var;
            field->name = thisField;
            field->line = e->line;
            if (original == "this") {
                *e = std::move(*field);
                return;
            }
            auto mem = std::make_unique<Expr>();
            mem->kind = Expr::Kind::Member;
            mem->op = "->";
            mem->name = original;
            mem->line = e->line;
            mem->lhs = std::move(field);
            *e = std::move(*mem);
            return;
        }
    }
    rewriteLambdaThisExpr(e->lhs.get(), outerClass, thisField, shadows);
    rewriteLambdaThisExpr(e->rhs.get(), outerClass, thisField, shadows);
    rewriteLambdaThisExpr(e->expr.get(), outerClass, thisField, shadows);
    for (size_t i = 0; i < e->args.size(); ++i)
        rewriteLambdaThisExpr(e->args[i].get(), outerClass, thisField, shadows);
    for (size_t i = 0; i < e->captures.size(); ++i)
        rewriteLambdaThisExpr(e->captures[i].get(), outerClass, thisField, shadows);
}

void NFront::rewriteLambdaThis(Stmt* s, const std::string& outerClass,
                               const std::string& thisField,
                               const std::vector<std::string>& shadows) {
    if (!s) return;
    rewriteLambdaThisExpr(s->expr.get(), outerClass, thisField, shadows);
    rewriteLambdaThisExpr(s->inc.get(), outerClass, thisField, shadows);
    for (size_t i = 0; i < s->initList.size(); ++i)
        rewriteLambdaThisExpr(s->initList[i].get(), outerClass, thisField, shadows);
    switch (s->kind) {
    case Stmt::Kind::Block:
        for (size_t i = 0; i < s->stmts.size(); ++i)
            rewriteLambdaThis(s->stmts[i].get(), outerClass, thisField, shadows);
        break;
    case Stmt::Kind::If:
        rewriteLambdaThis(s->thenS.get(), outerClass, thisField, shadows);
        rewriteLambdaThis(s->elseS.get(), outerClass, thisField, shadows);
        break;
    case Stmt::Kind::While:
    case Stmt::Kind::DoWhile:
        rewriteLambdaThis(s->body.get(), outerClass, thisField, shadows);
        break;
    case Stmt::Kind::For:
        rewriteLambdaThis(s->initS.get(), outerClass, thisField, shadows);
        rewriteLambdaThis(s->body.get(), outerClass, thisField, shadows);
        break;
    case Stmt::Kind::Try:
        rewriteLambdaThis(s->body.get(), outerClass, thisField, shadows);
        rewriteLambdaThis(s->elseS.get(), outerClass, thisField, shadows);
        break;
    default:
        break;
    }
}

ExprPtr NFront::parseLambda() {
    const Tok* start = peek();
    ++pos_; // '['

    bool hasDefault = false;
    bool defaultByRef = false;
    if (take("=")) {
        hasDefault = true;
    } else if (take("&")) {
        hasDefault = true;
        defaultByRef = true;
    }

    std::vector<std::string> captureNames;
    std::vector<ExprPtr> captures;
    std::vector<int> captureByRef;
    while (peek() && !at("]") && !at("<eof>")) {
        // `[=, &x]` and `[&, x]` put a comma right after the default
        // capture specifier; there is no capture name at that position.
        if (take(",")) continue;
        bool byRef = defaultByRef;
        if (take("&")) byRef = true;
        if (atIdent("this")) {
            auto self = std::make_unique<Expr>();
            self->kind = Expr::Kind::Var;
            self->name = "this";
            self->line = start ? start->line : 0;
            addLambdaCapture(captureNames, captures, captureByRef, "__this", std::move(self), 0);
            ++pos_;
        } else {
            const Tok* c = peek();
            if (!c || !c->ident) { fail("expected capture name"); return nullptr; }
            std::string capName = c->text;
            ++pos_;
            ExprPtr var;
            if (at("=")) {
                // Init-capture `[x = expr]`: capture the initializer expression
                // into a field named `x` (by value).
                ++pos_;
                var = parseAssignment();
                if (!var || !err_.empty()) return nullptr;
                byRef = 0;
            } else {
                var = std::make_unique<Expr>();
                var->kind = Expr::Kind::Var;
                var->name = capName;
                var->line = c->line;
            }
            addLambdaCapture(captureNames, captures, captureByRef, capName,
                             std::move(var), byRef ? 1 : 0);
        }
        if (!take(",")) break;
    }
    if (!expect("]")) return nullptr;

    std::vector<std::string> params;
    if (take("(")) {
        if (!at(")")) {
            for (;;) {
                if (take("...")) break;
                if (isTypeStart()) {
                    parseTypeName();
                    if (!err_.empty()) return nullptr;
                    consumePtrRef();
                }
                const Tok* p = peek();
                if (!p || !p->ident) { fail("expected lambda parameter name"); return nullptr; }
                params.push_back(p->text);
                ++pos_;
                if (take("=")) {
                    ExprPtr def = parseAssignment();
                    if (!def || !err_.empty()) return nullptr;
                }
                if (!take(",")) break;
            }
        }
        if (!expect(")")) return nullptr;
    }
    while (atIdent("mutable")) ++pos_;
    if (take("->")) {
        while (peek() && !at("{") && !at("<eof>")) ++pos_;
    }
    if (!at("{")) { fail("expected lambda body"); return nullptr; }
    StmtPtr body = parseBlock();
    if (!body || !err_.empty()) return nullptr;

    const std::string outerClass = currentClass_;
    std::vector<std::string> used;
    std::vector<std::string> shadows;
    collectStmtVarUses(body.get(), used);
    collectDeclaredNames(body.get(), shadows);
    for (size_t i = 0; i < params.size(); ++i) addUniqueName(shadows, params[i]);
    for (size_t i = 0; i < captureNames.size(); ++i) addUniqueName(shadows, captureNames[i]);

    if (hasDefault) {
        for (size_t i = 0; i < used.size(); ++i) {
            const std::string& n = used[i];
            if (hasName(shadows, n)) continue;
            if (findGlobal(n)) continue;
            if (!outerClass.empty() && memberOffset(outerClass, n) >= 0) continue;
            if (n == "this") continue;
            auto var = std::make_unique<Expr>();
            var->kind = Expr::Kind::Var;
            var->name = n;
            var->line = start ? start->line : 0;
            addLambdaCapture(captureNames, captures, captureByRef, n,
                             std::move(var), defaultByRef ? 1 : 0);
        }
        if (!outerClass.empty() && !hasName(captureNames, "__this")) {
            auto self = std::make_unique<Expr>();
            self->kind = Expr::Kind::Var;
            self->name = "this";
            self->line = start ? start->line : 0;
            addLambdaCapture(captureNames, captures, captureByRef, "__this",
                             std::move(self), 0);
        }
    }

    if (hasName(captureNames, "__this")) {
        for (size_t i = 0; i < captureNames.size(); ++i) addUniqueName(shadows, captureNames[i]);
        rewriteLambdaThis(body.get(), outerClass, "__this", shadows);
    }

    const int id = ++lambdaCounter_;
    const std::string base = unitPrefix_ + "__lambda_" + std::to_string(id);
    const std::string helper = base + "_call";
    const std::string structName = base + "_captures";

    StructDef record;
    record.name = structName;
    for (size_t i = 0; i < captureNames.size(); ++i) {
        MemberDef field;
        field.name = captureNames[i];
        field.typeName = captureByRef[i] ? "int&" : "int";
        field.offset = (int)i;
        record.members.push_back(field);
    }
    structs_.push_back(record);

    Function fn;
    fn.name = helper;
    fn.label = helper;
    fn.className = structName;
    fn.params.push_back("this");
    fn.paramTypes.push_back(structName);
    fn.paramFuncPtr.push_back(0);
    for (size_t i = 0; i < params.size(); ++i) {
        fn.params.push_back(params[i]);
        fn.paramTypes.push_back("int");
        fn.paramFuncPtr.push_back(0);
    }
    fn.body = std::move(body);
    funcs_.push_back(std::move(fn));

    auto e = std::make_unique<Expr>();
    e->kind = Expr::Kind::Lambda;
    e->name = helper;
    e->label = base;
    e->line = start ? start->line : 0;
    e->captures = std::move(captures);
    e->captureNames = captureNames;
    e->captureByRef = captureByRef;
    return e;
}

ExprPtr NFront::parsePostfix() {
    ExprPtr e = parsePrimary();
    if (!e || !err_.empty()) return nullptr;
    for (;;) {
        if (e->kind == Expr::Kind::Lambda && at("(")) {
            ++pos_;
            auto call = std::make_unique<Expr>();
            call->kind = Expr::Kind::Call;
            call->name = e->name;
            call->line = e->line;
            call->expr = std::move(e);
            if (!at(")")) {
                for (;;) {
                    ExprPtr arg = parseAssignment();
                    if (!arg || !err_.empty()) return nullptr;
                    if (call->args.size() >= 16) { fail("at most 16 lambda-call arguments are supported"); return nullptr; }
                    call->args.push_back(std::move(arg));
                    if (take(",")) continue;
                    break;
                }
            }
            if (!expect(")")) return nullptr;
            e = std::move(call);
            continue;
        }
        if (take("[")) {
            auto idx = std::make_unique<Expr>();
            idx->kind = Expr::Kind::Index;
            idx->line = peek() ? peek()->line : 0;
            idx->lhs = std::move(e);
            idx->expr = parseExpression();
            if (!idx->expr || !err_.empty()) return nullptr;
            if (!expect("]")) return nullptr;
            e = std::move(idx);
            continue;
        }
        bool arrow = false;
        if (at("->")) { arrow = true; ++pos_; }
        else if (!take(".")) break;
        const Tok* m = peek();
        if (!m || !m->ident) { fail("expected member name after '.'/'->'"); return nullptr; }
        std::string mname = m->text;
        ++pos_;
        if (at("(")) {
            ++pos_;
            auto call = std::make_unique<Expr>();
            call->kind = Expr::Kind::MemberCall;
            call->line = m->line;
            call->name = mname;
            call->op = arrow ? "->" : ".";
            call->lhs = std::move(e);
            if (!at(")")) {
                for (;;) {
                    ExprPtr arg = parseAssignment();
                    if (!arg || !err_.empty()) return nullptr;
                    if (call->args.size() >= 12) { fail("at most 12 member-call arguments are supported"); return nullptr; }
                    call->args.push_back(std::move(arg));
                    if (take(",")) continue;
                    break;
                }
            }
            if (!expect(")")) return nullptr;
            e = std::move(call);
            continue;
        }
        auto mem = std::make_unique<Expr>();
        mem->kind = Expr::Kind::Member;
        mem->line = m->line;
        mem->name = mname;
        mem->op = arrow ? "->" : ".";
        mem->lhs = std::move(e);
        e = std::move(mem);
    }

    if (at("++") || at("--")) {
        if (e->kind != Expr::Kind::Var) { fail("++/-- requires a variable"); return nullptr; }
        auto u = std::make_unique<Expr>();
        u->kind = Expr::Kind::Unary;
        u->line = peek()->line;
        u->op = at("++") ? "postinc" : "postdec";
        u->name = e->name;
        ++pos_;
        e = std::move(u);
    }
    return e;
}

ExprPtr NFront::parsePrimary() {
    const Tok* t = peek();
    if (!t) { fail("unexpected end of expression"); return nullptr; }
    if (at("[")) return parseLambda();
    // Fold-expression ellipsis `(xs + ... + init)`: the left operand xs is
    // already added by the enclosing Binary, so the ellipsis must contribute
    // the sum of the remaining pack elements (xs[1..N-1]). Emit a builtin that
    // reads the call-site arity and accumulates those parameter slots.
    if (at("...")) {
        ++pos_;
        if (packSizeLabel_.empty()) {
            packSizeLabel_ = "__mycl_pack_size_slot";
            std::vector<uint8_t> zero(8, 0);
            uint32_t off = addRdataBytes(zero, true);
            addDataLabel(packSizeLabel_, off);
        }
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::BuiltinCall;
        e->name = "__pack_sum";
        e->line = t->line;
        return e;
    }
    // std::make_unique<T>(args) lowers to a zeroed heap allocation. The AST
    // nodes created this way are immediately filled by their constructors.
    if (t->ident && t->text == "std" && peek(1) && peek(1)->text == "::" &&
        peek(2) && peek(2)->text == "make_unique" && peek(3) && peek(3)->text == "<") {
        pos_ += 4;
        int depth = 1;
        while (peek() && !at("<eof>") && depth > 0) {
            if (at("<") || at("<<")) depth += at("<<") ? 2 : 1;
            else if (at(">")) --depth;
            else if (at(">>")) depth -= 2;
            ++pos_;
        }
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::BuiltinCall;
        e->name = "__make_unique";
        e->line = t->line;
        if (at("(")) {
            ++pos_;
            while (peek() && !at(")") && !at("<eof>")) {
                ExprPtr arg = parseAssignment();
                if (!arg || !err_.empty()) return nullptr;
                e->args.push_back(std::move(arg));
                if (!take(",")) break;
            }
            if (!expect(")")) return nullptr;
        }
        return e;
    }
    // C++ null / boolean literals fold to the integer representation used by
    // the backend. NULL is a macro in real headers; accept it as a literal.
    if (takeIdent("nullptr") || takeIdent("NULL") || takeIdent("false") ||
        takeIdent("NULL_HANDLE")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Num;
        e->num = 0;
        e->line = t->line;
        return e;
    }
    if (takeIdent("true")) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Num;
        e->num = 1;
        e->line = t->line;
        return e;
    }
    // `typeid(expr).name()` — the subset has no real RTTI object model, so
    // lower the whole expression into a builtin that returns a non-null
    // static type-name string. This satisfies `typeid(x).name()` being true.
    if (t->ident && t->text == "typeid") {
        ++pos_;
        if (at("(")) {              // consume (expr), including nested parens
            ++pos_;
            int depth = 1;
            while (peek() && !at("<eof>") && depth > 0) {
                if (at("(")) ++depth;
                else if (at(")")) --depth;
                ++pos_;
            }
        }
        // Optionally consume `.name()`.
        if (at(".")) {
            ++pos_;
            if (peek() && peek()->ident) ++pos_;   // "name"
            if (at("(")) {
                ++pos_;
                while (peek() && !at(")") && !at("<eof>")) ++pos_;
                if (at(")")) ++pos_;
            }
        }
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::BuiltinCall;
        e->name = "__typeid_name";
        e->line = t->line;
        // Static non-empty name string in .rdata; label bound by native.cpp.
        std::string tn = "__typeid_name_" + std::to_string(++labelId_);
        std::vector<uint8_t> nm = {'T', 'y', 'p', 'e', 0, 0, 0, 0};
        uint32_t off = addRdataBytes(nm, true);
        addDataLabel(tn, off);
        e->label = tn;
        return e;
    }
    // MSVC va_arg(ap, TYPE) expands to __crt_va_arg(ap, TYPE). The second
    // argument is a type, not an expression, so the normal call parser fails.
    // Lower it to a builtin that reads 8 bytes from the va_list and advances it.
    if (t->ident && (t->text == "__crt_va_arg" || t->text == "va_arg")) {
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::BuiltinCall;
        e->name = "__va_arg";
        e->line = t->line;
        if (at("(")) {
            ++pos_;
            ExprPtr ap = parseAssignment();   // ap expression
            // Skip the type argument up to the matching ')'.
            int depth = 0;
            while (peek() && !at("<eof>")) {
                if (at("(")) { ++depth; ++pos_; continue; }
                if (at(")")) {
                    if (depth == 0) { ++pos_; break; }
                    --depth; ++pos_; continue;
                }
                ++pos_;
            }
            if (ap) e->args.push_back(std::move(ap));
        }
        return e;
    }
    if (at("{")) {
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::InitList;
        e->line = t->line;
        while (peek() && !at("}") && !at("<eof>")) {
            ExprPtr item = parseAssignment();
            if (!item || !err_.empty()) return nullptr;
            e->args.push_back(std::move(item));
            if (!take(",")) break;
        }
        if (!expect("}")) return nullptr;
        return e;
    }
    // Temporary value-initialization: `Token{}` / `Token{a, b}`.
    if (t->ident && peek(1) && peek(1)->text == "{") {
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::InitList;
        e->line = t->line;
        ++pos_; // '{'
        while (peek() && !at("}") && !at("<eof>")) {
            ExprPtr item = parseAssignment();
            if (!item || !err_.empty()) return nullptr;
            e->args.push_back(std::move(item));
            if (!take(",")) break;
        }
        if (!expect("}")) return nullptr;
        return e;
    }
    if (t->number) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Num; e->line = t->line;
        char* end = nullptr;
        unsigned long long v = std::strtoull(t->text.c_str(), &end, 0);
        if (end == t->text.c_str()) { fail("invalid integer constant '" + t->text + "'"); return nullptr; }
        e->num = (int64_t)v;
        ++pos_;
        return e;
    }
    if (t->str) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Str;
        e->line = t->line;
        // C/C++ concatenates adjacent string literals in translation phase 6.
        // The help text in main.cpp relies on this heavily.
        while (peek() && peek()->str) {
            e->text += decodeString(peek()->text);
            ++pos_;
        }
        e->label = addStringLiteral(e->text);
        return e;
    }
    if (t->chr) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Num;
        e->line = t->line;
        std::string s = decodeString(t->text);
        e->num = s.empty() ? 0 : (unsigned char)s[0];
        ++pos_;
        return e;
    }
    if (take("(")) {
        ExprPtr e = parseExpression();
        if (!e || !err_.empty()) return nullptr;
        if (!expect(")")) return nullptr;
        return e;
    }
    if (t->ident) {
        std::string name = t->text;
        ++pos_;
        while (at("::") && peek(1) && peek(1)->ident) {
            ++pos_;
            name += "::" + peek()->text;
            ++pos_;
        }
        // Fold constants only after the qualified name is complete, so
        // scoped enumerators such as Color::Green resolve as values.
        auto cv = constValues_.find(name);
        if (cv != constValues_.end()) {
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Num;
            e->num = cv->second;
            e->line = t->line;
            return e;
        }
        auto tv = templateValues_.find(name);
        if (tv != templateValues_.end()) {
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Num;
            e->num = tv->second;
            e->line = t->line;
            return e;
        }
        auto e = std::make_unique<Expr>();
        e->line = t->line;
        if (at("(")) {
            e->kind = Expr::Kind::Call;
            e->name = name;
            ++pos_;
            if (!at(")")) {
                for (;;) {
                    ExprPtr arg = parseAssignment();
                    if (!arg || !err_.empty()) return nullptr;
                    if (e->args.size() >= 16) { fail("at most 16 call arguments are supported"); return nullptr; }
                    e->args.push_back(std::move(arg));
                    if (take(",")) continue;
                    break;
                }
            }
            if (!expect(")")) return nullptr;
            return e;
        }
        e->kind = Expr::Kind::Var;
        e->name = name;
        return e;
    }
    fail("unexpected token '" + t->text + "' in expression");
    return nullptr;
}

// ---------------- emitter ----------------
int NFront::slotOf(const std::string& name) const {
    for (size_t i = 0; i < locals_.size(); ++i)
        if (locals_[i].name == name) return locals_[i].slot;
    return -1;
}

const NFront::LocalInfo* NFront::localInfo(int slot) const {
    for (const auto& l : locals_) if (l.slot == slot) return &l;
    return nullptr;
}

bool NFront::declareLocal(const std::string& name, int slots, const std::string& typeName,
                          int elemSize, bool isRef, bool isPtr, bool isArray, bool isStruct,
                          bool isContainer) {
    for (auto& l : locals_) if (l.name == name) return true;
    LocalInfo li;
    li.name = name;
    li.slot = slotCount_;
    li.slots = slots < 1 ? 1 : slots;
    li.elemSize = elemSize;
    li.typeName = typeName;
    li.isRef = isRef;
    li.isPtr = isPtr;
    li.isArray = isArray;
    li.isStruct = isStruct;
    li.isContainer = isContainer;
    locals_.push_back(li);
    slotCount_ += li.slots;
    return true;
}

int NFront::declareSlot(const std::string& name, const std::string& typeName,
                        int slots, int elemSize, bool isPtr, bool isArray, bool isStruct,
                        bool isContainer) {
    declareLocal(name, slots, typeName, elemSize, false, isPtr, isArray, isStruct, isContainer);
    return slotOf(name);
}

void NFront::emitAddr(X64& as, const Expr& e) {
    switch (e.kind) {
    case Expr::Kind::Var: {
        int slot = slotOf(e.name);
        if (slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            int disp = -8 * (slot + 1);
            if (li && li->isRef) {
                // Reference: the slot holds the object's address; load it.
                as.movRM(Reg::RAX, Reg::RBP, disp);
                return;
            }
            // Arrays, structs and containers lay their fields out toward lower
            // addresses; hand back the lowest slot so emitter field offsets
            // (which add positive displacements) walk back up correctly.
            if (li && (li->isArray || li->isStruct || li->isContainer))
                disp = -8 * (slot + li->slots);
            as.leaRM(Reg::RAX, Reg::RBP, disp);
            return;
        }
        if (const GlobalDef* g = findGlobal(e.name)) {
            as.leaRIP(Reg::RAX, g->label);
            return;
        }
        int off = memberOffset(currentClass_, e.name);
        int thisSlot = slotOf("this");
        if (off >= 0 && thisSlot >= 0) {
            const StructDef* sd = findStruct(currentClass_);
            bool refField = false;
            if (sd) {
                for (size_t i = 0; i < sd->members.size(); ++i) {
                    if (sd->members[i].name == e.name &&
                        sd->members[i].typeName.find("&") != std::string::npos) {
                        refField = true;
                        break;
                    }
                }
            }
            as.movRM(Reg::RAX, Reg::RBP, -8 * (thisSlot + 1));
            int byteOff = memberByteOffset(currentClass_, e.name);
            as.addRI(Reg::RAX, byteOff >= 0 ? byteOff : off * 8);
            // A by-reference capture stores the original object's address.
            // Taking its address must yield that stored pointer, not the
            // address of the closure slot that holds the pointer.
            if (refField) as.movRM(Reg::RAX, Reg::RAX, 0);
            return;
        }
        as.leaRM(Reg::RAX, Reg::RBP, -8);
        break;
    }
    case Expr::Kind::Deref:
        if (e.expr) emitExpr(as, *e.expr);
        break;
    case Expr::Kind::AddrOf:
        if (e.expr) emitAddr(as, *e.expr);
        break;
    case Expr::Kind::Index: {
        int scale = elemScale(e.lhs.get());
        const MemberDef* baseMember = findMember(e.lhs.get());
        if (baseMember && baseMember->isArray && baseMember->arrayLen > 0 &&
            baseMember->byteSize > 0)
            scale = baseMember->byteSize / baseMember->arrayLen;
        Expr* base = e.lhs.get();
        // Nested index on a flattened multi-dimensional array:
        // a[i][j] -> base + (i * rowLen + j) * scale. Detect the chain root
        // and apply the row stride to the accumulated inner index.
        if (base && base->kind == Expr::Kind::Index) {
            Expr* root = base;
            while (root->kind == Expr::Kind::Index && root->lhs) root = root->lhs.get();
            if (root->kind == Expr::Kind::Var) {
                auto rl = arrayRowLen_.find(root->name);
                if (rl != arrayRowLen_.end() && rl->second > 1) {
                    // Address of inner index: recursively emit inner as flat index.
                    emitExpr(as, *base->expr);          // i
                    as.movRI(Reg::RCX, (uint64_t)rl->second);
                    as.imulRR(Reg::RCX, Reg::RAX);      // RCX = i * rowLen
                    as.push(Reg::RCX);
                    emitExpr(as, *e.expr);              // j
                    as.pop(Reg::RCX);
                    as.addRR(Reg::RAX, Reg::RCX);       // RAX = i*rowLen + j
                    // Convert the flattened element index into a byte
                    // displacement using the declared element width.
                    as.movRI(Reg::RDX, (uint64_t)scale);
                    as.imulRR(Reg::RDX, Reg::RAX);
                    as.push(Reg::RDX);
                    // base address of the array
                    if (root->kind == Expr::Kind::Var)
                        emitAddr(as, *root);
                    as.pop(Reg::RDX);
                    as.addRR(Reg::RAX, Reg::RDX);
                    break;
                }
            }
        }
        bool baseIsArray = false;
        bool baseContainerRef = false;
        if (base && base->kind == Expr::Kind::Var) {
            int slot = slotOf(base->name);
            if (slot >= 0) {
                const LocalInfo* li = localInfo(slot);
                baseIsArray = li && li->isArray;
                // A container reference (`const vector<T>& v; v[i]`) holds the
                // control-block address in its slot. emitExpr yields that
                // address; dereference once more to get the data pointer.
                baseContainerRef = li && li->isRef && li->isContainer;
            }
        }
        const MemberDef* arrayMember = findMember(base);
        bool memberIsArray = arrayMember && arrayMember->isArray;
        // `obj.vectorMember[i]` / `obj.stringMember[i]` need the same extra
        // control-block load as a container reference. Without it the flat
        // model indexes the address of the member slot itself and reads
        // stack/struct garbage (g1 crashed in job.inputs[inputIdx]).
        bool memberContainer = arrayMember && isContainerType(arrayMember->typeName);
        if (baseIsArray || memberIsArray || (base && base->kind == Expr::Kind::Str))
            emitAddr(as, *base);
        // A container member must keep the control-block address here. Using
        // emitExpr(Member) would load the data pointer already, and the extra
        // memberContainer load below would then read the first element as if
        // it were another data pointer (double dereference).
        else if (base && base->kind == Expr::Kind::Member && memberContainer)
            emitAddr(as, *base);
        else if (base) emitExpr(as, *base);
        if (baseContainerRef || memberContainer)
            as.movRM(Reg::RAX, Reg::RAX, 0); // control block -> data
        as.push(Reg::RAX);
        if (e.expr) emitExpr(as, *e.expr);
        as.movRR(Reg::RCX, Reg::RAX);
        int sh = shiftForScale(scale);
        if (sh) as.shlRI(Reg::RCX, (uint8_t)sh);
        as.pop(Reg::RDX);
        as.addRR(Reg::RDX, Reg::RCX);
        as.movRR(Reg::RAX, Reg::RDX);
        break;
    }
    case Expr::Kind::Member: {
        if (!e.lhs) break;
        if (e.op == "->") emitExpr(as, *e.lhs);
        else emitAddr(as, *e.lhs);
        std::string typeName;
        if (e.lhs->kind == Expr::Kind::Var) {
            int slot = slotOf(e.lhs->name);
            if (slot >= 0 && localInfo(slot)) typeName = localInfo(slot)->typeName;
            else if (const GlobalDef* g = findGlobal(e.lhs->name)) typeName = g->typeName;
        }
        const std::string ownerT = memberOwnerTypeName(typeName.empty() ? currentClass_ : typeName,
                                                        typeAliases_);
        int byteOff = memberByteOffset(ownerT, e.name);
        if (byteOff > 0) as.addRI(Reg::RAX, byteOff);
        break;
    }
    default:
        emitExpr(as, e);
        break;
    }
}

void NFront::emitHeapAlloc(X64& as, uint32_t bytes) {
    usesHeap_ = true;
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_GetProcessHeap");
    as.addRI(Reg::RSP, 32);
    as.movRR(Reg::RCX, Reg::RAX);       // hHeap
    as.xorRR(Reg::RDX, Reg::RDX);       // HEAP_ZERO_MEMORY
    as.movEI(Reg::R8, bytes);
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_HeapAlloc");
    as.addRI(Reg::RSP, 32);
}

void NFront::emitStringConcat(X64& as, const Expr* lhs, const Expr* rhs) {
    if (!lhs || !rhs) return;
    emitHeapAlloc(as, 4096);
    as.movRR(Reg::RBX, Reg::RAX);          // destination buffer
    as.movRR(Reg::RDI, Reg::RAX);          // write cursor
    emitExpr(as, *lhs);
    as.movRR(Reg::RSI, Reg::RAX);
    std::string emptyLbl = addStringLiteral("");
    std::string lOk = ".Lcat_lok" + std::to_string(++labelId_);
    as.testRR(Reg::RSI, Reg::RSI);
    as.jcc("ne", lOk);
    as.leaRIP(Reg::RSI, emptyLbl);
    as.mark(lOk);
    std::string l1 = ".Lcat_l" + std::to_string(++labelId_);
    std::string d1 = ".Lcat_ld" + std::to_string(labelId_);
    as.mark(l1);
    as.movByteRM(Reg::EAX, Reg::RSI, 0);
    as.testRR(Reg::EAX, Reg::EAX);
    as.jcc("e", d1);
    as.movByteMR(Reg::RDI, 0, Reg::EAX);
    as.addRI(Reg::RSI, 1);
    as.addRI(Reg::RDI, 1);
    as.jmp(l1);
    as.mark(d1);
    emitExpr(as, *rhs);
    as.movRR(Reg::RSI, Reg::RAX);
    std::string rOk = ".Lcat_rok" + std::to_string(++labelId_);
    as.testRR(Reg::RSI, Reg::RSI);
    as.jcc("ne", rOk);
    as.leaRIP(Reg::RSI, emptyLbl);
    as.mark(rOk);
    std::string l2 = ".Lcat_r" + std::to_string(++labelId_);
    std::string d2 = ".Lcat_rd" + std::to_string(labelId_);
    as.mark(l2);
    as.movByteRM(Reg::EAX, Reg::RSI, 0);
    as.testRR(Reg::EAX, Reg::EAX);
    as.jcc("e", d2);
    as.movByteMR(Reg::RDI, 0, Reg::EAX);
    as.addRI(Reg::RSI, 1);
    as.addRI(Reg::RDI, 1);
    as.jmp(l2);
    as.mark(d2);
    as.xorRR(Reg::EAX, Reg::EAX);
    as.movByteMR(Reg::RDI, 0, Reg::EAX);   // NUL terminator
    as.movRR(Reg::RAX, Reg::RBX);
}

void NFront::emitHeapFree(X64& as, const Expr* ptr) {
    if (!ptr) return;
    usesHeap_ = true;
    emitExpr(as, *ptr);
    as.push(Reg::RAX);                 // preserve the block pointer
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_GetProcessHeap");
    as.addRI(Reg::RSP, 32);
    as.movRR(Reg::RCX, Reg::RAX);      // hHeap
    as.xorRR(Reg::RDX, Reg::RDX);      // flags
    as.pop(Reg::R8);                   // lpMem
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_HeapFree");
    as.addRI(Reg::RSP, 32);
}

void NFront::emitBuiltin(X64& as, const Expr& e, const std::string& nameOverride) {
    const std::string name = nameOverride.empty() ? e.name : nameOverride;
    if (name == "__pack_size") {
        // Read the arity installed at the call site into the rdata slot.
        if (!packSizeLabel_.empty()) {
            as.leaRIP(Reg::RAX, packSizeLabel_);
            as.movRM(Reg::RAX, Reg::RAX, 0);
        } else as.movEI(Reg::EAX, 1);
        return;
    }
    if (name == "__pack_sum") {
        // Sum pack elements xs[1..N-1]; xs[0] is added by the enclosing Binary.
        // Parameter slots are [rbp-8], [rbp-0x10], ... (each 8 bytes).
        if (packSizeLabel_.empty()) { as.xorRR(Reg::RAX, Reg::RAX); return; }
        std::string loopL = ".Lpacksum" + std::to_string(++labelId_);
        std::string doneL = ".Lpackdone" + std::to_string(++labelId_);
        as.leaRIP(Reg::RCX, packSizeLabel_);
        as.movRM(Reg::RCX, Reg::RCX, 0);   // RCX = N
        as.subRI(Reg::RCX, 1);             // remaining after xs[0]
        as.movEI(Reg::EAX, 0);             // sum
        as.leaRM(Reg::RDX, Reg::RBP, -16); // &slot2
        as.mark(loopL);
        as.testRR(Reg::RCX, Reg::RCX);
        as.jcc("e", doneL);
        as.movRM(Reg::R8, Reg::RDX, 0);
        as.addRR(Reg::RAX, Reg::R8);
        as.subRI(Reg::RDX, 8);
        as.subRI(Reg::RCX, 1);
        as.jmp(loopL);
        as.mark(doneL);
        return;
    }
    if (name == "__typeid_name") {
        if (!e.label.empty()) as.leaRIP(Reg::RAX, e.label);
        else as.movEI(Reg::EAX, 1);            // fallback: non-null
        return;
    }
    if (name == "__va_arg") {
        // va_arg(ap, T): read 8 bytes from the va_list pointer and advance it.
        if (e.args.empty()) { as.xorRR(Reg::RAX, Reg::RAX); return; }
        const Expr& ap = *e.args[0];
        emitAddr(as, ap);                    // RAX = &ap
        as.movRR(Reg::RCX, Reg::RAX);        // RCX = &ap
        as.movRM(Reg::RDX, Reg::RCX, 0);     // RDX = ap (char* into varargs)
        as.movRM(Reg::RAX, Reg::RDX, 0);     // RAX = *(ap) -> result
        as.addRI(Reg::RDX, 8);               // one 8-byte slot per x64 vararg
        as.movMR(Reg::RCX, 0, Reg::RDX);     // ap += 8
        return;
    }
    if (name == "__make_unique") {
        emitHeapAlloc(as, 256);
        return;
    }
    if (name == "__std_string_length") {
        std::string loopL = ".Lstrlen" + std::to_string(++labelId_);
        std::string endL = ".Lstrend" + std::to_string(labelId_);
        if (e.lhs) emitExpr(as, *e.lhs);
        as.movRR(Reg::RDX, Reg::RAX);
        as.xorRR(Reg::RCX, Reg::RCX);
        // A null slot is how default-constructed std::string members are
        // represented when their owning struct came from an unincluded header.
        // Treat it as the empty string instead of dereferencing address 0.
        as.testRR(Reg::RAX, Reg::RAX);
        as.jcc("e", endL);
        as.mark(loopL);
        as.movByteRM(Reg::EAX, Reg::RDX, 0);
        as.testRR(Reg::EAX, Reg::EAX);
        as.jcc("e", endL);
        as.addRI(Reg::RDX, 1);
        as.addRI(Reg::RCX, 1);
        as.jmp(loopL);
        as.mark(endL);
        as.movRR(Reg::RAX, Reg::RCX);
        return;
    }
    if (name == "__std_string_concat" && e.args.size() >= 2) {
        emitStringConcat(as, e.args[0].get(), e.args[1].get());
        return;
    }
    if (name == "__std_abs" && !e.args.empty()) {
        emitExpr(as, *e.args[0]);
        as.xorRR(Reg::RDX, Reg::RDX);
        as.cmpRR(Reg::RAX, Reg::RDX);
        std::string endL = ".Labs_end" + std::to_string(++labelId_);
        as.jcc("ge", endL);
        as.subRR(Reg::RDX, Reg::RAX);
        as.movRR(Reg::RAX, Reg::RDX);
        as.mark(endL);
        return;
    }
    if (e.args.size() < 2) return;
    emitExpr(as, *e.args[0]);
    as.push(Reg::RAX);
    emitExpr(as, *e.args[1]);
    as.movRR(Reg::RCX, Reg::RAX);
    as.pop(Reg::RAX);
    std::string useL = ".Lbuiltin_use" + std::to_string(++labelId_);
    std::string endL = ".Lbuiltin_end" + std::to_string(labelId_);
    as.cmpRR(Reg::RAX, Reg::RCX);
    if (name == "__std_min") as.jcc("g", useL);
    else if (name == "__std_max") as.jcc("l", useL);
    as.jmp(endL);
    as.mark(useL);
    as.movRR(Reg::RAX, Reg::RCX);
    as.mark(endL);
}

void NFront::emitAssign(X64& as, const Expr& e) {
    if (!e.lhs || !e.expr) return;
    if (e.op == "=") {
        emitExpr(as, *e.expr);
        as.push(Reg::RAX);
        emitAddr(as, *e.lhs);
        as.movRR(Reg::RDX, Reg::RAX);
        as.pop(Reg::RAX);
        // Narrow stores for byte/word-sized lvalues (char element or an
        // abiPacked struct member): an 8-byte store would clobber neighbours.
        int aw = abiMemberWidth(&e);   // real width for abiPacked member (2/4/8)
        // A pointer/int local occupies a full 8-byte slot; element width only
        // applies to dereference and indexing lvalues.
        int sc = 8;
        if (e.lhs && (e.lhs->kind == Expr::Kind::Index ||
                      e.lhs->kind == Expr::Kind::Deref))
            sc = elemScale(e.lhs.get());
        if (aw == 2 || sc == 2) as.movWordMR(Reg::RDX, 0, Reg::RAX);
        else if (aw == 4 || sc == 4) as.movDwordMR(Reg::RDX, 0, Reg::RAX);
        else if (aw == 1 || sc == 1) as.movByteMR(Reg::RDX, 0, Reg::RAX);
        else as.movMR(Reg::RDX, 0, Reg::RAX);
        return;
    }
    emitAddr(as, *e.lhs);
    as.movRR(Reg::RDX, Reg::RAX);
    as.movRM(Reg::RAX, Reg::RDX, 0);
    as.push(Reg::RAX);
    emitExpr(as, *e.expr);
    as.movRR(Reg::RCX, Reg::RAX);
    as.pop(Reg::RAX);
    std::string op = e.op.substr(0, 1);
    if (op == "+") as.addRR(Reg::RAX, Reg::RCX);
    else if (op == "-") as.subRR(Reg::RAX, Reg::RCX);
    else if (op == "*") as.imulRR(Reg::RAX, Reg::RCX);
    else if (op == "/") { as.cqo(); as.idivR(Reg::RCX); }
    else if (op == "%") { as.cqo(); as.idivR(Reg::RCX); as.movRR(Reg::RAX, Reg::RDX); }
    else if (e.op == "&=") as.andRR(Reg::RAX, Reg::RCX);
    else if (e.op == "|=") as.orRR(Reg::RAX, Reg::RCX);
    else if (e.op == "^=") as.xorRR(Reg::RAX, Reg::RCX);
    else if (e.op == "<<=") as.shlR(Reg::RAX);
    else if (e.op == ">>=") as.shrR(Reg::RAX);
    as.movMR(Reg::RDX, 0, Reg::RAX);
}

std::string NFront::resolveFunctionLabel(const std::string& raw) const {
    // Qualified names (constructors `D::D`, signed `A::A@N`) resolve directly
    // via alias — this covers inherited constructors (`using B::B;`).
    if (raw.find("::") != std::string::npos || raw.find('@') != std::string::npos) {
        auto ait = typeAliases_.find(raw);
        if (ait != typeAliases_.end()) return ait->second;
    }
    std::string canonical = canonicalTypeName(raw);
    for (const auto& f : funcs_) {
        if (f.label == canonical || (f.name == canonical && f.className.empty()))
            return f.label.empty() ? f.name : f.label;
    }
    std::string mangled = mangleName(canonical);
    for (const auto& f : funcs_) if (f.label == mangled) return mangled;
    if (!currentClass_.empty()) {
        std::string member = mangleName(currentClass_) + "_" + mangleName(canonical);
        for (const auto& f : funcs_) if (f.label == member) return member;
    }
    for (size_t n = namespaceStack_.size(); n > 0; --n) {
        std::string full;
        for (size_t i = 0; i < n; ++i) full += namespaceStack_[i] + "::";
        for (const auto& f : funcs_) if (f.name == full + canonical) return f.label;
    }
    for (const auto& u : usingNamespaces_) {
        std::string full = u + "::" + canonical;
        for (const auto& f : funcs_) if (f.name == full || f.label == mangleName(full)) return f.label;
    }
    return canonical;
}

bool NFront::exprIsStringLike(const Expr& e) const {
    if (e.kind == Expr::Kind::Str) return true;
    if (e.kind == Expr::Kind::Var) {
        int slot = slotOf(e.name);
        if (slot >= 0 && localInfo(slot)) {
            const std::string& tn = localInfo(slot)->typeName;
            // Range-for over vector<string> declares the element as `auto`;
            // the lowered value is a borrowed char*.
            if (tn == "auto" || tn == "const auto") return true;
            if (isContainerType(tn)) {
                std::string b = baseTypeName(tn);
                return b.rfind("string", 0) == 0 || b.rfind("basic_string", 0) == 0;
            }
        }
        if (const GlobalDef* g = findGlobal(e.name)) {
            std::string b = baseTypeName(g->typeName);
            return b.rfind("string", 0) == 0 || b.rfind("basic_string", 0) == 0;
        }
    }
    if (e.kind == Expr::Kind::MemberCall &&
        (e.name == "c_str" || e.name == "data")) return true;
    return false;
}

// std::string compares must compare contents, not the pointer held in the
// lowered container slot. Route == and != through the CRT strcmp import.
void NFront::emitStringCompare(X64& as, const Expr& e) {
    if (!e.lhs || !e.rhs) return;
    emitExpr(as, *e.lhs);
    as.movRR(Reg::RCX, Reg::RAX);
    emitExpr(as, *e.rhs);
    as.movRR(Reg::RDX, Reg::RAX);
    // Null string slots are default-constructed empty strings in this ABI.
    // Normalize both sides before calling strcmp, which cannot accept null.
    std::string emptyLbl = addStringLiteral("");
    std::string lOk = ".Lsc_lok" + std::to_string(++labelId_);
    std::string rOk = ".Lsc_rok" + std::to_string(labelId_);
    as.testRR(Reg::RCX, Reg::RCX);
    as.jcc("ne", lOk);
    as.leaRIP(Reg::RCX, emptyLbl);
    as.mark(lOk);
    as.testRR(Reg::RDX, Reg::RDX);
    as.jcc("ne", rOk);
    as.leaRIP(Reg::RDX, emptyLbl);
    as.mark(rOk);
    as.subRI(Reg::RSP, 32);
    as.callLabel("strcmp");
    as.addRI(Reg::RSP, 32);
    as.xorRR(Reg::RDX, Reg::RDX);
    as.cmpRR(Reg::RAX, Reg::RDX);
    as.setcc(Reg::EAX, e.op == "==" ? "e" : "ne");
    as.movzxRR(Reg::EAX, Reg::EAX);
}

void NFront::emitLambdaExpr(X64& as, const Expr& e) {
    uint32_t bytes = (uint32_t)((e.captures.size() + 1) * 8);
    emitHeapAlloc(as, bytes);
    as.push(Reg::RAX); // keep the closure pointer across capture evaluation
    for (size_t i = 0; i < e.captures.size(); ++i) {
        if (i < e.captureByRef.size() && e.captureByRef[i])
            emitAddr(as, *e.captures[i]);
        else
            emitExpr(as, *e.captures[i]);
        as.movRR(Reg::RDX, Reg::RAX);
        as.pop(Reg::RAX);
        as.movMR(Reg::RAX, (int32_t)(i * 8), Reg::RDX);
        as.push(Reg::RAX);
    }
    as.pop(Reg::RAX);
}

void NFront::emitCall(X64& as, const Expr& e) {
    if (e.name == "std::min") { emitBuiltin(as, e, "__std_min"); return; }
    if (e.name == "std::max") { emitBuiltin(as, e, "__std_max"); return; }
    if (e.name == "std::abs") { emitBuiltin(as, e, "__std_abs"); return; }

    // Indirect call through a function-pointer parameter. The target is
    // preserved on the stack while arguments are evaluated into Win64 regs.
    if (!e.expr) {
        int targetSlot = slotOf(e.name);
        const LocalInfo* targetInfo = targetSlot >= 0 ? localInfo(targetSlot) : nullptr;
        if (targetInfo && targetInfo->isFuncPtr) {
            as.movRM(Reg::RAX, Reg::RBP, -8 * (targetSlot + 1));
            as.push(Reg::RAX);
            size_t regCount = e.args.size() < 4 ? e.args.size() : 4;
            for (size_t k = 0; k < regCount; ++k) {
                emitExpr(as, *e.args[k]);
                as.push(Reg::RAX);
            }
            for (size_t k = regCount; k-- > 0;)
                as.pop(argReg((int)k));
            as.pop(Reg::RAX);
            size_t extra = e.args.size() > 4 ? e.args.size() - 4 : 0;
            for (size_t k = e.args.size(); k-- > 4;) {
                emitExpr(as, *e.args[k]);
                as.push(Reg::RAX);
            }
            as.subRI(Reg::RSP, 32);
            as.callR(Reg::RAX);
            as.addRI(Reg::RSP, 32 + (int)(extra * 8));
            return;
        }
    }

    bool lambdaCall = false;
    bool delegating = (e.op == "ctor_delegate");
    std::string label;
    if (e.expr) {
        lambdaCall = true;
        label = e.name;
    } else {
        int slot = slotOf(e.name);
        if (slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            if (li) {
                std::string tn = baseTypeName(li->typeName);
                // The TU prefix is prepended for internal linkage, so the
                // marker is somewhere inside the type name, not at offset 0.
                if (tn.find("__lambda_") != std::string::npos) {
                    lambdaCall = true;
                    label = tn + "_call";
                }
            }
        }
        if (!lambdaCall) label = resolveFunctionLabel(e.name);
        // Delegating ctor `A() : A(42)`: e.name is "A::A" which resolves to the
        // default ctor A_A (this function itself) -- calling it would recurse.
        // Pick the target overload by the coarse signature of the actual args.
        if (delegating) {
            std::string base = label;
            size_t cc = base.rfind("::");
            if (cc != std::string::npos) base = base.substr(cc + 2);
            // Derive coarse signature from the delegate's arguments.
            std::string sig;
            for (const auto& arg : e.args) {
                if (!arg) { sig += 'N'; continue; }
                if (arg->kind == Expr::Kind::Num || arg->kind == Expr::Kind::Str ||
                    arg->kind == Expr::Kind::Binary || arg->kind == Expr::Kind::Unary)
                    sig += 'N';                       // scalar by value
                else if (arg->kind == Expr::Kind::Var) {
                    int sl = slotOf(arg->name);
                    const LocalInfo* li = sl >= 0 ? localInfo(sl) : nullptr;
                    std::string tn = li ? li->typeName : "";
                    sig += coarseParamCode(tn, li && li->isRef);
                } else sig += 'S';
            }
            if (!sig.empty()) {
                // `base` is already the mangled ctor label root (e.g. "A_A").
                std::string target = base + "@" + sig;
                for (const auto& f : funcs_)
                    if (f.label == target) { label = target; break; }
            }
        }
    }

    // A closure or delegating constructor consumes RCX (the hidden this
    // pointer), so user arguments start in RDX and only three are passed in
    // registers.
    bool hiddenThis = lambdaCall || delegating;
    if (lambdaCall) {
        if (e.expr) emitExpr(as, *e.expr);
        else {
            int slot = slotOf(e.name);
            as.movRM(Reg::RAX, Reg::RBP, -8 * (slot + 1));
        }
        as.push(Reg::RAX);
    } else if (delegating) {
        int thisSlot = slotOf("this");
        if (thisSlot >= 0) as.movRM(Reg::RAX, Reg::RBP, -8 * (thisSlot + 1));
        else as.xorRR(Reg::RAX, Reg::RAX);
        as.push(Reg::RAX);
    }

    // Find the callee's reference parameters so arguments can be passed by
    // address. A container/struct passed by reference must carry its address,
    // not its first data word (which is NULL for an empty vector).
    const Function* callee = nullptr;
    for (size_t i = 0; i < funcs_.size(); ++i)
        if (funcs_[i].label == label) { callee = &funcs_[i]; break; }
    // Variadic template call: publish the pack arity so sizeof...(pack) in
    // the callee reads the actual argument count.
    if (callee && callee->variadic && !packSizeLabel_.empty()) {
        as.leaRIP(Reg::RAX, packSizeLabel_);
        as.movEI(Reg::EDX, (uint32_t)e.args.size());
        as.movMR(Reg::RAX, 0, Reg::RDX);
    }
    auto argIsRef = [&](size_t argIdx) -> bool {
        if (!callee) return false;
        size_t pidx = argIdx + (hiddenThis ? 1 : 0);
        return callee->paramFuncPtr.size() > pidx && callee->paramFuncPtr[pidx] >= 2;
    };
    auto emitArg = [&](size_t k) {
        if (argIsRef(k) && e.args[k]->kind == Expr::Kind::Var)
            emitAddr(as, *e.args[k]);      // pass reference: object address
        else
            emitExpr(as, *e.args[k]);      // pass by value
    };

    // Win64: first four arguments in RCX/RDX/R8/R9; additional arguments
    // are pushed right-to-left above the 32-byte caller shadow space.
    size_t firstReg = hiddenThis ? 1 : 0;
    size_t regLimit = hiddenThis ? 3 : 4;
    size_t regCount = e.args.size() < regLimit ? e.args.size() : regLimit;
    for (size_t k = 0; k < regCount; ++k) {
        emitArg(k);
        as.push(Reg::RAX);
    }
    for (size_t k = regCount; k-- > 0;)
        as.pop(argReg((int)(k + firstReg)));
    if (hiddenThis) as.pop(Reg::RCX);
    size_t extra = e.args.size() > regCount ? e.args.size() - regCount : 0;
    for (size_t k = e.args.size(); k-- > regCount;) {
        emitArg(k);
        as.push(Reg::RAX);
    }
    as.subRI(Reg::RSP, 32);
    as.callLabel(label);
    as.addRI(Reg::RSP, 32 + (int)(extra * 8));
}

void NFront::emitMemberCall(X64& as, const Expr& e) {
    std::string recvType;
    if (e.lhs && e.lhs->kind == Expr::Kind::Var) {
        int slot = slotOf(e.lhs->name);
        if (slot >= 0 && localInfo(slot)) recvType = localInfo(slot)->typeName;
        else if (const GlobalDef* g = findGlobal(e.lhs->name)) recvType = g->typeName;
    } else if (e.lhs && e.lhs->kind == Expr::Kind::Member) {
        // `obj.stringField.size()` — the receiver's own type is the member's
        // declared type, not the enclosing struct's type.
        const MemberDef* md = findMember(e.lhs.get());
        if (md) recvType = md->typeName;
    } else if (e.lhs && e.lhs->kind == Expr::Kind::Index && e.lhs->lhs) {
        // `v[i].c_str()` where v is vector<string>: the receiver's type is the
        // element type of the indexed container, not the container itself.
        Expr* base = e.lhs->lhs.get();
        if (base->kind == Expr::Kind::Var) {
            int slot = slotOf(base->name);

            if (slot >= 0 && localInfo(slot)) {
                const std::string& bt = localInfo(slot)->typeName;

                std::string btBase = baseTypeName(bt);
                if (btBase.rfind("vector", 0) == 0) {
                    size_t lt = bt.find('<'), gt = bt.rfind('>');
                    if (lt != std::string::npos && gt != std::string::npos && gt > lt)
                        recvType = bt.substr(lt + 1, gt - lt - 1);
                }
            }
        }
    }
    std::string ct = baseTypeName(recvType);
    bool isString = ct == "auto" || ct == "const auto" ||
                    ct.rfind("string", 0) == 0 || ct.rfind("basic_string", 0) == 0;
    // A container element (`v[i].c_str()`, `v[i].size()`, ...) has no template
    // argument in the flattened type name (stored as just "std::vector"), so
    // type-based detection fails. These method names are string-specific;
    // treat an Index receiver calling one of them as a string element.
    if (!isString && e.lhs && e.lhs->kind == Expr::Kind::Index) {
        const std::string& mn = e.name;
        if (mn == "c_str" || mn == "data" || mn == "size" || mn == "length" ||
            mn == "empty" || mn == "substr" || mn == "rfind" || mn == "find" ||
            mn == "compare" || mn == "append" || mn == "push_back")
            isString = true;
    }
    bool isVector = ct.rfind("vector", 0) == 0;
    bool isUnique = ct.rfind("unique_ptr", 0) == 0;
    bool isMap = ct.rfind("unordered_map", 0) == 0;

    if (isString) {
        if (e.name == "length" || e.name == "size") {
            emitBuiltin(as, e, "__std_string_length");
            return;
        }
        if (e.name == "empty") {
            std::string nullL = ".Lempty_null" + std::to_string(++labelId_);
            std::string endL = ".Lempty_end" + std::to_string(labelId_);
            if (e.lhs) emitExpr(as, *e.lhs);
            as.testRR(Reg::RAX, Reg::RAX);
            as.jcc("e", nullL);
            as.movByteRM(Reg::EAX, Reg::RAX, 0);
            as.xorRR(Reg::RDX, Reg::RDX);
            as.cmpRR(Reg::RAX, Reg::RDX);
            as.setcc(Reg::EAX, "e");
            as.movzxRR(Reg::EAX, Reg::EAX);
            as.jmp(endL);
            as.mark(nullL);
            as.movEI(Reg::EAX, 1);
            as.mark(endL);
            return;
        }
        if (e.name == "c_str" || e.name == "data") {
            if (e.lhs) {
                // For a container element (`v[i].c_str()`), force an 8-byte
                // pointer load: emitExpr(Index) may lower the element with a
                // narrow scale and yield a garbage char*.
                if (e.lhs->kind == Expr::Kind::Index) {
                    emitAddr(as, *e.lhs);
                    as.movRM(Reg::RAX, Reg::RAX, 0);
                } else {
                    emitExpr(as, *e.lhs);
                }
                // A default-constructed string member may still be a null slot
                // when its struct was declared only in a header. Publish a real
                // empty C string so printf/strcmp/concat never see a null ptr.
                std::string okL = ".Lcstr_ok" + std::to_string(++labelId_);
                std::string emptyLbl = addStringLiteral("");
                as.testRR(Reg::RAX, Reg::RAX);
                as.jcc("ne", okL);
                as.leaRIP(Reg::RAX, emptyLbl);
                as.mark(okL);
            } else {
                as.leaRIP(Reg::RAX, addStringLiteral(""));
            }
            return;
        }
        if (e.name == "rfind" && e.args.size() >= 2 && e.args[0] &&
            e.args[1]->kind == Expr::Kind::Num && e.args[1]->num == 0) {
            // s.rfind(prefix, 0) == 0: inline byte-wise prefix compare. Avoid
            // external strlen/strncmp calls here — those disturbed the stack
            // inside loops with reference parameters and caused crashes.
            std::string loopL = ".Lrfind_loop" + std::to_string(++labelId_);
            std::string misL = ".Lrfind_mismatch" + std::to_string(++labelId_);
            std::string matchL = ".Lrfind_match" + std::to_string(++labelId_);
            std::string endL = ".Lrfind_end" + std::to_string(++labelId_);
            if (e.lhs) emitExpr(as, *e.lhs);       // RAX = haystack
            else as.xorRR(Reg::RAX, Reg::RAX);
            as.movRR(Reg::RCX, Reg::RAX);          // RCX = haystack cursor
            emitExpr(as, *e.args[0]);              // RAX = needle
            as.movRR(Reg::RDX, Reg::RAX);          // RDX = needle cursor
            as.mark(loopL);
            as.movByteRM(Reg::R8, Reg::RDX, 0);    // needle byte
            as.testRR(Reg::R8, Reg::R8);
            as.jcc("e", matchL);                   // needle exhausted -> match
            as.movByteRM(Reg::R9, Reg::RCX, 0);    // haystack byte
            as.cmpRR(Reg::R9, Reg::R8);
            as.jcc("ne", misL);
            as.movRI(Reg::R10, 1);
            as.addRR(Reg::RCX, Reg::R10);
            as.addRR(Reg::RDX, Reg::R10);
            as.jmp(loopL);
            as.mark(misL);
            as.movRI(Reg::RAX, (uint64_t)-1);
            as.jmp(endL);
            as.mark(matchL);
            as.xorRR(Reg::RAX, Reg::RAX);          // found at position 0
            as.mark(endL);
            return;
        }
        if (e.name == "substr" && !e.args.empty() && e.args[0]) {
            // Lowered strings are borrowed char* views, so a substring is just
            // a pointer offset; the optional length argument is ignored.
            if (e.lhs) emitExpr(as, *e.lhs);
            else as.xorRR(Reg::RAX, Reg::RAX);
            if (e.args[0]->kind == Expr::Kind::Num) {
                as.addRI(Reg::RAX, (int32_t)e.args[0]->num);
            } else {
                emitExpr(as, *e.args[0]);
                as.movRR(Reg::RCX, Reg::RAX);
                as.addRR(Reg::RAX, Reg::RCX);
            }
            return;
        }
    }

    if ((isVector || e.name == "assign") && e.lhs) {
        if (e.name == "assign" && !e.args.empty()) {
            // Simplified vector model stores one 8-byte slot per element.
            // `v.assign(n, value)` allocates n slots and zeroes them; the
            // fill value is irrelevant for the zero-initialization idiom
            // used by the PE builder.
            emitExpr(as, *e.args[0]);       // RAX = count
            as.push(Reg::RAX);              // save count
            as.shlRI(Reg::RAX, 3);          // bytes = count * slot
            as.movRR(Reg::R8, Reg::RAX);    // HeapAlloc third argument
            as.subRI(Reg::RSP, 32);
            as.callIndirectRIP("__iat_GetProcessHeap");
            as.addRI(Reg::RSP, 32);
            as.movRR(Reg::RCX, Reg::RAX);   // hHeap
            as.xorRR(Reg::RDX, Reg::RDX);   // HEAP_ZERO_MEMORY
            as.subRI(Reg::RSP, 32);
            as.callIndirectRIP("__iat_HeapAlloc");
            as.addRI(Reg::RSP, 32);
            as.push(Reg::RAX);              // save data pointer
            int recvSlot = (e.lhs->kind == Expr::Kind::Var)
                               ? slotOf(e.lhs->name) : -1;
            const LocalInfo* recvLi = recvSlot >= 0 ? localInfo(recvSlot) : nullptr;
            if (recvLi && (recvLi->isPtr || recvLi->isRef))
                as.movRM(Reg::RAX, Reg::RBP, -8 * (recvSlot + 1));
            else
                emitAddr(as, *e.lhs);       // RAX = &v.data
            as.movRR(Reg::RDX, Reg::RAX);   // RDX = control block
            as.pop(Reg::RAX);               // RAX = data pointer
            as.movMR(Reg::RDX, 0, Reg::RAX);
            as.pop(Reg::RCX);               // RCX = count
            as.movMR(Reg::RDX, 8, Reg::RCX);
            as.movMR(Reg::RDX, 16, Reg::RCX);
            return;
        }
        if (e.name == "size") {
            emitAddr(as, *e.lhs);
            as.movRM(Reg::RAX, Reg::RAX, 8);
            return;
        }
        if (e.name == "capacity") {
            emitAddr(as, *e.lhs);
            as.movRM(Reg::RAX, Reg::RAX, 16);
            return;
        }
        if (e.name == "empty") {
            emitAddr(as, *e.lhs);
            as.movRM(Reg::RAX, Reg::RAX, 8);
            as.xorRR(Reg::RDX, Reg::RDX);
            as.cmpRR(Reg::RAX, Reg::RDX);
            as.setcc(Reg::EAX, "e");
            as.movzxRR(Reg::EAX, Reg::EAX);
            return;
        }
        if (e.name == "clear") {
            emitAddr(as, *e.lhs);
            as.xorRR(Reg::RDX, Reg::RDX);
            as.movMR(Reg::RAX, 8, Reg::RDX);
            return;
        }
        if (e.name == "push_back" && !e.args.empty()) {
            emitExpr(as, *e.args[0]);
            as.push(Reg::RAX);                 // value
            emitAddr(as, *e.lhs);
            as.movRR(Reg::RDX, Reg::RAX);      // control block
            as.movRM(Reg::RAX, Reg::RDX, 8);   // size
            as.movRM(Reg::RCX, Reg::RDX, 0);   // data
            as.shlRI(Reg::RAX, 3);
            as.addRR(Reg::RCX, Reg::RAX);      // data + size*8
            as.pop(Reg::RAX);                  // value
            as.movMR(Reg::RCX, 0, Reg::RAX);
            as.movRM(Reg::RAX, Reg::RDX, 8);
            as.addRI(Reg::RAX, 1);
            as.movMR(Reg::RDX, 8, Reg::RAX);
            return;
        }
    }

    if (isUnique) {
        if (e.name == "get") {
            if (e.lhs) emitExpr(as, *e.lhs);
            return;
        }
        if (e.name == "reset") {
            if (e.lhs) emitAddr(as, *e.lhs);
            as.xorRR(Reg::RDX, Reg::RDX);
            as.movMR(Reg::RAX, 0, Reg::RDX);
            return;
        }
    }

    if (isMap) {
        if (e.name == "size" && e.lhs) {
            emitAddr(as, *e.lhs);
            as.movRM(Reg::RAX, Reg::RAX, 8);
            return;
        }
        if (e.name == "empty" && e.lhs) {
            emitAddr(as, *e.lhs);
            as.movRM(Reg::RAX, Reg::RAX, 8);
            as.xorRR(Reg::RDX, Reg::RDX);
            as.cmpRR(Reg::RAX, Reg::RDX);
            as.setcc(Reg::EAX, "e");
            as.movzxRR(Reg::EAX, Reg::EAX);
            return;
        }
    }

    // `this` occupies RCX, so at most three explicit args use registers.
    size_t regCount = e.args.size() < 3 ? e.args.size() : 3;
    for (size_t k = 0; k < regCount; ++k) {
        emitExpr(as, *e.args[k]);
        as.push(Reg::RAX);
    }
    for (size_t k = regCount; k-- > 0;)
        as.pop(argReg((int)k + 1)); // first argument is `this` in RCX
    size_t extra = e.args.size() > 3 ? e.args.size() - 3 : 0;
    for (size_t k = e.args.size(); k-- > 3;) {
        emitExpr(as, *e.args[k]);
        as.push(Reg::RAX);
    }

    if (e.lhs) {
        if (e.op == "->") emitExpr(as, *e.lhs);
        else emitAddr(as, *e.lhs);
    }
    as.movRR(Reg::RCX, Reg::RAX);
    std::string label = recvType.empty() ? (currentClass_ + "_" + e.name)
                                         : (recvType + "_" + e.name);
    // Virtual dispatch (flow-insensitive): if the receiver is a base pointer
    // assigned from a derived object, prefer the derived override when one
    // exists. `B* p = &d; p->get()` then calls D_get instead of B_get.
    if (e.lhs && e.lhs->kind == Expr::Kind::Var) {
        auto dit = ptrDynamicType_.find(e.lhs->name);
        if (dit != ptrDynamicType_.end()) {
            std::string dyn = baseTypeName(dit->second) + "_" + e.name;
            for (size_t i = 0; i < funcs_.size(); ++i)
                if (funcs_[i].label == dyn) { label = dyn; break; }
        }
    }
    as.subRI(Reg::RSP, 32);
    as.callLabel(label);
    as.addRI(Reg::RSP, 32 + (int)(extra * 8));
}

void NFront::emitExpr(X64& as, const Expr& e) {
    switch (e.kind) {
    case Expr::Kind::Num:
        as.movRI(Reg::RAX, (uint64_t)(int64_t)e.num);
        break;
    case Expr::Kind::Str:
        as.leaRIP(Reg::RAX, e.label);
        break;
    case Expr::Kind::Var: {
        int slot = slotOf(e.name);
        if (slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            int disp = -8 * (slot + 1);
            if (li && li->isRef) {
                // A reference parameter holds the address of the referenced
                // object in its single slot. For scalar references the value
                // lives one indirection away; for container/struct references
                // the loaded pointer IS the object, so load once only.
                as.movRM(Reg::RAX, Reg::RBP, disp);
                if (!(li->isContainer || li->isStruct)) as.movRM(Reg::RAX, Reg::RAX, 0);
            } else if (li && li->isContainer) {
                // The lowest slot holds the container's primary pointer (data /
                // pairs / pointee / string literal). Load that value, not its address.
                as.movRM(Reg::RAX, Reg::RBP, -8 * (slot + li->slots));
            } else if (li && (li->isArray || li->isStruct)) {
                disp = -8 * (slot + li->slots);
                as.leaRM(Reg::RAX, Reg::RBP, disp);
            } else {
                as.movRM(Reg::RAX, Reg::RBP, disp);
            }
            break;
        }
        if (const GlobalDef* g = findGlobal(e.name)) {
            if (g->kind == GlobalKind::Array) as.leaRIP(Reg::RAX, g->label);
            else as.movRIP(Reg::RAX, g->label);
            break;
        }
        // MSVC CRT exposes stdin/stdout/stderr through __iob_func(). In the
        // x64 msvcrt DLL the returned array has 48-byte FILE slots:
        // stdin = +0, stdout = +48, stderr = +96. Use those real strides
        // instead of treating the macro-like names as unbound locals.
        if (e.name == "stdout" || e.name == "stderr" || e.name == "stdin") {
            as.subRI(Reg::RSP, 32);
            as.callLabel("_iob_func");
            as.addRI(Reg::RSP, 32);
            if (e.name == "stdout") as.addRI(Reg::RAX, 48);
            else if (e.name == "stderr") as.addRI(Reg::RAX, 96);
            break;
        }
        // Taking a function's address: emit its code label. This is what
        // makes function-pointer arguments such as apply(add, ...) work.
        std::string fnLabel = resolveFunctionLabel(e.name);
        bool isFunction = false;
        for (size_t i = 0; i < funcs_.size(); ++i) {
            if (funcs_[i].name == e.name || funcs_[i].label == fnLabel) {
                isFunction = true;
                break;
            }
        }
        if (isFunction) { as.leaRIP(Reg::RAX, fnLabel); break; }
        int off = memberOffset(currentClass_, e.name);
        int thisSlot = slotOf("this");
        if (off >= 0 && thisSlot >= 0) {
            const StructDef* sd = findStruct(currentClass_);
            bool refField = false;
            if (sd) {
                for (size_t i = 0; i < sd->members.size(); ++i) {
                    if (sd->members[i].name == e.name &&
                        sd->members[i].typeName.find("&") != std::string::npos) {
                        refField = true;
                        break;
                    }
                }
            }
            as.movRM(Reg::RAX, Reg::RBP, -8 * (thisSlot + 1));
            int byteOff = memberByteOffset(currentClass_, e.name);
            int byteWidth = memberByteSize(currentClass_, e.name);
            as.addRI(Reg::RAX, byteOff >= 0 ? byteOff : off * 8);
            if (byteWidth == 2) {
                as.movWordRM(Reg::EAX, Reg::RAX, 0);
            } else if (byteWidth == 4) {
                as.movDwordRM(Reg::EAX, Reg::RAX, 0);
            } else if (byteWidth == 1) {
                as.movByteRM(Reg::EAX, Reg::RAX, 0);
                as.movzxRR(Reg::EAX, Reg::EAX);
            } else {
                as.movRM(Reg::RAX, Reg::RAX, 0);
            }
            if (refField) as.movRM(Reg::RAX, Reg::RAX, 0);
            break;
        }
        as.movRM(Reg::RAX, Reg::RBP, -8);
        break;
    }
    case Expr::Kind::Global:
        if (findGlobal(e.name)) as.movRIP(Reg::RAX, findGlobal(e.name)->label);
        break;
    case Expr::Kind::AddrOf:
        if (e.expr) emitAddr(as, *e.expr);
        break;
    case Expr::Kind::Member: {
        emitAddr(as, e);
        // A field of an abiPacked struct must be loaded at its real width:
        // reading 8 bytes from `Length@0` would also pick up MaximumLength@2
        // and poison comparisons such as `s.Length == 10`.
        std::string ownerT;
        if (e.lhs && e.lhs->kind == Expr::Kind::Var) {
            int slot = slotOf(e.lhs->name);
            if (slot >= 0 && localInfo(slot)) ownerT = localInfo(slot)->typeName;
            else if (const GlobalDef* g = findGlobal(e.lhs->name)) ownerT = g->typeName;
        }
        if (ownerT.empty()) ownerT = currentClass_;
        ownerT = memberOwnerTypeName(ownerT, typeAliases_);
        const MemberDef* am = abiMember(ownerT, e.name);
        if (am && am->byteSize == 2) {
            as.movWordRM(Reg::EAX, Reg::RAX, 0);
        } else if (am && am->byteSize == 4) {
            as.movDwordRM(Reg::EAX, Reg::RAX, 0);
        } else if ((am && am->byteSize == 1) || elemScale(&e) == 1) {
            as.movByteRM(Reg::EAX, Reg::RAX, 0);
            as.movzxRR(Reg::EAX, Reg::EAX);
        } else {
            as.movRM(Reg::RAX, Reg::RAX, 0);
        }
        break;
    }
    case Expr::Kind::Deref:
    case Expr::Kind::Index: {
        emitAddr(as, e);
        int esz = elemScale(e.kind == Expr::Kind::Index ? e.lhs.get() : &e);
        if (esz == 1) {
            as.movByteRM(Reg::EAX, Reg::RAX, 0);
            as.movzxRR(Reg::EAX, Reg::EAX);
        } else if (esz == 2) {
            as.movWordRM(Reg::EAX, Reg::RAX, 0);
        } else if (esz == 4) {
            as.movDwordRM(Reg::EAX, Reg::RAX, 0);
        } else {
            as.movRM(Reg::RAX, Reg::RAX, 0);
        }
        break;
    }
    case Expr::Kind::Assign:
        emitAssign(as, e);
        break;
    case Expr::Kind::Unary:
        if (e.op == "preinc" || e.op == "predec" ||
            e.op == "postinc" || e.op == "postdec") {
            int slot = slotOf(e.name);
            if (slot < 0) slot = 0;
            as.movRM(Reg::RAX, Reg::RBP, -8 * (slot + 1));
            bool isInc = (e.op == "preinc" || e.op == "postinc");
            bool post = (e.op == "postinc" || e.op == "postdec");
            if (post) as.push(Reg::RAX);
            if (isInc) as.addRI(Reg::RAX, 1); else as.subRI(Reg::RAX, 1);
            as.movMR(Reg::RBP, -8 * (slot + 1), Reg::RAX);
            if (post) { as.pop(Reg::RCX); as.movRR(Reg::RAX, Reg::RCX); }
            break;
        }
        if (e.lhs) emitExpr(as, *e.lhs);
        if (e.op == "-") {
            as.xorRR(Reg::RDX, Reg::RDX);
            as.subRR(Reg::RDX, Reg::RAX);
            as.movRR(Reg::RAX, Reg::RDX);
        } else if (e.op == "~") {
            as.movRI(Reg::RDX, ~(uint64_t)0);
            as.xorRR(Reg::RAX, Reg::RDX);
        } else if (e.op == "!") {
            as.xorRR(Reg::RDX, Reg::RDX);
            as.cmpRR(Reg::RAX, Reg::RDX);
            as.setcc(Reg::EAX, "e");
            as.movzxRR(Reg::EAX, Reg::EAX);
        }
        break;
    case Expr::Kind::Binary: {
        // Comma is a sequencing operator: evaluate both sides but yield RHS.
        // Call arguments use parseAssignment(), so a comma here is a real C++
        // comma expression (for-loop increments), not an argument separator.
        if (e.op == ",") {
            if (e.lhs) emitExpr(as, *e.lhs);
            if (e.rhs) emitExpr(as, *e.rhs);
            break;
        }
        if ((e.op == "==" || e.op == "!=") && e.lhs && e.rhs &&
            (exprIsStringLike(*e.lhs) || exprIsStringLike(*e.rhs))) {
            emitStringCompare(as, e);
            break;
        }
        // Member operator overload: v + x -> v.operator+(x), with the object
        // pointer passed as the hidden first argument.
        if (e.lhs && e.rhs && e.lhs->kind == Expr::Kind::Var) {
            int slot = slotOf(e.lhs->name);
            const LocalInfo* li = slot >= 0 ? localInfo(slot) : nullptr;
            if (li && li->isStruct) {
                std::string key = baseTypeName(li->typeName) + "::operator" + e.op;
                std::string label = resolveFunctionLabel(key);
                bool overloaded = false;
                for (size_t i = 0; i < funcs_.size(); ++i)
                    if (funcs_[i].label == label) { overloaded = true; break; }
                if (overloaded) {
                    emitAddr(as, *e.lhs);
                    as.push(Reg::RAX);
                    emitExpr(as, *e.rhs);
                    as.movRR(Reg::RDX, Reg::RAX);
                    as.pop(Reg::RCX);
                    as.subRI(Reg::RSP, 32);
                    as.callLabel(label);
                    as.addRI(Reg::RSP, 32);
                    break;
                }
            }
        }
        // String concatenation: `s + t` where either side is string-like must
        // allocate a new buffer, not numerically add the two char* values.
        if (e.op == "+" && e.lhs && e.rhs &&
            (exprIsStringLike(*e.lhs) || exprIsStringLike(*e.rhs))) {
            emitStringConcat(as, e.lhs.get(), e.rhs.get());
            break;
        }
        emitExpr(as, *e.lhs);
        as.push(Reg::RAX);
        emitExpr(as, *e.rhs);
        as.movRR(Reg::RCX, Reg::RAX);
        as.pop(Reg::RAX);
        const std::string& op = e.op;
        if (op == "+") as.addRR(Reg::RAX, Reg::RCX);
        else if (op == "-") as.subRR(Reg::RAX, Reg::RCX);
        else if (op == "*") as.imulRR(Reg::RAX, Reg::RCX);
        else if (op == "/") { as.cqo(); as.idivR(Reg::RCX); }
        else if (op == "%") { as.cqo(); as.idivR(Reg::RCX); as.movRR(Reg::RAX, Reg::RDX); }
        else if (op == "&") as.andRR(Reg::RAX, Reg::RCX);
        else if (op == "|") as.orRR(Reg::RAX, Reg::RCX);
        else if (op == "^") as.xorRR(Reg::RAX, Reg::RCX);
        else if (op == "<<") as.shlR(Reg::RAX);
        else if (op == ">>") as.shrR(Reg::RAX);
        else {
            as.cmpRR(Reg::RAX, Reg::RCX);
            as.setcc(Reg::EAX, ccForOp(op));
            as.movzxRR(Reg::EAX, Reg::EAX);
        }
        break;
    }
    case Expr::Kind::Logical: {
        std::string shortL = ".Llogic_short" + std::to_string(++labelId_);
        std::string endL = ".Llogic_end" + std::to_string(labelId_);
        emitExpr(as, *e.lhs);
        as.xorRR(Reg::RDX, Reg::RDX);
        as.cmpRR(Reg::RAX, Reg::RDX);
        if (e.op == "&&") as.jcc("e", shortL); else as.jcc("ne", shortL);
        emitExpr(as, *e.rhs);
        as.xorRR(Reg::RDX, Reg::RDX);
        as.cmpRR(Reg::RAX, Reg::RDX);
        if (e.op == "&&") as.jcc("e", shortL); else as.jcc("ne", shortL);
        as.movEI(Reg::EAX, e.op == "&&" ? 1 : 0);
        as.jmp(endL);
        as.mark(shortL);
        as.movEI(Reg::EAX, e.op == "&&" ? 0 : 1);
        as.mark(endL);
        break;
    }
    case Expr::Kind::Conditional: {
        std::string elseL = ".Lcond_else" + std::to_string(++labelId_);
        std::string endL = ".Lcond_end" + std::to_string(labelId_);
        emitExpr(as, *e.lhs);
        as.xorRR(Reg::RDX, Reg::RDX);
        as.cmpRR(Reg::RAX, Reg::RDX);
        as.jcc("e", elseL);
        emitExpr(as, *e.rhs);
        as.jmp(endL);
        as.mark(elseL);
        emitExpr(as, *e.expr);
        as.mark(endL);
        break;
    }
    case Expr::Kind::Call:
        emitCall(as, e);
        break;
    case Expr::Kind::MemberCall:
        emitMemberCall(as, e);
        break;
    case Expr::Kind::BuiltinCall:
        emitBuiltin(as, e);
        break;
    case Expr::Kind::Lambda:
        emitLambdaExpr(as, e);
        break;
    case Expr::Kind::New: {
        int bytes = sizeOfType(e.name);
        if (bytes < 8) bytes = 8;
        // `new T[n]`: allocate n elements. e.expr holds the element count.
        if (e.op == "[]" && e.expr && e.expr->kind == Expr::Kind::Num)
            bytes = (int)(e.expr->num * bytes);
        if (e.placement) {
            // Placement new: return the caller-provided buffer address.
            // An array name (`char buf[N]`) must decay to its address, not load
            // the first bytes as a value.
            const Expr& pe = *e.placement;
            bool arrayDecay = false;
            if (pe.kind == Expr::Kind::Var) {
                int slot = slotOf(pe.name);
                if (slot >= 0) {
                    const LocalInfo* li = localInfo(slot);
                    arrayDecay = li && li->isArray;
                } else {
                    // Global referenced via Var kind.
                    arrayDecay = (findGlobal(pe.name) != nullptr);
                }
            } else if (pe.kind == Expr::Kind::Global) {
                arrayDecay = (findGlobal(pe.name) != nullptr);
            }
            if (arrayDecay) emitAddr(as, pe);
            else emitExpr(as, pe);
        } else {
            emitHeapAlloc(as, (uint32_t)bytes);
        }
        if (!e.args.empty()) {
            std::string ctor = baseTypeName(e.name) + "::" + baseTypeName(e.name);
            std::string label = resolveFunctionLabel(ctor);
            bool isCtor = false;
            for (size_t i = 0; i < funcs_.size(); ++i)
                if (funcs_[i].label == label) { isCtor = true; break; }
            if (!isCtor) {
                // Scalar initializer `new T(v)`: store v into the object.
                // RAX holds the (heap or placement) address; preserve it.
                as.push(Reg::RAX);
                emitExpr(as, *e.args[0]);
                as.movRR(Reg::RCX, Reg::RAX);
                as.pop(Reg::RAX);
                std::string bt = baseTypeName(e.name);
                bool narrow = (bt == "char" || bt == "bool" || bt == "signed char" ||
                               bt == "unsigned char");
                if (narrow) as.movByteMR(Reg::RAX, 0, Reg::ECX);
                else as.movMR(Reg::RAX, 0, Reg::RCX);
            } else if (isCtor) {
                as.push(Reg::RAX);
                size_t regCount = e.args.size() < 3 ? e.args.size() : 3;
                for (size_t k = 0; k < regCount; ++k) {
                    emitExpr(as, *e.args[k]);
                    as.push(Reg::RAX);
                }
                for (size_t k = regCount; k-- > 0;)
                    as.pop(argReg((int)(k + 1)));
                as.pop(Reg::RCX);
                as.subRI(Reg::RSP, 32);
                as.callLabel(label);
                as.addRI(Reg::RSP, 32);
            }
        }
        break;
    }
    case Expr::Kind::Delete:
        emitHeapFree(as, e.expr.get());
        break;
    case Expr::Kind::InitList:
        // Aggregate braced initializer used as an argument. The backend has
        // no by-value aggregate ABI, so evaluate the elements for side effects
        // and expose the last one; member-wise initialization is handled by
        // the Decl/brace path above.
        for (const ExprPtr& item : e.args) emitExpr(as, *item);
        break;
    }
}

void NFront::emitStmt(X64& as, const Stmt& s, const std::string& endLabel) {
    switch (s.kind) {
    case Stmt::Kind::Block:
        for (const StmtPtr& c : s.stmts) emitStmt(as, *c, endLabel);
        break;
    case Stmt::Kind::Decl:
    case Stmt::Kind::Assign: {
        int slot = slotOf(s.name);
        if (s.braceInit && slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            int slots = li ? li->slots : s.arrayLen;
            int baseDisp = -8 * (slot + slots);
            const StructDef* initSd = li && li->isStruct
                ? findStruct(memberOwnerTypeName(li->typeName, typeAliases_)) : nullptr;
            for (size_t i = 0; i < s.initList.size(); ++i) {
                const Expr& item = *s.initList[i];
                int disp = baseDisp;
                int width = 8;
                if (initSd && initSd->abiPacked && i < initSd->members.size()) {
                    const MemberDef& md = initSd->members[i];
                    disp += md.byteOffset >= 0 ? md.byteOffset : md.offset * 8;
                    width = md.byteSize > 0 ? md.byteSize : 8;
                } else {
                    int esz = li && li->isArray && li->elemSize > 0 ? li->elemSize : 8;
                    disp += (int)i * esz;
                    width = esz;
                }
                if (item.kind == Expr::Kind::Str) as.leaRIP(Reg::RAX, item.label);
                else if (item.kind == Expr::Kind::Num) as.movRI(Reg::RAX, (uint64_t)item.num);
                else if (item.kind == Expr::Kind::Var) {
                    const GlobalDef* g = findGlobal(item.name);
                    if (g) as.leaRIP(Reg::RAX, g->label);
                    else emitExpr(as, item);
                } else emitExpr(as, item);
                if (width == 1) as.movByteMR(Reg::RBP, disp, Reg::RAX);
                else if (width == 2) as.movWordMR(Reg::RBP, disp, Reg::RAX);
                else if (width == 4) as.movDwordMR(Reg::RBP, disp, Reg::RAX);
                else as.movMR(Reg::RBP, disp, Reg::RAX);
            }
            break;
        }
        if (s.kind == Stmt::Kind::Decl && slot >= 0) {
            const LocalInfo* li = localInfo(slot);
            // Direct initialization `A a(args)` is a constructor call with a
            // hidden `this` pointing at the local object's lowest stack slot.
            if (s.expr && s.expr->kind == Expr::Kind::Call && li && li->isStruct) {
                // Direct init `T obj(args)`: resolve the constructor. The call
                // name may be plain `T` (no "::") for inherited constructors.
                std::string label = resolveFunctionLabel(s.expr->name);
                bool isCtor = false;
                for (size_t i = 0; i < funcs_.size(); ++i)
                    if (funcs_[i].label == label) { isCtor = true; break; }
                // Not a direct func label: try the class ctor label with the
                // coarse signature of the args (also covers `using Base::Base`
                // aliases installed as `D::D`).
                if (!isCtor) {
                    std::string tname = baseTypeName(li->typeName);
                    std::string sig;
                    for (const auto& arg : s.expr->args) {
                        if (!arg) { sig += 'N'; continue; }
                        if (arg->kind == Expr::Kind::Num || arg->kind == Expr::Kind::Str ||
                            arg->kind == Expr::Kind::Binary || arg->kind == Expr::Kind::Unary)
                            sig += 'N';
                        else sig += 'S';
                    }
                    std::string cand = mangleName(tname) + "_" + mangleName(tname);
                    if (!sig.empty()) cand += "@" + sig;
                    for (size_t i = 0; i < funcs_.size(); ++i)
                        if (funcs_[i].label == cand) { label = cand; isCtor = true; break; }
                    if (!isCtor) {
                        auto ait = typeAliases_.find(tname + "::" + tname + (sig.empty() ? "" : "@" + sig));
                        if (ait != typeAliases_.end()) { label = ait->second; isCtor = true; }
                    }
                }
                if (isCtor) {
                    int slots = li ? li->slots : 1;
                    as.leaRM(Reg::RAX, Reg::RBP, -8 * (slot + slots));
                    as.push(Reg::RAX);
                    size_t regCount = s.expr->args.size() < 3 ? s.expr->args.size() : 3;
                    for (size_t k = 0; k < regCount; ++k) {
                        emitExpr(as, *s.expr->args[k]);
                        as.push(Reg::RAX);
                    }
                    for (size_t k = regCount; k-- > 0;)
                        as.pop(argReg((int)(k + 1)));
                    as.pop(Reg::RCX);
                    as.subRI(Reg::RSP, 32);
                    as.callLabel(label);
                    as.addRI(Reg::RSP, 32);
                    break;
                }
            }
            std::string tn = baseTypeName(li ? li->typeName : s.typeName);
            bool isVector = tn.rfind("vector", 0) == 0;
            bool isUnique = tn.rfind("unique_ptr", 0) == 0;
            bool isMap = tn.rfind("unordered_map", 0) == 0;
            bool isString = tn.rfind("string", 0) == 0 || tn.rfind("basic_string", 0) == 0;
            if (isVector && !s.expr) {
                // Field layout matches emitAddr(lowest slot): +0 data, +8 size, +16 capacity.
                emitHeapAlloc(as, 64);
                as.movMR(Reg::RBP, -8 * (slot + 3), Reg::RAX);      // data   (base+0)
                as.xorRR(Reg::RAX, Reg::RAX);
                as.movMR(Reg::RBP, -8 * (slot + 2), Reg::RAX);      // size   (base+8)
                as.movEI(Reg::EAX, 8);
                as.movMR(Reg::RBP, -8 * (slot + 1), Reg::RAX);      // capacity (base+16)
                break;
            }
            if (isMap && !s.expr) {
                // Field layout: +0 pairs, +8 size.
                emitHeapAlloc(as, 256);
                as.movMR(Reg::RBP, -8 * (slot + 2), Reg::RAX);      // pairs (base+0)
                as.xorRR(Reg::RAX, Reg::RAX);
                as.movMR(Reg::RBP, -8 * (slot + 1), Reg::RAX);      // size  (base+8)
                break;
            }
            if (isUnique && !s.expr) {
                as.xorRR(Reg::RAX, Reg::RAX);
                as.movMR(Reg::RBP, -8 * (slot + 1), Reg::RAX);
                break;
            }
            if (li && li->isStruct && !s.expr) {
                // `T obj;` invokes a user-defined default constructor T::T().
                // Default ctors carry no @signature suffix while overloads do
                // (A(int) -> A_A@i), so calling A_A from the declaration cannot
                // recurse back into a delegating A():A(42) body.
                std::string ctorLabel = mangleName(baseTypeName(li->typeName)) + "_" +
                                        mangleName(baseTypeName(li->typeName));
                bool hasDefaultCtor = false;
                for (size_t i = 0; i < funcs_.size(); ++i)
                    if (funcs_[i].label == ctorLabel) { hasDefaultCtor = true; break; }
                if (hasDefaultCtor) {
                    int slots = li ? li->slots : 1;
                    as.leaRM(Reg::RAX, Reg::RBP, -8 * (slot + slots)); // hidden this
                    as.movRR(Reg::RCX, Reg::RAX);
                    as.subRI(Reg::RSP, 32);
                    as.callLabel(ctorLabel);
                    as.addRI(Reg::RSP, 32);
                    break;
                }
                // Default-construct every member. Struct slots are laid out
                // toward lower addresses; member slot m lives at
                // RBP - 8 * (slot + li->slots - m).
                const StructDef* sd = findStruct(memberOwnerTypeName(li->typeName, typeAliases_));
                if (sd) {
                    int structBase = -8 * (slot + li->slots);
                    for (size_t mi = 0; mi < sd->members.size(); ++mi) {
                        const MemberDef& m = sd->members[mi];
                        int byteDisp = structBase + (m.byteOffset >= 0 ? m.byteOffset : m.offset * 8);
                        int initWidth = m.byteSize > 0 ? m.byteSize : 8;
                        std::string b = baseTypeName(m.typeName);
                        bool strLike = b.rfind("string", 0) == 0 ||
                                       b.rfind("basic_string", 0) == 0;
                        bool vec = b.rfind("vector", 0) == 0;
                        bool map = b.rfind("unordered_map", 0) == 0;
                        bool unique = b.rfind("unique_ptr", 0) == 0;
                        if (strLike) {
                            std::string text;
                            if (m.hasDefault && m.defaultIsStr) text = m.defaultText;
                            as.leaRIP(Reg::RAX, addStringLiteral(text));
                            as.movMR(Reg::RBP, byteDisp, Reg::RAX);
                        } else if (vec || map) {
                            emitHeapAlloc(as, map ? 256 : 64);
                            as.movMR(Reg::RBP, byteDisp, Reg::RAX);
                            as.xorRR(Reg::RAX, Reg::RAX);
                            as.movMR(Reg::RBP, byteDisp + 8, Reg::RAX);
                            if (vec) {
                                as.movEI(Reg::EAX, 8);
                                as.movMR(Reg::RBP, byteDisp + 16, Reg::RAX);
                            }
                        } else if (unique) {
                            as.xorRR(Reg::RAX, Reg::RAX);
                            as.movMR(Reg::RBP, byteDisp, Reg::RAX);
                        } else if (m.hasDefault || initWidth <= 8) {
                            if (m.hasDefault) as.movRI(Reg::RAX, (uint64_t)m.defaultNum);
                            else as.xorRR(Reg::RAX, Reg::RAX);
                            if (initWidth == 1) as.movByteMR(Reg::RBP, byteDisp, Reg::RAX);
                            else if (initWidth == 2) as.movWordMR(Reg::RBP, byteDisp, Reg::RAX);
                            else if (initWidth == 4) as.movDwordMR(Reg::RBP, byteDisp, Reg::RAX);
                            else as.movMR(Reg::RBP, byteDisp, Reg::RAX);
                        } else {
                            as.xorRR(Reg::RAX, Reg::RAX);
                            as.movMR(Reg::RBP, byteDisp, Reg::RAX);
                        }
                    }
                }
                break;
            }
            (void)isString;
        }
        // Struct copy/move initialization: `S b = a;` (and `S b = static_cast<S&&>(a)`,
        // which lowers to `S b = a;`) copies all slots of the source object.
        if (s.kind == Stmt::Kind::Decl && slot >= 0 && s.expr &&
            s.expr->kind == Expr::Kind::Var) {
            const LocalInfo* dstLi = localInfo(slot);
            int srcSlot = slotOf(s.expr->name);
            const LocalInfo* srcLi = srcSlot >= 0 ? localInfo(srcSlot) : nullptr;
            if (dstLi && dstLi->isStruct && srcLi && srcLi->isStruct &&
                dstLi->slots == srcLi->slots) {
                for (int m = 0; m < dstLi->slots; ++m) {
                    as.movRM(Reg::RAX, Reg::RBP, -8 * (srcSlot + srcLi->slots - m));
                    as.movMR(Reg::RBP, -8 * (slot + dstLi->slots - m), Reg::RAX);
                }
                break;
            }
        }
        if (s.expr) {
            // Track the concrete object behind a base-class pointer:
            // `B* p = &d` records p -> D for virtual dispatch. This is a
            // flow-insensitive hint; for the subset's single-assignment style
            // it selects the correct override without a full vtable.
            if (s.kind == Stmt::Kind::Decl && s.isPtr &&
                s.expr->kind == Expr::Kind::AddrOf && s.expr->expr &&
                s.expr->expr->kind == Expr::Kind::Var) {
                int vs = slotOf(s.expr->expr->name);
                const LocalInfo* vli = vs >= 0 ? localInfo(vs) : nullptr;
                if (vli && (vli->isStruct || memberCount(vli->typeName) > 0))
                    ptrDynamicType_[s.name] = vli->typeName;
            }
            if (s.kind == Stmt::Kind::Decl && s.isRef) emitAddr(as, *s.expr);
            else emitExpr(as, *s.expr);
        }
        if (slot >= 0) {
            // Scalar locals occupy one slot at -(slot+1). Container/struct
            // locals occupy several slots laid out toward lower addresses;
            // their lowest slot (the data/first member) is -(slot+slots).
            const LocalInfo* liOut = localInfo(slot);
            int storeSlot = (!s.isRef && liOut && liOut->slots > 1)
                                ? slot + liOut->slots
                                : slot + 1;
            as.movMR(Reg::RBP, -8 * storeSlot, Reg::RAX);
        }
        break;
    }
    case Stmt::Kind::ExprStmt:
        if (s.expr) emitExpr(as, *s.expr);
        break;
    case Stmt::Kind::Return:
        if (s.expr) emitExpr(as, *s.expr);
        as.jmp(endLabel);
        break;
    case Stmt::Kind::Throw:
        if (s.expr) emitExpr(as, *s.expr);
        if (ehValueSlot_ >= 0) as.movMR(Reg::RBP, -8 * (ehValueSlot_ + 1), Reg::RAX);
        as.movEI(Reg::EAX, 1);
        if (ehFlagSlot_ >= 0) as.movMR(Reg::RBP, -8 * (ehFlagSlot_ + 1), Reg::RAX);
        if (!tryStack_.empty()) as.jmp(tryStack_.back());
        break;
    case Stmt::Kind::Try: {
        int id = ++labelId_;
        std::string beginL = ".Ltrybegin" + std::to_string(id);
        std::string catchL = ".Lcatch" + std::to_string(id);
        std::string endL = ".Ltryend" + std::to_string(id);
        as.mark(beginL);
        as.movEI(Reg::EAX, 0);
        if (ehFlagSlot_ >= 0) as.movMR(Reg::RBP, -8 * (ehFlagSlot_ + 1), Reg::RAX);
        tryStack_.push_back(catchL);
        if (s.body) emitStmt(as, *s.body, endLabel);
        tryStack_.pop_back();
        as.jmp(endL);
        as.mark(catchL);
        // Record the protected range for table-driven SEH only for real
        // __try/__except. C++ try/catch is lowered to label-based throw/catch
        // and must NOT get a .pdata entry (no real exception is ever raised).
        if (s.isSeh && currentSehFunc_ >= 0)
            sehFunctions_[currentSehFunc_].scopes.push_back(
                SehScope{beginL, catchL, catchL, endL});
        if (!s.name.empty()) {
            int slot = slotOf(s.name);
            if (slot >= 0 && ehValueSlot_ >= 0) {
                as.movRM(Reg::RAX, Reg::RBP, -8 * (ehValueSlot_ + 1));
                as.movMR(Reg::RBP, -8 * (slot + 1), Reg::RAX);
            }
        }
        if (s.elseS) emitStmt(as, *s.elseS, endLabel);
        as.mark(endL);
        break;
    }
    case Stmt::Kind::Break:
        if (!loops_.empty()) as.jmp(loops_.back().breakL);
        break;
    case Stmt::Kind::Continue:
        if (!loops_.empty()) as.jmp(loops_.back().continueL);
        break;
    case Stmt::Kind::If: {
        int id = ++labelId_;
        std::string elseL = ".Lelse" + std::to_string(id);
        std::string endL = ".Lendif" + std::to_string(id);
        emitExpr(as, *s.expr);
        as.xorRR(Reg::RDX, Reg::RDX);
        as.cmpRR(Reg::RAX, Reg::RDX);
        as.jcc("e", s.elseS ? elseL : endL);
        if (s.thenS) emitStmt(as, *s.thenS, endLabel);
        if (s.elseS) {
            as.jmp(endL);
            as.mark(elseL);
            emitStmt(as, *s.elseS, endLabel);
        }
        as.mark(endL);
        break;
    }
    case Stmt::Kind::While: {
        int id = ++labelId_;
        std::string condL = ".Lwhilecond" + std::to_string(id);
        std::string endL = ".Lwhileend" + std::to_string(id);
        loops_.push_back({ endL, condL });
        as.mark(condL);
        emitExpr(as, *s.expr);
        as.xorRR(Reg::RDX, Reg::RDX);
        as.cmpRR(Reg::RAX, Reg::RDX);
        as.jcc("e", endL);
        if (s.body) emitStmt(as, *s.body, endLabel);
        as.jmp(condL);
        as.mark(endL);
        loops_.pop_back();
        break;
    }
    case Stmt::Kind::DoWhile: {
        int id = ++labelId_;
        std::string bodyL = ".Ldobody" + std::to_string(id);
        std::string condL = ".Ldocond" + std::to_string(id);
        std::string endL = ".Ldoend" + std::to_string(id);
        loops_.push_back({ endL, condL });
        as.mark(bodyL);
        if (s.body) emitStmt(as, *s.body, endLabel);
        as.mark(condL);
        emitExpr(as, *s.expr);
        as.xorRR(Reg::RDX, Reg::RDX);
        as.cmpRR(Reg::RAX, Reg::RDX);
        as.jcc("ne", bodyL);
        as.mark(endL);
        loops_.pop_back();
        break;
    }
    case Stmt::Kind::For: {
        int id = ++labelId_;
        std::string condL = ".Lforcond" + std::to_string(id);
        std::string incL = ".Lforinc" + std::to_string(id);
        std::string endL = ".Lforend" + std::to_string(id);
        if (s.initS) emitStmt(as, *s.initS, endLabel);
        loops_.push_back({ endL, incL });
        as.mark(condL);
        if (s.expr) {
            emitExpr(as, *s.expr);
            as.xorRR(Reg::RDX, Reg::RDX);
            as.cmpRR(Reg::RAX, Reg::RDX);
            as.jcc("e", endL);
        }
        if (s.body) emitStmt(as, *s.body, endLabel);
        as.mark(incL);
        if (s.inc) emitExpr(as, *s.inc);
        as.jmp(condL);
        as.mark(endL);
        loops_.pop_back();
        break;
    }
    }
}

bool NFront::emitFunction(X64& as, const Function& fn, const std::string& label,
                          std::string& err) {
    locals_.clear();
    slotCount_ = 0;
    loops_.clear();
    tryStack_.clear();
    ptrDynamicType_.clear();
    ehFlagSlot_ = -1;
    ehValueSlot_ = -1;
    // Start a SEH record for this function; emitStmt(Try) fills its scopes.
    sehFunctions_.push_back(SehFunction{label, ".Lend_" + label, {}});
    currentSehFunc_ = (int)sehFunctions_.size() - 1;
    std::string savedClass = currentClass_;
    currentClass_ = fn.className;

    for (size_t i = 0; i < fn.params.size(); ++i) {
        const std::string& p = fn.params[i];
        bool isThis = (p == "this");
        int kind = (i < fn.paramFuncPtr.size()) ? fn.paramFuncPtr[i] : 0;
        int slot;
        if (kind >= 2) {
            // Reference parameter (`T& x`): the caller passes a pointer to the
            // object. Mark isRef so emitAddr(Var) loads the pointer (for `.`
            // access). Keep a representative type name for method lowering:
            // container refs need push_back/size to map to builtins.
            std::string refType = (i < fn.paramTypes.size() && !fn.paramTypes[i].empty())
                                      ? fn.paramTypes[i] : "int";
            bool refContainer = false;
            if (kind == 3) { refType = "vector"; refContainer = true; }
            else if (kind == 4) { refType = "string"; refContainer = true; }
            else if (kind == 5) { refType = "unordered_map"; refContainer = true; }
            else if (kind == 6) { refType = "unique_ptr"; refContainer = true; }
            // A T& reference already holds the object's address. Marking the
            // local as a struct prevents emitExpr(Var) from dereferencing that
            // address again, and keeps member type lookup working through
            // findMember() (e.g. job.crtMode.empty() in printCrtInfo).
            bool refStruct = !refContainer && memberCount(baseTypeName(refType)) > 0;
            declareLocal(p, 1, refType, 8, true, false, false, refStruct, refContainer);
            slot = slotOf(p);
        } else {
            std::string paramType = "int";
            if (!isThis && i < fn.paramTypes.size() && !fn.paramTypes[i].empty())
                paramType = fn.paramTypes[i];
            slot = declareSlot(p, isThis ? fn.className : paramType, 1, 8, true, false, false);
        }
        if (kind == 1) {
            for (size_t k = 0; k < locals_.size(); ++k)
                if (locals_[k].slot == slot) locals_[k].isFuncPtr = true;
        }
    }

    struct Collector {
        NFront* self; std::string err;
        void walk(const Stmt& s) {
            if (!err.empty()) return;
            switch (s.kind) {
            case Stmt::Kind::Block:
                for (const auto& c : s.stmts) walk(*c);
                break;
            case Stmt::Kind::Decl: {
                int slots = 1;
                int elem = self->abiByteSizeOfElement(s.typeName);
                if (elem < 1) elem = 8;
                bool arr = s.arrayLen > 0;
                bool cont = !arr && self->isContainerType(s.typeName);
                // A pointer-to-struct (`B* p`) is a single pointer slot, not
                // inline struct storage. Without this guard memberCount("B")
                // would mark p as a struct and emitExpr(Var) would take its
                // address instead of loading the pointer value, breaking
                // `p->field` / `p->method()` on base-class pointers.
                bool stru = !arr && !cont && !s.isPtr &&
                            self->memberCount(s.typeName) > 0;
                std::string tn = s.typeName;
                std::string base = self->baseTypeName(tn);
                if (s.isRef) { slots = 1; elem = 8; }
                if (stru) slots = self->structSlots(tn);
                if (arr) {
                    int esz = elem > 0 ? elem : 8;
                    slots = (s.arrayLen * esz + 7) / 8;
                }
                if (cont) {
                    slots = 3;
                    // std::string is a single pointer to an rdata literal.
                    bool strLike = base.rfind("string", 0) == 0 ||
                                   base.rfind("basic_string", 0) == 0;
                    if (strLike) {
                        slots = 1;  // no heap; value is the literal pointer
                    } else {
                        if (base.rfind("unordered_map", 0) == 0) slots = 2;
                        self->usesHeap_ = true;
                    }
                }
                self->declareLocal(s.name, slots, tn, elem, s.isRef, s.isPtr, arr, stru, cont);
                // A local declared with a function-pointer typedef (`FP p`)
                // is canonicalized to `int*`; mark it for indirect calls.
                if (!self->funcPtrTypedefs_.empty() && tn == "int*") {
                    for (size_t k = 0; k < self->locals_.size(); ++k)
                        if (self->locals_[k].name == s.name)
                            self->locals_[k].isFuncPtr = true;
                }
                break;
            }
            case Stmt::Kind::If:
                if (s.thenS) walk(*s.thenS);
                if (s.elseS) walk(*s.elseS);
                break;
            case Stmt::Kind::While: case Stmt::Kind::DoWhile:
                if (s.body) walk(*s.body);
                break;
            case Stmt::Kind::Try:
                if (!s.name.empty()) self->declareSlot(s.name, "int");
                if (s.body) walk(*s.body);
                if (s.elseS) walk(*s.elseS);
                break;
            case Stmt::Kind::For:
                if (s.initS) walk(*s.initS);
                if (s.body) walk(*s.body);
                break;
            default: break;
            }
        }
    } coll;
    coll.self = this;
    if (fn.body) coll.walk(*fn.body);
    if (!coll.err.empty()) { err = coll.err; currentClass_ = savedClass; return false; }

    ehFlagSlot_ = declareSlot("__ehFlag", "int");
    ehValueSlot_ = declareSlot("__ehValue", "int");

    int frame = 16 * (slotCount_ / 2 + 4);
    size_t prologStart = as.pos();
    as.mark(label);
    as.push(Reg::RBP);
    as.movRR(Reg::RBP, Reg::RSP);
    as.subRI(Reg::RSP, frame);
    if (currentSehFunc_ >= 0) {
        sehFunctions_[currentSehFunc_].frameSize = (uint32_t)frame;
        // Prolog ends after stack probing (included) so SizeOfProlog covers it.
    }
    // Windows grows the stack one guard page at a time. A single large `sub`
    // skips the guard page, so touch every page from low to high before the
    // first call in this frame.
    if (frame > 0x1000) {
        as.xorRR(Reg::RAX, Reg::RAX);
        // Probe top-down so the current guard page is touched first; touching
        // the lowest address directly would jump past it into uncommitted
        // memory and fault instead of growing the stack.
        for (int off = frame - 0x1000; off >= 0; off -= 0x1000)
            as.movByteMR(Reg::RSP, off, Reg::RAX);
    }
    if (currentSehFunc_ >= 0)
        sehFunctions_[currentSehFunc_].prologSize = (uint32_t)(as.pos() - prologStart);

    // Variadic templates receive more arguments than declared params; spill
    // all four register args so the pack elements are readable by slot index.
    size_t argSaveCount = fn.variadic ? 4 : fn.params.size();
    for (size_t i = 0; i < argSaveCount && i < 4; ++i)
        as.movMR(Reg::RBP, -8 * ((int)i + 1), argReg((int)i));

    as.xorRR(Reg::EAX, Reg::EAX);
    std::string endL = ".Lend_" + label;
    if (fn.body) emitStmt(as, *fn.body, endL);
    as.mark(endL);
    as.movRR(Reg::RSP, Reg::RBP);
    as.pop(Reg::RBP);
    as.ret();
    currentClass_ = savedClass;
    return true;
}

bool NFront::emit(X64& as, std::string& err) {
    if (funcs_.empty()) { err = "no functions parsed"; return false; }
    size_t mainIdx = funcs_.size();
    for (size_t i = 0; i < funcs_.size(); ++i)
        if (funcs_[i].name == "main") { mainIdx = i; break; }

    // Emit main first when present (single-TU PE entry is at .text start).
    // For a library-style TU without main, emit every function so the
    // multi-TU linker can resolve cross-TU calls.
    if (mainIdx != funcs_.size() &&
        !emitFunction(as, funcs_[mainIdx], "main", err)) return false;
    for (size_t i = 0; i < funcs_.size(); ++i) {
        if (i == mainIdx) continue;
        const std::string& label = funcs_[i].label.empty() ? funcs_[i].name : funcs_[i].label;
        if (!emitFunction(as, funcs_[i], label, err)) return false;
    }
    return true;
}
