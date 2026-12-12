// formatter.cpp - Microsoft style (4-space indent, Allman braces) reformatter.
//
// Token-stream architecture (like clang-format, NOT an AST pretty-printer).
// The layout engine is a set of "decisions with costs": for each layout
// question we enumerate candidate decisions, score them with penalties, and
// pick the cheapest feasible one. See LayoutDecision / chooseLayout below.
// Comments and blank lines are carried as first-class tokens so they survive
// in their original positions.
#include "formatter.h"
#include "tokenizer.h"
#include "robust.h"
#include <algorithm>
#include <cctype>
#include <set>
#include <vector>

namespace {

// ---- Decision + cost engine (clang-format style) -------------------------
// A layout question offers candidate decisions; each carries a penalty.
// Lower penalty wins. Hard-infeasible decisions get a very high penalty.
enum class DecisionKind {
    BlankLines,        // how many blank lines to emit before the next line
    TemplateHead,      // break after `template <...>` header?
    IncludeGroup,      // blank line after a run of #include directives?
    DefineSpacing      // normalize whitespace inside #define?
};

struct LayoutDecision {
    DecisionKind kind;
    int value;    // meaning depends on kind (blank count, break yes/no, ...)
    int penalty;  // lower is better
};

// Pick the minimum-penalty decision. Ties resolve to the first candidate,
// giving deterministic output.
static LayoutDecision chooseLayout(const std::vector<LayoutDecision>& candidates) {
    LayoutDecision best = candidates.front();
    for (const auto& c : candidates) {
        if (c.penalty < best.penalty) best = c;
    }
    return best;
}

// Penalties used by the engine. Kept explicit so the weighting is tunable.
namespace Penalty {
    constexpr int PreserveSourceBlank = 0;   // keep the author's blank lines
    constexpr int AddBlank = 2;              // insert a blank line we add
    constexpr int RemoveBlank = 6;           // drop an author's blank line
    constexpr int BreakTemplateHead = 1;     // template header on its own line
    constexpr int KeepTemplateHead = 9;      // leave it glued to the declaration
    constexpr int IncludeGroupBlank = 2;     // blank after #include group
    constexpr int NoIncludeBlank = 8;        // no blank after #include group
}

enum class Sep { None, Space };

enum BlockKind { BK_None, BK_Class, BK_Namespace, BK_Switch, BK_Enum, BK_Other };

struct ParenCtx {
    bool isDecl = false;       // contents are declarations / param list
    bool forHeader = false;    // paren of a for(...) header
    std::string control;       // opening keyword: if/for/while/switch/catch/sizeof
    bool castLike = false;     // looks like a cast: (int) / (int*)
};
struct BlockCtx { BlockKind kind = BK_Other; bool openedByDo = false; };

bool isTypeKeyword(const std::string& s) {
    static const char* k[] = {
        "void", "char", "short", "int", "long", "float", "double",
        "signed", "unsigned", "bool", "auto", "char8_t", "char16_t",
        "char32_t", "wchar_t", "__int8", "__int16", "__int32", "__int64",
        nullptr
    };
    for (int i = 0; k[i]; ++i) if (s == k[i]) return true;
    return false;
}
bool isExprKeyword(const std::string& s) {
    static const char* k[] = {
        "return", "if", "while", "for", "switch", "case", "goto", "break",
        "continue", "else", "do", "try", "throw", "new", "delete", "using",
        "typedef", "namespace", "template", "operator", "sizeof", "default",
        "true", "false", "nullptr",
        nullptr
    };
    for (int i = 0; k[i]; ++i) if (s == k[i]) return true;
    return false;
}
bool isFunctionLikeKeyword(const std::string& s) {
    return s == "sizeof" || s == "alignof" || s == "noexcept" || s == "decltype" ||
           s == "typeid" || s == "static_cast" || s == "dynamic_cast" ||
           s == "const_cast" || s == "reinterpret_cast" ||
           s == "__declspec" || s == "alignas" || s == "co_await" || s == "throw";
}
bool isBinaryOp(const std::string& s) {
    static const char* k[] = {
        "+", "-", "*", "/", "%", "<<", ">>", "<", ">", "<=", ">=", "==", "!=",
        "&", "|", "^", "&&", "||", "=", "+=", "-=", "*=", "/=", "%=", "&=",
        "|=", "^=", "<<=", ">>=", "?",
        nullptr
    };
    for (int i = 0; k[i]; ++i) if (s == k[i]) return true;
    return false;
}
bool isCommentKind(TokKind k) { return k == TokKind::LineComment || k == TokKind::BlockComment; }

class Fmt {
public:
    Fmt(std::vector<Token> t, const FormatStyle& s, std::string lineEnd)
        : toks_(std::move(t)), st_(s), nl_(lineEnd) {}

