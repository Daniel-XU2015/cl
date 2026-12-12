// tokenizer.h - C/C++ lexer for the mycl -format engine
#pragma once
#include <cstddef>
#include <string>
#include <vector>

enum class TokKind {
    Identifier, Number, String, Char, Punct,
    LineComment, BlockComment, Directive, EndOfFile
};

struct Token {
    TokKind kind = TokKind::EndOfFile;
    std::string text;
    std::size_t line = 0;      // 1-based source line
    std::size_t col = 1;       // 1-based source column of the token start
    int blankBefore = 0;       // blank lines immediately before this token
    bool atLineStart = false;  // first non-ws token on its source line
};

class Tokenizer {
public:
    // Tokenizes source (LF line endings). On lexical error, returns partial
    // tokens and fills `error`.
    static std::vector<Token> tokenize(const std::string& src, std::string& error);
    static bool isKeyword(const std::string& id);
};
