// tokenizer.cpp - C/C++ lexer implementation
#include "tokenizer.h"
#include "robust.h"
#include <cctype>
#include <cstring>
#include <cstdio>

namespace {

const char* kPuncts[] = {
    // 3-char
    "<<=", ">>=", "...", "->*",
    // 2-char
    "::", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
    "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "->", ".*",
    nullptr
};

bool isIdentStart(unsigned char c) {
    return std::isalpha(c) || c == '_' || c == '$';
}
bool isIdentCont(unsigned char c) {
    return std::isalnum(c) || c == '_' || c == '$' || c >= 0x80;
}
bool isHex(unsigned char c) {
    return std::isxdigit(c);
}
// Valid string/char literal prefixes: u U L R u8 uR UR LR u8R (8 only in u8/u8R)
bool isStringPrefix(const std::string& s) {
    return s == "u" || s == "U" || s == "L" || s == "R" ||
           s == "uR" || s == "UR" || s == "LR" || s == "u8" || s == "u8R";
}

const char* kKeywords[] = {
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor",
    "bool", "break", "case", "catch", "char", "char8_t", "char16_t",
    "char32_t", "class", "compl", "concept", "const", "consteval",
    "constexpr", "constinit", "const_cast", "continue", "co_await",
    "co_return", "co_yield", "decltype", "default", "delete", "do",
    "double", "dynamic_cast", "else", "enum", "explicit", "export",
    "extern", "false", "float", "for", "friend", "goto", "if", "inline",
    "int", "long", "mutable", "namespace", "new", "noexcept", "not",
    "not_eq", "nullptr", "operator", "or", "or_eq", "private",
    "protected", "public", "register", "reinterpret_cast", "requires",
    "return", "short", "signed", "sizeof", "static", "static_assert",
    "static_cast", "struct", "switch", "template", "this", "thread_local",
    "throw", "true", "try", "typedef", "typeid", "typename", "union",
    "unsigned", "using", "virtual", "void", "volatile", "wchar_t",
    "while", "xor", "xor_eq",
    // MSVC specific
    "__declspec", "__forceinline", "__int8", "__int16", "__int32",
    "__int64", "__interface", "__pragma", "__uuidof", "_Bool", "__alignof",
    "__asm", "__based", "__cdecl", "__clrcall", "__stdcall", "__fastcall",
    "__thiscall", "__vectorcall", "__restrict", "_declspec",
    nullptr
};

} // namespace

bool Tokenizer::isKeyword(const std::string& id) {
    for (int k = 0; kKeywords[k]; ++k) {
        if (id == kKeywords[k]) return true;
    }
    return false;
}

bool pushToken(std::vector<Token>& out, std::string& error, const Token& t) {
    if (!error.empty()) return false; // a limit was already hit; drain input safely
    if (t.text.size() > robust::MaxTokenBytes) {
        error = "token too long (" + std::to_string(t.text.size()) + " bytes, limit " +
                std::to_string(robust::MaxTokenBytes) + ")";
        return false;
    }
    if (out.size() >= robust::MaxTokenCount) {
        error = "too many tokens (limit " + std::to_string(robust::MaxTokenCount) + ")";
        return false;
    }
    out.push_back(t);
    return true;
}