    std::string run(std::string& error);

private:
    // Operation budget: adversarial token streams (e.g. a million '<') can
    // otherwise make the lookahead scans quadratic. Every scan tick spends
    // one unit; exhausting the budget aborts with a diagnostic.
    uint64_t opsLeft_ = 0;
    bool aborted_ = false;
    bool spend() {
        if (opsLeft_ == 0) { aborted_ = true; return false; }
        --opsLeft_;
        return true;
    }
    bool wasPrefixToken() {
        if (!hasPrevTok_) return true;
        const Token& pv = prevTok_;
        if (pv.kind == TokKind::Identifier)
            return isExprKeyword(pv.text) || isFunctionLikeKeyword(pv.text) ||
                   isTypeKeyword(pv.text);
        if (pv.kind == TokKind::Punct)
            return isBinaryOp(pv.text) || pv.text == "(" || pv.text == "[" ||
                   pv.text == "," || pv.text == ":" || pv.text == ";" ||
                   pv.text == "{" || pv.text == "}" || pv.text == "?";
        return false;
    }
    bool binaryContext() {
        if (!hasPrevTok_) return false;
        const Token& pv = prevTok_;
        if (pv.kind == TokKind::Identifier && !Tokenizer::isKeyword(pv.text))
            return true;
        return pv.kind == TokKind::Number || pv.kind == TokKind::String ||
               pv.kind == TokKind::Char || isP(pv, ")") || isP(pv, "]");
    }
    std::vector<Token> toks_;
    FormatStyle st_;
    std::string nl_;   // "\n" or "\r\n"

    std::string out_;
    size_t i_ = 0;
    int indent_ = 0;
    bool outEmpty_ = true;
    bool lineEmpty_ = true;
    bool needNewline_ = false;
    bool suppressBlank_ = false;

    // last emitted token state
    bool hasLast_ = false;
    Token last_{};
    Token prevTok_{};           // token before last_ (for postEmitFlags)
    bool hasPrevTok_ = false;
    bool afterUnary_ = false;      // last token was prefix unary op: -x !x &x *x
    bool afterPointer_ = false;    // last token was declaration pointer star
    bool starAfterOpen_ = false;   // that star directly followed ( or ,  e.g. (*pf)
    bool castNextNone_ = false;    // last ')' closed a cast-like paren
    bool tmplJustClosed_ = false;  // last token closed a template angle
    bool justOpenedAngle_ = false;
    bool tmplHead_ = false;        // current angle group follows 'template'
    int tmplDepth_ = 0;
    std::string lastClosedControl_;

    std::set<size_t> angleOpen_, angleClose_;
    std::set<size_t> templateHeadClosers_;  // closers of `template <...>` headers
    bool breakAfterTemplateHead_ = false;   // decision pending: break after header
    std::vector<BlockCtx> blocks_;
    std::vector<ParenCtx> parens_;

    // statement tracking
    bool stmtFresh_ = true;
    bool stmtDecl_ = false, stmtSawEq_ = false, stmtSawRet_ = false,
         stmtSawNew_ = false, stmtSawParen_ = false;
    bool inLabelLine_ = false;

    // ---------- basic helpers ----------
    size_t N() const { return toks_.size() - 1; }               // EOF index
    const Token& T(size_t k) const { return toks_[k < toks_.size() ? k : toks_.size() - 1]; }
    const Token& cur() const { return toks_[i_]; }
    bool isP(const Token& t, const char* s) const {
        return t.kind == TokKind::Punct && t.text == s;
    }
    size_t skipComments(size_t k) const {
        while (k < N() && isCommentKind(T(k).kind)) ++k;
        return k;
    }
    size_t backSkipComments(size_t k) const { // k may be N()
        while (k > 0 && isCommentKind(T(k).kind)) --k;
        return k;
    }

    void flushLine(const Token* next) {
        if (outEmpty_) return; // nothing to end
        if (indent_ > (int)robust::MaxNestingDepth) indent_ = (int)robust::MaxNestingDepth;
        // Blank-line decision: preserve the author's blank lines verbatim by
        // default; only cap them if the style asks for it.
        int sourceBlanks = (next && !suppressBlank_) ? next->blankBefore : 0;
        int cap = st_.maxBlankLines > 0 ? st_.maxBlankLines : 1000000;
        std::vector<LayoutDecision> candidates;
        candidates.push_back({DecisionKind::BlankLines, 0,
                              sourceBlanks > 0 ? Penalty::RemoveBlank : 0});
        if (sourceBlanks > 0) {
            candidates.push_back({DecisionKind::BlankLines,
                                  std::min(sourceBlanks, cap),
                                  st_.preserveSourceBlankLines
                                      ? Penalty::PreserveSourceBlank
                                      : Penalty::AddBlank});
        }
        int blanks = chooseLayout(candidates).value;
        out_ += nl_;
        for (int k = 0; k < blanks; ++k) out_ += nl_;
        lineEmpty_ = true;
        needNewline_ = false;
        suppressBlank_ = false;
    }

    void printIndentAt(int levels) {
        for (int k = 0; k < levels * st_.indentWidth; ++k) out_ += ' ';
    }

    bool pointerContext() const {
        if (!parens_.empty()) return parens_.back().isDecl;
        if (tmplDepth_ > 0) return true;
        return stmtDecl_ && !stmtSawEq_ && !stmtSawRet_ && !stmtSawNew_ && parens_.empty();
    }

    bool prefixPos() const {
        if (!hasLast_) return true;
        const Token& p = last_;
        if (p.kind == TokKind::Identifier) return isExprKeyword(p.text) || isFunctionLikeKeyword(p.text);
        if (p.kind == TokKind::Punct) {
            if (isBinaryOp(p.text)) return true;
            return p.text == "(" || p.text == "[" || p.text == "," || p.text == ":" ||
                   p.text == ";" || p.text == "{" || p.text == "}" || p.text == "?";
        }
        return false;
    }

