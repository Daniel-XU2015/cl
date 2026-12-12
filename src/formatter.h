// formatter.h - Microsoft-style C/C++ code reformatter (mycl -format)
//
// Design: token-stream based (NOT an AST). Layout is chosen by a small
// "decisions with costs" engine in the spirit of clang-format: each layout
// question (blank lines, template heads, include groups, line breaks) is
// expressed as candidate decisions with penalties, and the cheapest one wins.
#pragma once
#include <string>

struct FormatStyle {
    int indentWidth = 4;       // spaces per indent level (MS style: 4)
    int maxBlankLines = 0;     // cap for preserved blank lines (0 = unlimited, verbatim)
    int columnLimit = 100;     // over-long braced init lists break to multiple lines
    bool preserveSourceBlankLines = true;  // keep author's blank lines verbatim (capped)
    bool includeGroupBlankLine = true;     // one blank line after a run of #include lines
    bool normalizeDefines = true;          // collapse spacing inside #define bodies
};

class Formatter {
public:
    // Returns formatted source; on hard error returns empty string + fills `error`.
    static std::string format(const std::string& src, const FormatStyle& st,
                              std::string& error);
};