std::vector<Token> Tokenizer::tokenize(const std::string& src, std::string& error) {
    std::vector<Token> out;
    error.clear();
    const size_t n = src.size();
    if (n > robust::MaxInputBytes) {
        error = "input too large (" + std::to_string(n) + " bytes, limit " +
                std::to_string(robust::MaxInputBytes) + ")";
        return out;
    }
    out.reserve(n > 1024 ? (n / 4 < 65536 ? n / 4 : 65536) : 256);
    // Every emitted token passes through here so a hostile 4 MB identifier
    // or a multi-million-token stream terminates with a diagnostic.
    size_t i = 0;
    size_t line = 1;
    size_t lineStart = 0;   // source offset of the first byte of the current line
    bool lineHasToken = false;

    while (i < n) {
        if (!error.empty()) break; // limit hit: stop consuming input immediately
        // --- whitespace / newline accounting ---
        int newlines = 0;
        while (i < n && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n')) {
            if (src[i] == '\n') { ++newlines; ++line; lineStart = i + 1; }
            ++i;
        }
        if (i >= n) break;
        bool atLineStart = !lineHasToken;
        int blankBefore = (newlines > 0) ? newlines - 1 : 0;

        Token t;
        t.line = line;
        t.col = i - lineStart + 1;
        t.atLineStart = atLineStart;
        t.blankBefore = blankBefore;

        // --- preprocessor directive (whole logical line, with \ continuations) ---
        // Scan backwards to the previous newline instead of trusting lineStart:
        // directives and multi-line comments consume newlines themselves, so the
        // cached lineStart can still point at the beginning of an earlier line.
        bool onlyWhitespaceOnLine = true;
        size_t lineBegin = i;
        while (lineBegin > 0 && src[lineBegin - 1] != '\n') --lineBegin;
        for (size_t k = lineBegin; k < i; ++k) {
            if (src[k] != ' ' && src[k] != '\t' && src[k] != '\r') {
                onlyWhitespaceOnLine = false;
                break;
            }
        }
        if (src[i] == '#' && onlyWhitespaceOnLine) {
            size_t s = i;
            while (i < n) {
                while (i < n && src[i] != '\n') ++i;
                if (i >= n) break;
                bool cont = (i > 0 && src[i - 1] == '\\');
                ++line; ++i;           // consume the newline
                lineStart = i;         // next token starts on the following line
                if (!cont) break;
            }
            t.kind = TokKind::Directive;
            {
                size_t end = i; // i is just past the last consumed newline
                if (end > s && src[end - 1] == '\n') --end;
                if (end > s && src[end - 1] == '\r') --end;
                t.text = src.substr(s, end - s);
            }
            pushToken(out, error, t);
            lineHasToken = false; // directive ends the logical line
            continue;
        }

        // --- comments ---
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '/') {
            size_t s = i;
            while (i < n && src[i] != '\n') ++i;
            t.kind = TokKind::LineComment;
            t.text = src.substr(s, i - s);
            pushToken(out, error, t);
            continue; // newline accounted next iteration
        }
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '*') {
            size_t s = i;
            i += 2;
            while (i < n && !(src[i] == '*' && i + 1 < n && src[i + 1] == '/')) {
                if (src[i] == '\n') { ++line; lineStart = i + 1; }
                ++i;
            }
            if (i < n) i += 2;
            else error = "unterminated block comment";
            t.kind = TokKind::BlockComment;
            t.text = src.substr(s, i - s);
            pushToken(out, error, t);
            lineHasToken = true;
            continue;
        }

        // --- string / char literal with optional prefix (incl. raw strings) ---
        {
            size_t save = i;
            std::string prefix;
            while (i < n && (src[i] == 'u' || src[i] == 'U' || src[i] == 'L' ||
                              src[i] == 'R' || src[i] == '8')) {
                prefix += src[i]; ++i;
            }
            if (i < n && (src[i] == '"' || src[i] == '\'') &&
                (prefix.empty() || isStringPrefix(prefix))) {
                char q = src[i];
                // raw string R"delim( ... )delim"
                if (q == '"' && prefix.size() >= 1 && prefix.back() == 'R') {
                    size_t p = i + 1;
                    std::string delim;
                    while (p < n && src[p] != '(' && src[p] != '"' &&
                           p - i - 1 < 16 && src[p] != '\n') {
                        delim += src[p]; ++p;
                    }
                    if (p < n && src[p] == '(') {
                        std::string closer = ")" + delim + "\"";
                        size_t end = src.find(closer, p + 1);
                        if (end != std::string::npos) {
                            size_t stop = end + closer.size();
                            for (size_t k = save; k < stop; ++k)
                                if (src[k] == '\n') { ++line; lineStart = k + 1; }
                            i = stop;
                            t.kind = TokKind::String;
                            t.text = src.substr(save, stop - save);
                            pushToken(out, error, t);
                            lineHasToken = true;
                            continue;
                        }
                    }
                    // fall through as ordinary string if raw syntax broken
                    i = save;
                    prefix.clear();
                    // re-scan simple prefix letters
                    while (i < n && (src[i] == 'u' || src[i] == 'U' || src[i] == 'L' ||
                                     src[i] == 'R' || src[i] == '8')) { prefix += src[i]; ++i; }
                    if (!(i < n && src[i] == '"')) { i = save; goto not_a_string; }
                }
                ++i; // opening quote
                while (i < n && src[i] != q) {
                    if (src[i] == '\\' && i + 1 < n) { i += 2; continue; }
                    if (src[i] == '\n') { error = "unterminated literal"; break; }
                    ++i;
                }
                if (i < n && src[i] == q) ++i; // closing quote
                else { error = "unterminated literal"; }
                t.kind = (q == '"') ? TokKind::String : TokKind::Char;
                t.text = src.substr(save, i - save);
                pushToken(out, error, t);
                lineHasToken = true;
                continue;
            }
            i = save;
        }
        not_a_string:;

        // --- numbers (int, float, hex, separators ', suffixes, exponents) ---
        if (std::isdigit((unsigned char)src[i]) ||
            (src[i] == '.' && i + 1 < n && std::isdigit((unsigned char)src[i + 1]))) {
            size_t s = i;
            if (src[i] == '0' && i + 1 < n && (src[i + 1] == 'x' || src[i + 1] == 'X')) {
                i += 2;
                while (i < n && (isHex((unsigned char)src[i]) || src[i] == '\'')) {
                    if (src[i] == '\'') {
                        if (i + 1 < n && isHex((unsigned char)src[i + 1])) { i += 2; continue; }
                        break;
                    }
                    ++i;
                }
            } else {
                while (i < n && (std::isalnum((unsigned char)src[i]) || src[i] == '.' || src[i] == '\'')) {
                    if (src[i] == '\'') {
                        if (i + 1 < n && std::isdigit((unsigned char)src[i + 1])) { i += 2; continue; }
                        break;
                    }
                    ++i;
                }
                // exponent sign: 1e-5 / 2E+3
                if (i < n && (src[i] == '+' || src[i] == '-') && i > s &&
                    (src[i - 1] == 'e' || src[i - 1] == 'E')) {
                    size_t j = i + 1;
                    while (j < n && std::isdigit((unsigned char)src[j])) ++j;
                    if (j > i + 1) i = j; else i = s + 1; // safety: ensure progress
                }
            }
            if (i == s) i = s + 1; // safety
            t.kind = TokKind::Number;
            t.text = src.substr(s, i - s);
            pushToken(out, error, t);
            lineHasToken = true;
            continue;
        }

        // --- identifiers ---
        if (isIdentStart((unsigned char)src[i])) {
            size_t s = i;
            while (i < n && isIdentCont((unsigned char)src[i])) ++i;
            t.kind = TokKind::Identifier;
            t.text = src.substr(s, i - s);
            pushToken(out, error, t);
            lineHasToken = true;
            continue;
        }

        // --- multi-char punctuators ---
        bool matched = false;
        for (int k = 0; kPuncts[k]; ++k) {
            size_t len = std::strlen(kPuncts[k]);
            if (src.compare(i, len, kPuncts[k]) == 0) {
                t.kind = TokKind::Punct;
                t.text = kPuncts[k];
                pushToken(out, error, t);
                i += len;
                matched = true;
                break;
            }
        }
        if (matched) { lineHasToken = true; continue; }

        // --- single-char punct ---
        t.kind = TokKind::Punct;
        t.text = std::string(1, src[i]);
        pushToken(out, error, t);
        ++i;
        lineHasToken = true;
    }

    Token eof;
    eof.kind = TokKind::EndOfFile;
    out.push_back(eof);
    return out;
}