    void computeStmtInfo() {
        stmtDecl_ = false;
        int idents = 0;
        size_t j = i_;
        while (j < N() && spend()) {
            const Token& t = T(j);
            if (t.kind == TokKind::Identifier) {
                if (isTypeKeyword(t.text)) stmtDecl_ = true;
                else if (isExprKeyword(t.text) || isFunctionLikeKeyword(t.text)) {
                    stmtDecl_ = false; break;
                } else ++idents;
                ++j;
            } else if (t.kind == TokKind::Punct) {
                if (t.text == "::" || t.text == "*" || t.text == "&") { ++j; continue; }
                if (t.text == "<" && angleOpen_.count(j)) {
                    int depth = 1; ++j;
                    while (j < N() && depth > 0 && spend()) {
                        const Token& q = T(j);
                        if (q.kind == TokKind::Punct) {
                            if (q.text == "<") ++depth;
                            else if (q.text == ">") --depth;
                            else if (q.text == ">>") depth -= 2;
                        }
                        ++j;
                    }
                    continue;
                }
                break;
            } else break;
        }
        if (idents >= 2) stmtDecl_ = true;
    }

    void resetStmt() {
        stmtFresh_ = true; stmtDecl_ = false;
        stmtSawEq_ = stmtSawRet_ = stmtSawNew_ = stmtSawParen_ = false;
    }

    void markStmt(const Token& t) {
        if (stmtFresh_) { computeStmtInfo(); stmtFresh_ = false; }
        if (t.kind == TokKind::Punct && t.text == "=" && parens_.empty())
            stmtSawEq_ = true;
        if (t.kind == TokKind::Identifier && t.text == "return") stmtSawRet_ = true;
        if (t.kind == TokKind::Identifier && t.text == "new") stmtSawNew_ = true;
    }

    // ---------- separator decision ----------
    Sep decide(const Token& c) {
        if (!hasLast_) return Sep::None;

        if (afterUnary_) { afterUnary_ = false; return Sep::None; }
        if (afterPointer_) {
            afterPointer_ = false;
            if (c.kind == TokKind::Identifier)
                return starAfterOpen_ ? Sep::None : Sep::Space;
            return Sep::None;
        }
        if (castNextNone_) {
            castNextNone_ = false;
            if (c.kind == TokKind::Identifier || c.kind == TokKind::Number ||
                c.kind == TokKind::String || c.kind == TokKind::Char || isP(c, "("))
                return Sep::None;
        }

        // inside a template angle group
        if (tmplDepth_ > 0 && !angleClose_.count(i_)) {
            if (isP(last_, ",")) return Sep::Space;
            if (justOpenedAngle_) return Sep::None; // <class T>
            if (tmplHead_ && last_.kind == TokKind::Identifier &&
                Tokenizer::isKeyword(last_.text) && !isTypeKeyword(last_.text))
                return Sep::Space; // template <typename T, class U>
            return Sep::None;
        }

        if (tmplJustClosed_) {
            tmplJustClosed_ = false;
            if (isP(c, "(") || isP(c, "[") || isP(c, "::")) return Sep::None;
        }

        const Token& p = last_;

        // glued token pairs
        if (isP(c, "::") || isP(p, "::") || isP(c, ".") || isP(p, ".") ||
            isP(c, "->") || isP(p, "->") || isP(c, ".*") || isP(p, ".*") ||
            isP(c, "->*") || isP(p, "->*"))
            return Sep::None;

        if (isP(c, "(")) {
            if (isP(p, "::") || isP(p, ".") || isP(p, "->") || isP(p, ".*") ||
                isP(p, "->*") || isP(p, "[") || isP(p, "("))
                return Sep::None;
            if (p.kind == TokKind::Identifier) {
                if (p.text == "operator" || isFunctionLikeKeyword(p.text)) return Sep::None;
                if (isTypeKeyword(p.text)) return Sep::None; // new int(5)
                if (!Tokenizer::isKeyword(p.text)) return Sep::None; // f(
                return Sep::Space;                                    // if (
            }
            if (isP(p, ")") || isP(p, "]") || p.kind == TokKind::String) return Sep::None;
            return Sep::Space;
        }
        if (isP(c, "[")) {
            if (p.kind == TokKind::Identifier || isP(p, ")") || isP(p, "]") ||
                isP(p, "::") || isP(p, ".") || isP(p, "->"))
                return Sep::None;
            if (p.kind == TokKind::Identifier) return Sep::None;
            if (isTypeKeyword(p.text)) return Sep::None; // new int[10]
            return Sep::Space;
        }
        if (isP(c, ")") || isP(c, "]") || isP(c, "}") || isP(c, ",") ||
            isP(c, ";") || isP(c, "..."))
            return Sep::None;

        // after opening glue points
        if (isP(p, "(") || isP(p, "[") || isP(p, ".") || isP(p, "->") ||
            isP(p, "::") || isP(p, ".*") || isP(p, "->*") || isP(p, "{"))
            return Sep::None;

        // unary / pointer operators
        if (isP(c, "*") || isP(c, "&")) {
            if (pointerContext()) return Sep::None;
            // `delete &r` / `delete *p`: these are expression keywords, not
            // declarations, so the unary operator needs a separating space.
            if (p.kind == TokKind::Identifier &&
                (p.text == "delete" || p.text == "return" || p.text == "case"))
                return Sep::Space;
            if (isP(p, "(") || isP(p, "[") || isP(p, "?") || isP(p, ":") ||
                isP(p, ";") || isP(p, "{") || isP(p, "}"))
                return Sep::None;
            if (p.kind == TokKind::Identifier &&
                (isExprKeyword(p.text) || isFunctionLikeKeyword(p.text) ||
                 isTypeKeyword(p.text)))
                return Sep::None;
            return Sep::Space; // binary, or after , / = and other operators
        }
        if (isP(c, "!") || isP(c, "~")) {
            if (isP(p, "(") || isP(p, "[") || isP(p, ";") || isP(p, "{") || isP(p, "}"))
                return Sep::None;
            if (p.kind == TokKind::Identifier && isExprKeyword(p.text))
                return Sep::None;
            return Sep::Space; // after = , or keywords like virtual
        }
        if (isP(c, "++") || isP(c, "--")) {
            if (isP(p, ";") || isP(p, "{") || isP(p, "}")) return Sep::Space;
            return Sep::None;
        }
        if (isP(c, "-") || isP(c, "+")) {
            if (isP(p, "(") || isP(p, "[") || isP(p, "?") || isP(p, ":") ||
                isP(p, ";") || isP(p, "{") || isP(p, "}"))
                return Sep::None;
            if (p.kind == TokKind::Identifier &&
                (isExprKeyword(p.text) || isFunctionLikeKeyword(p.text) ||
                 isTypeKeyword(p.text)))
                return Sep::None;
            return Sep::Space;
        }

        if (isP(p, ")") || isP(p, "]")) {
            if (c.kind == TokKind::Punct) {
                if (isBinaryOp(c.text) || isP(c, "(") || isP(c, "[")) return Sep::Space;
                if (isP(c, ":")) return Sep::Space; // ctor init: ) : m_(0)
                return Sep::None; // ) ++ ) . ) -> ...
            }
            if (c.kind == TokKind::String || c.kind == TokKind::Char) return Sep::None;
            return Sep::Space;
        }

        if (isP(p, "?") || isP(c, "?")) return Sep::Space;
        if (isP(c, ":")) return Sep::Space; // labels handled specially in step()
        if (isP(p, ":")) return Sep::Space;
        if (isP(p, ";") || isP(p, ",")) return Sep::Space;

        if (c.kind == TokKind::Punct && isBinaryOp(c.text)) return Sep::Space;
        return Sep::Space;
    }

    // If `left` immediately followed by `right` would lex as a SINGLE token,
    // emitting them glued would change the program and break idempotency
    // (e.g. '-' + '==' becomes '-=' '='). Force a separator in that case.
    static bool wouldMerge(const Token& left, const Token& right) {
        if (left.kind != TokKind::Punct && right.kind != TokKind::Punct) return false;
        if (left.text.empty() || right.text.empty()) return false;
        std::string joined = left.text + right.text;
        std::string err;
        auto v = Tokenizer::tokenize(joined, err);
        if (!err.empty()) return true;
        // Count real tokens (ignore EOF); the join is unsafe unless it
        // produces exactly the two original tokens.
        size_t real = 0;
        for (const auto& x : v) if (x.kind != TokKind::EndOfFile) ++real;
        return real != 2 || v.empty() || v[0].text != left.text ||
               (v.size() < 2 || v[1].text != right.text);
    }

    // ---------- generic emission ----------
    void emit(const Token& t, Sep sep) {
        if (needNewline_) flushLine(&t);
        else {
            bool merge = hasLast_ && !lineEmpty_ && wouldMerge(last_, t);
            if (sep == Sep::Space || merge) out_ += ' ';
        }
        if (lineEmpty_) printIndentAt(indent_);
        out_ += t.text;
        lineEmpty_ = false;
        outEmpty_ = false;
        needNewline_ = false;
        justOpenedAngle_ = false;
        prevTok_ = hasLast_ ? last_ : Token{};
        hasPrevTok_ = hasLast_;
        hasLast_ = true;
        last_ = t;
    }

    void postEmitFlags(const Token& t, Sep sep) {
        (void)sep;
        afterUnary_ = afterPointer_ = false;
        starAfterOpen_ = false;
        tmplJustClosed_ = false;
        if (t.kind != TokKind::Punct) return;
        // prefix-pos evaluated against the token that PRECEDED t
        if (t.text == "!" || t.text == "~") { afterUnary_ = true; return; }
        if (t.text == "++" || t.text == "--") {
            afterUnary_ = wasPrefixToken(); return;
        }
        // binary context: prev token can end an operand
        if (t.text == "-" || t.text == "+") {
            afterUnary_ = !binaryContext(); return;
        }
        if (t.text == "*" || t.text == "&") {
            if (pointerContext()) {
                afterPointer_ = true;
                starAfterOpen_ = hasPrevTok_ && (isP(prevTok_, "(") || isP(prevTok_, ","));
            } else {
                afterUnary_ = !binaryContext();
            }
            return;
        }
    }

    // ---------- template angle classification ----------
    void classifyAngles() {
        for (size_t j = 0; j < N() && spend(); ++j) {
            const Token& tj = T(j);
            if (!(tj.kind == TokKind::Punct && tj.text == "<")) continue;
            size_t pk = j;
            do { if (pk == 0) break; --pk; } while (pk > 0 && isCommentKind(T(pk).kind));
            if (pk == j) continue;
            if (T(pk).kind != TokKind::Identifier) continue;
            const std::string& pv = T(pk).text;
            if (pv == "operator") continue;
            if (Tokenizer::isKeyword(pv) && pv != "template") continue;

            int depth = 1;
            size_t k = j + 1;
            bool valid = true;
            size_t closer = static_cast<size_t>(-1);
            while (k < N() && depth > 0 && spend()) {
                const Token& q = T(k);
                if (isCommentKind(q.kind)) { ++k; continue; }
                if (q.kind == TokKind::Punct) {
                    if (q.text == "<") { ++depth; ++k; continue; }
                    if (q.text == ">") { --depth; closer = k; ++k; continue; }
                    if (q.text == ">>") { depth -= 2; closer = k; ++k; continue; }
                    if (q.text == "," || q.text == "::" || q.text == "*" ||
                        q.text == "&" || q.text == "..." || q.text == "(" ||
                        q.text == ")" || q.text == "[" || q.text == "]") { ++k; continue; }
                    valid = false; break;
                }
                if (q.kind == TokKind::Identifier || q.kind == TokKind::Number) { ++k; continue; }
                valid = false; break;
            }
            if (!valid || depth != 0 || closer == static_cast<size_t>(-1)) continue;
            size_t m = skipComments(closer + 1);
            if (m >= N()) continue;
            const Token& f = T(m);
            bool ok = (f.kind == TokKind::Identifier) || isP(f, "::") ||
                      isP(f, "(") || isP(f, ">") || isP(f, ">>") ||
                      isP(f, "&") || isP(f, "*");
            if (!ok) continue;
            angleOpen_.insert(j);
            angleClose_.insert(closer);
            if (pv == "template") templateHeadClosers_.insert(closer);
        }
    }

    // ---------- braces ----------
    enum FoundKw { FK_None, FK_Class, FK_Namespace, FK_Enum };
    FoundKw findBlockKeyword() {
        size_t j = i_;
        while (j > 0 && spend()) {
            --j;
            if (isCommentKind(T(j).kind)) continue;
            const Token& t = T(j);
            if (t.kind == TokKind::Identifier) {
                if (t.text == "class" || t.text == "struct" || t.text == "union" ||
                    t.text == "interface" || t.text == "__interface") return FK_Class;
                if (t.text == "enum") return FK_Enum;
                if (t.text == "namespace") return FK_Namespace;
                if (isExprKeyword(t.text) || isFunctionLikeKeyword(t.text)) return FK_None;
                continue; // plain identifier: type / name / access word
            }
            if (t.kind == TokKind::Punct) {
                if (t.text == "::" || t.text == ":" || t.text == "," ||
                    t.text == "<" || t.text == ">" || t.text == ">>") continue;
                return FK_None;
            }
            return FK_None; // string / number / anything else
        }
        return FK_None;
    }

    bool isInitListBrace() {
        if (!hasLast_) return false;
        const Token& p = last_;
        if (stmtSawRet_ || stmtSawNew_) return true;
        if (p.kind == TokKind::Punct) {
            if (p.text == "=" || p.text == "(" || p.text == "," || p.text == "[" ||
                p.text == "?" || p.text == "{" || p.text == "<") return true;
            return false; // ) ] } >  ;  -> block
        }
        if (p.kind == TokKind::Identifier) {
            if (p.text == "return" || p.text == "new") return true;
            if (p.text == "else" || p.text == "do" || p.text == "try") return false;
            if (isExprKeyword(p.text)) return false;
            if (findBlockKeyword() != FK_None) return false; // class Foo {
            // Foo x{1};  vs  int f() const { ... }
            return stmtDecl_ && !stmtSawParen_ && !stmtSawEq_ && !stmtSawRet_ &&
                   !stmtSawNew_;
        }
        if (p.kind == TokKind::Number || p.kind == TokKind::Char) return true;
        return false; // string literal: extern "C" { }
    }

    BlockKind detectBlockKind(bool& openedByDo) {
        openedByDo = false;
        if (!hasLast_) return BK_Other;
        const Token& p = last_;
        if (p.kind == TokKind::Identifier) {
            if (p.text == "do") { openedByDo = true; return BK_Other; }
            if (p.text == "namespace") return BK_Namespace;
            FoundKw fk = findBlockKeyword();
            if (fk == FK_Class) return BK_Class;
            if (fk == FK_Enum) return BK_Enum;
            if (fk == FK_Namespace) return BK_Namespace;
            return BK_Other;
        }
        if (isP(p, ")")) {
            if (lastClosedControl_ == "switch") return BK_Switch;
            return BK_Other;
        }
        if (isP(p, ">") || isP(p, ">>")) {
            FoundKw fk = findBlockKeyword();
            if (fk == FK_Class) return BK_Class;
            if (fk == FK_Enum) return BK_Enum;
            if (fk == FK_Namespace) return BK_Namespace;
            return BK_Other;
        }
        return BK_Other;
    }

    void handleOpenBrace(const Token& t) {
        bool openedByDo = false;
        BlockKind k = detectBlockKind(openedByDo);
        flushLine(&t);
        printIndentAt(indent_);
        out_ += "{";
        lineEmpty_ = false; outEmpty_ = false;
        if (indent_ < (int)robust::MaxNestingDepth) ++indent_;
        blocks_.push_back({k, openedByDo});
        hasLast_ = true; last_ = t;
        needNewline_ = true;
        suppressBlank_ = true;
        resetStmt();
        ++i_;
    }

    void handleCloseBrace(const Token& t) {
        if (blocks_.empty()) { // stray brace: verbatim
            emit(t, Sep::None);
            ++i_;
            return;
        }
        suppressBlank_ = true;
        flushLine(&t);
        if (indent_ > 0) --indent_;
        printIndentAt(indent_);
        out_ += "}";
        lineEmpty_ = false; outEmpty_ = false;
        BlockCtx bc = blocks_.back();
        blocks_.pop_back();
        hasLast_ = true; last_ = t;
        needNewline_ = true;
        resetStmt();
        size_t j = skipComments(i_ + 1);
        if (j < N() && isP(T(j), ";")) {
            out_ += ";";
            i_ = j + 1;
            return;
        }
        if (bc.openedByDo && j < N() && T(j).kind == TokKind::Identifier && T(j).text == "while")
            needNewline_ = false; // } while (x);
        ++i_;
    }

    void handleSemicolon(const Token& t) {
        Sep sep = hasLast_ ? decide(t) : Sep::None;
        emit(t, sep);
        postEmitFlags(t, sep);
        if (parens_.empty()) { needNewline_ = true; resetStmt(); }
        else if (parens_.back().forHeader) parens_.back().isDecl = false;
        ++i_;
    }

    // ---------- braced init lists ----------
    void handleInitList() {
        const Token& open = cur();
        // find matching brace
        int depth = 0;
        size_t j = i_;
        size_t close = i_;
        while (j < N() && spend()) {
            const Token& q = T(j);
            if (q.kind == TokKind::Punct) {
                if (q.text == "{") { ++depth; }
                else if (q.text == "}") { --depth; if (depth == 0) { close = j; break; } }
            }
            ++j;
        }
        bool multi = false;
        size_t len = 0;
        for (size_t k = i_ + 1; k < close; ++k) {
            const Token& q = T(k);
            if (isCommentKind(q.kind)) { multi = true; continue; }
            if (q.blankBefore > 0 || q.atLineStart) multi = true;
            len += q.text.size() + 1;
        }
        if (close == i_ + 0 && false) {}
        bool empty = (close == i_ + 1) && !isCommentKind(T(i_ + 1).kind);
        if (len > (size_t)st_.columnLimit) multi = true;

        // opening brace
        Sep sep = Sep::Space;
        if (hasLast_) {
            const Token& p = last_;
            if (p.kind == TokKind::Punct) {
                if (p.text == "(" || p.text == "," || p.text == "[" ||
                    p.text == "{" || p.text == "<")
                    sep = Sep::None;
            } else if (p.kind == TokKind::Identifier && p.text != "return") {
                sep = Sep::None; // Foo x{1, 2} glued to the declarator
            }
        } else sep = Sep::None;
        emit(open, sep);
        hasLast_ = true; last_ = open;

        if (empty) {
            const Token& cl = T(close);
            emit(cl, Sep::None);
            i_ = close + 1;
            return;
        }

        // No matching '}' was found (malformed input). The opening brace was
        // already emitted above; emitting T(close) again would duplicate it
        // on every pass and break idempotency. Just advance past it.
        if (close == i_) {
            ++i_;
            return;
        }

        if (multi) {
            if (indent_ < (int)robust::MaxNestingDepth) ++indent_;
            size_t k = i_ + 1;
            while (k < close) {
                const Token& q = T(k);
                // Source line breaks of interior tokens are what made this a
                // multi-line list. Preserve them, otherwise pass 2 sees a
                // single-line list and rewrites the layout again.
                if (q.atLineStart || q.blankBefore > 0) needNewline_ = true;
                if (isCommentKind(q.kind)) {
                    flushLine(&q);
                    printIndentAt(indent_);
                    out_ += q.text;
                    lineEmpty_ = false;
                    needNewline_ = true;
                    ++k;
                    continue;
                }
                if (isP(q, ",")) {
                    emit(q, Sep::None);
                    postEmitFlags(q, Sep::None);
                    needNewline_ = true;
                    ++k;
                    continue;
                }
                if (isP(q, "{")) { // nested list, print inline
                    size_t saveI = i_;
                    i_ = k;
                    printNestedInline();
                    k = i_ + 1;
                    i_ = saveI;
                    continue;
                }
                Sep s2 = decide(q);
                emit(q, s2);
                postEmitFlags(q, s2);
                ++k;
            }
            needNewline_ = true;
            const Token cl = T(close);
            flushLine(&cl);
            if (indent_ > 0) --indent_;
            printIndentAt(indent_);
            out_ += "}";
            lineEmpty_ = false; outEmpty_ = false;
            hasLast_ = true; last_ = cl;
            i_ = close + 1;
            return;
        }

        // single-line list
        for (size_t k = i_ + 1; k < close; ++k) {
            const Token& q = T(k);
            Sep s2 = decide(q);
            emit(q, s2);
            postEmitFlags(q, s2);
        }
        const Token cl = T(close);
        emit(cl, Sep::None);
        i_ = close + 1;
    }

    void printNestedInline() { // called with i_ at '{'; prints { ... } compactly
        int depth = 0;
        size_t j = i_;
        size_t close = i_;
        while (j < N() && spend()) {
            const Token& q = T(j);
            if (q.kind == TokKind::Punct) {
                if (q.text == "{") ++depth;
                else if (q.text == "}") { --depth; if (depth == 0) { close = j; break; } }
            }
            ++j;
        }
        emit(T(i_), Sep::None);
        hasLast_ = true; last_ = T(i_);
        for (size_t k = i_ + 1; k < close; ++k) {
            const Token& q = T(k);
            Sep s2 = decide(q);
            emit(q, s2);
            postEmitFlags(q, s2);
        }
        if (close > i_) { emit(T(close), Sep::None); postEmitFlags(T(close), Sep::None); }
        i_ = close;
    }

    // ---------- directives / comments ----------
    static std::string directiveWord(const std::string& raw) {
        if (raw.empty() || raw[0] != '#') return std::string();
        size_t k = 1;
        while (k < raw.size() && (raw[k] == ' ' || raw[k] == '\t')) ++k;
        size_t w = k;
        while (w < raw.size() &&
               (std::isalnum((unsigned char)raw[w]) || raw[w] == '_')) ++w;
        return raw.substr(k, w - k);
    }

    static std::string normalizeDirective(const std::string& raw, bool normalizeDefines) {
        if (raw.empty() || raw[0] != '#') return raw;
        std::string word = directiveWord(raw);
        size_t k = 1;
        while (k < raw.size() && (raw[k] == ' ' || raw[k] == '\t')) ++k;
        size_t w = k + word.size();
        std::string r = "#" + word;
        size_t rest = w;
        while (rest < raw.size() && (raw[rest] == ' ' || raw[rest] == '\t')) ++rest;
        if (rest < raw.size()) {
            r += ' ';
            std::string body = raw.substr(rest);
            if (normalizeDefines && word == "define") {
                // collapse runs of whitespace in the #define body to one space
                std::string nb;
                bool inWs = false;
                for (char c : body) {
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                        if (!inWs) { nb += ' '; inWs = true; }
                    } else { nb += c; inWs = false; }
                }
                while (!nb.empty() && nb.back() == ' ') nb.pop_back();
                body = nb;
            }
            r += body;
        }
        return r;
    }

    // Is there a run of #include directives immediately after index k?
    bool includeRunAfter(size_t k) const {
        size_t j = skipComments(k);
        return j < N() && T(j).kind == TokKind::Directive &&
               directiveWord(T(j).text) == "include";
    }

    void handleDirective(const Token& t) {
        flushLine(&t);
        std::string word = directiveWord(t.text);
        out_ += normalizeDirective(t.text, st_.normalizeDefines);
        lineEmpty_ = false; outEmpty_ = false;
        needNewline_ = true;
        resetStmt();
        ++i_;
        // Decision: one blank line after a run of #include directives.
        // Never reorder includes; only add a separator after the last one.
        if (st_.includeGroupBlankLine && word == "include" && !includeRunAfter(i_)) {
            std::vector<LayoutDecision> cand;
            cand.push_back({DecisionKind::IncludeGroup, 0, Penalty::NoIncludeBlank});
            cand.push_back({DecisionKind::IncludeGroup, 1, Penalty::IncludeGroupBlank});
            if (chooseLayout(cand).value == 1) out_ += nl_;
        }
    }

    void handleComment(const Token& t) {
        bool multiBlock = t.kind == TokKind::BlockComment &&
                          t.text.find('\n') != std::string::npos;
        bool sourceSameLine = (t.blankBefore == 0 && !t.atLineStart);
        if (sourceSameLine && !multiBlock && !lineEmpty_) {
            out_ += ' ';
            out_ += t.text;
            needNewline_ = true;
        } else {
            flushLine(&t);
            printIndentAt(indent_);
            out_ += t.text;
            lineEmpty_ = false; outEmpty_ = false;
            needNewline_ = true;
        }
        ++i_;
    }

    // ---------- labels ----------
    void beginLabel(const Token& t) {
        flushLine(&t);
        printIndentAt(indent_ > 0 ? indent_ - 1 : 0);
        out_ += t.text;
        lineEmpty_ = false; outEmpty_ = false;
        hasLast_ = true; last_ = t;
        inLabelLine_ = true;
        resetStmt();
        ++i_;
    }

    // ---------- one token ----------
    void step() {
        const Token& t = cur();

        if (t.kind == TokKind::Directive) { handleDirective(t); return; }
        if (isCommentKind(t.kind)) { handleComment(t); return; }

        // consume pending template-head break decision (template <...> own line)
        if (breakAfterTemplateHead_) {
            breakAfterTemplateHead_ = false;
            needNewline_ = true;
        }

        if (t.kind == TokKind::Punct) {
            if (t.text == "{") {
                if (isInitListBrace()) handleInitList();
                else handleOpenBrace(t);
                return;
            }
            if (t.text == "}") { handleCloseBrace(t); return; }
            if (t.text == ";") { handleSemicolon(t); return; }
        }

        // labels
        if (t.kind == TokKind::Identifier && stmtFresh_ && parens_.empty()) {
            if (t.text == "case" || t.text == "default") { beginLabel(t); return; }
            if (!blocks_.empty() && blocks_.back().kind == BK_Class &&
                (t.text == "public" || t.text == "private" || t.text == "protected")) {
                beginLabel(t); return;
            }
            size_t j = skipComments(i_ + 1);
            if (j < N() && isP(T(j), ":")) { beginLabel(t); return; }
        }

        // template angle openers / closers
        if (t.kind == TokKind::Punct) {
            if (angleOpen_.count(i_)) {
                Sep sep = Sep::None;
                if (hasLast_ && last_.kind == TokKind::Identifier && last_.text == "template")
                    sep = Sep::Space;
                tmplHead_ = hasLast_ && last_.kind == TokKind::Identifier &&
                            last_.text == "template";
                markStmt(t);
                emit(t, sep);
                if (tmplDepth_ < (int)robust::MaxNestingDepth) ++tmplDepth_;
                justOpenedAngle_ = true;
                ++i_;
                return;
            }
            if (angleClose_.count(i_)) {
                markStmt(t);
                emit(t, Sep::None);
                tmplDepth_ -= (t.text == ">>") ? 2 : 1;
                if (tmplDepth_ <= 0) { tmplDepth_ = 0; tmplJustClosed_ = true; }
                justOpenedAngle_ = false;
                // Decision: a `template <...>` header gets its own line.
                if (templateHeadClosers_.count(i_)) {
                    std::vector<LayoutDecision> cand;
                    cand.push_back({DecisionKind::TemplateHead, 0, Penalty::KeepTemplateHead});
                    cand.push_back({DecisionKind::TemplateHead, 1, Penalty::BreakTemplateHead});
                    if (chooseLayout(cand).value == 1) breakAfterTemplateHead_ = true;
                }
                ++i_;
                return;
            }
            if (tmplDepth_ > 0 && t.text == "<") {
                emit(t, Sep::None);
                if (tmplDepth_ < (int)robust::MaxNestingDepth) ++tmplDepth_;
                ++i_;
                return;
            }
            if (tmplDepth_ > 0 && t.text == ">") {
                emit(t, Sep::None);
                tmplDepth_--;
                if (tmplDepth_ == 0) tmplJustClosed_ = true;
                ++i_;
                return;
            }
        }

        if (t.kind == TokKind::Punct && t.text == "(") {
            markStmt(t);
            Sep sep = decide(t);
            emit(t, sep);
            postEmitFlags(t, sep);
            // classify this paren
            ParenCtx pc;
            if (hasLast_ && last_.kind == TokKind::Identifier) {
                const std::string& pv = last_.text;
                if (pv == "catch") { pc.isDecl = true; pc.control = "catch"; }
                else if (pv == "for") { pc.isDecl = true; pc.forHeader = true; pc.control = "for"; }
                else if (pv == "if" || pv == "while" || pv == "switch") { pc.control = pv; }
                else if (pv == "sizeof" || pv == "alignof" || pv == "alignas" ||
                         pv == "noexcept" || pv == "throw") { pc.isDecl = true; }
                else {
                    pc.isDecl = stmtDecl_ && !stmtSawParen_ && !stmtSawEq_ &&
                                !stmtSawRet_ && !stmtSawNew_;
                }
            } else {
                pc.isDecl = stmtDecl_ && !stmtSawParen_ && !stmtSawEq_ &&
                            !stmtSawRet_ && !stmtSawNew_;
            }
            // cast-like? contents start with a type keyword and hold only
            // identifiers / * & ::  (e.g. (int), (int*), (unsigned long))
            {
                int d = 1;
                size_t k = i_ + 1;
                bool castok = false, bad = false;
                while (k < N() && d > 0 && spend()) {
                    const Token& q = T(k);
                    if (isCommentKind(q.kind)) { ++k; continue; }
                    if (q.kind == TokKind::Punct) {
                        if (q.text == "(") { ++d; ++k; continue; }
                        if (q.text == ")") { --d; ++k; continue; }
                        if (q.text == "*" || q.text == "&" || q.text == "::") { ++k; continue; }
                        bad = true; break;
                    }
                    if (q.kind == TokKind::Identifier) {
                        if (isTypeKeyword(q.text)) castok = true;
                        ++k; continue;
                    }
                    bad = true; break;
                }
                pc.castLike = castok && !bad && d == 0;
            }
            if (parens_.size() < robust::MaxNestingDepth) parens_.push_back(pc);
            stmtSawParen_ = true;
            ++i_;
            return;
        }

        if (t.kind == TokKind::Punct && t.text == ")") {
            Sep sep = decide(t);
            emit(t, sep);
            postEmitFlags(t, sep);
            if (!parens_.empty()) {
                ParenCtx pc = parens_.back();
                parens_.pop_back();
                lastClosedControl_ = pc.control;
                castNextNone_ = pc.castLike;
            }
            ++i_;
            return;
        }

        // generic token
        markStmt(t);
        Sep sep = decide(t);
        if (isP(t, ":") && inLabelLine_) sep = Sep::None; // case 0:
        emit(t, sep);
        postEmitFlags(t, sep);
        if (isP(t, ":") && inLabelLine_) {
            needNewline_ = true;
            inLabelLine_ = false;
        }
        ++i_;
    }
};

std::string Fmt::run(std::string& error) {
    opsLeft_ = robust::opBudgetFor(N());
    classifyAngles();
    while (i_ < N() && !aborted_) { if (!spend()) break; step(); }
    if (aborted_) {
        error = "formatting complexity limit exceeded (aborted safely at token " +
                std::to_string(i_) + ")";
        return std::string();
    }
    if (!outEmpty_) {
        // ensure single trailing newline
        while (!out_.empty() && out_.back() == '\r') out_.pop_back();
        if (out_.empty() || out_.back() != '\n') out_ += nl_;
    }
    (void)error;
    return out_;
}

} // namespace

std::string Formatter::format(const std::string& src, const FormatStyle& st,
                               std::string& error) {
    error.clear();
    if (src.empty()) return std::string();

    // normalize line endings for tokenizing; remember the dominant style
    bool crlf = src.find("\r\n") != std::string::npos;
    std::string norm;
    norm.reserve(src.size());
    for (size_t i = 0; i < src.size(); ++i) {
        if (src[i] == '\r') {
            if (i + 1 < src.size() && src[i + 1] == '\n') continue; // handled by \n
            norm += '\n';
            continue;
        }
        norm += src[i];
    }

    std::string lexError;
    std::vector<Token> toks = Tokenizer::tokenize(norm, lexError);
    if (!lexError.empty()) {
        error = lexError;
        return std::string();
    }

    if (!robust::validUtf8(src) && !robust::validUtf8(norm)) {
        error = "invalid UTF-8 in source";
        return std::string();
    }

    Fmt f(std::move(toks), st, crlf ? "\r\n" : "\n");
    std::string err;
    std::string result = f.run(err);
    if (!err.empty()) error = err;
    return result;
}
