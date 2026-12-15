// devenv.cpp - offline Visual Studio-style desktop IDE for mycl.
// Pure Win32/C++, no Qt/WPF. Builds through toolchain/msvc-compat/cl.exe.
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0600
#define _WIN32_WINNT 0x0600
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
#include <winhttp.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

struct Project {
    std::string file;
    std::string dir;
    std::string name;
    std::string output;
    std::string kind = "exe";
    bool driver = false;
    std::vector<std::string> sources;
    std::vector<std::string> resources;
};

struct Doc {
    std::string path;
    std::string title;
    HWND edit = nullptr;
    int tab = -1;
    bool dirty = false;
    bool loading = false;
    WNDPROC oldProc = nullptr;
};

static const char* kClassName = "MyclDevenvWindow";
static const char* kAiPromptPlaceholder = "Ask the AI agent about this code...";
static const int ID_TAB = 10;
static const int ID_TREE = 11;
static const int ID_OUTPUT = 12;
static const int ID_AC_LIST = 30;
static const int ID_NEW_PROJECT = 101;
static const int ID_NEW_SOURCE = 102;
static const int ID_OPEN = 103;
static const int ID_SAVE = 104;
static const int ID_SAVE_AS = 105;
static const int ID_CLOSE = 106;
static const int ID_EXIT = 107;
static const int ID_BUILD = 110;
static const int ID_REBUILD = 111;
static const int ID_RUN = 112;
static const int ID_CHECK = 113;
static const int ID_ABOUT = 120;
static const int ID_MENU = 151;
static const int ID_WIN_MIN = 160;
static const int ID_WIN_MAX = 161;
static const int ID_WIN_CLOSE = 162;
static const int ID_POPUP_FILE = 200;
static const int ID_POPUP_EDIT = 201;
static const int ID_POPUP_BUILD = 202;
static const int ID_POPUP_AI = 203;
static const int ID_POPUP_GIT = 204;
static const int ID_POPUP_HELP = 205;
static const int ID_AI_ASK = 130;
static const int ID_AI_EXPLAIN = 131;
static const int ID_AI_INSERT = 132;
static const int ID_GIT_STATUS = 140;
static const int ID_GIT_COMMIT = 141;
static const int ID_GIT_PUSH = 142;
static const int ID_COMPLETE = 150;
static const int ID_TPL_LIST = 910;
static const int ID_TPL_NAME = 911;
static const int ID_TPL_OK = 912;
static const int ID_TPL_CANCEL = 913;
static const int ID_TPL_DESC = 914;
static const int ID_INPUT_OK = 900;
static const int ID_INPUT_CANCEL = 901;
static const int ID_AI_PROVIDER = 22;
static const int ID_AI_KEY = 23;
static const int ID_AI_MODEL = 24;
static const int ID_AI_ENDPOINT = 25;
static const int ID_AI_APPLY = 133;
static const int ID_AI_COMPLETE = 134;
static const int ID_AI_RESET = 135;
static const int ID_AI_FOCUS_KEY = 136;
static const int ID_AI_KEY_LABEL = 26;
static const int ID_AI_PROMPT = 20;
static const int ID_AI_RESPONSE = 21;
static const int ID_EDIT_BASE = 1000;

static HWND g_hwnd = nullptr;
static HWND g_tab = nullptr;
static HWND g_tree = nullptr;
static HWND g_output = nullptr;
static HWND g_status = nullptr;
static HWND g_treeLabel = nullptr;
static HWND g_outputLabel = nullptr;
static HWND g_toolbar = nullptr;
static HWND g_aiProvider = nullptr;
static HWND g_aiKeyLabel = nullptr;
static int g_aiProviderMode = 0;
static HWND g_aiKey = nullptr;
static HWND g_aiModel = nullptr;
static HWND g_aiEndpoint = nullptr;
static HWND g_aiPrompt = nullptr;
static bool g_aiPromptPlaceholder = true;
static HWND g_aiResponse = nullptr;
static HWND g_aiButtons = nullptr;
static HWND g_aiLabel = nullptr;
static HWND g_inputWindow = nullptr;
static HWND g_inputEdit = nullptr;
static bool g_inputDone = false;
static HWND g_templateWindow = nullptr;
static HWND g_templateList = nullptr;
static HWND g_templateNameEdit = nullptr;
static HWND g_templateDesc = nullptr;
static int g_templateIndex = 0;
static bool g_templateDone = false;
static std::string g_templateName;
static std::string g_inputResult;
static HMODULE g_richEd = nullptr;
static HICON g_appIcon = nullptr;
static HICON g_appIconSmall = nullptr;
typedef bool (WINAPI *AllowDarkModeForWindowFn)(HWND, bool);
typedef int (WINAPI *SetPreferredAppModeFn)(int);
typedef void (WINAPI *FlushMenuThemesFn)();
static AllowDarkModeForWindowFn g_allowDarkForWindow = nullptr;
static SetPreferredAppModeFn g_setPreferredAppMode = nullptr;
static FlushMenuThemesFn g_flushMenuThemes = nullptr;
static HMODULE g_uxtheme = nullptr;
static WNDPROC g_toolbarOldProc = nullptr;
static WNDPROC g_aiButtonsOldProc = nullptr;
static WNDPROC g_tabOldProc = nullptr;
static HWND g_acList = nullptr;
static std::vector<std::string> g_acItems;
static size_t g_acStart = 0;
static size_t g_acEnd = 0;
static int g_acDoc = -1;
static bool g_acVisible = false;

struct AiEditRecord {
    int doc;
    size_t start;
    size_t newEnd;
    std::string oldText;
};
static std::vector<AiEditRecord> g_aiEdits;
static HFONT g_font = nullptr;
static HBRUSH g_editBg = nullptr;
static HBRUSH g_panelBg = nullptr;
static HBRUSH g_accentBg = nullptr;
static HMENU g_mainMenu = nullptr;
static COLORREF g_oldScrollbarColor = 0;
static std::vector<std::string*> g_menuTexts;
static HACCEL g_accel = nullptr;
static Project g_project;
static std::vector<Doc> g_docs;
static std::vector<std::string> g_treePaths;
static int g_active = -1;
static std::string g_repo;
static std::string g_cl;
static std::string g_dumpbin;

static int findDocByHwnd(HWND hwnd);
static std::string editText(HWND edit);
static void aiComplete();
static void aiApply();
static void aiReset();
static void updateTabTitle(size_t i);
static void setStatus(const std::string& text);
static void appendOutput(const std::string& text);
static int runProcessCapture(const std::string& command, std::string& output);
static std::string copilotCommand(const std::string& prompt, bool explain);

static std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

static bool endsWith(const std::string& s, const char* suffix) {
    std::string a = lower(s), b = lower(suffix);
    return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0;
}

static std::string pathDir(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string(".") : p.substr(0, s);
}

static std::string baseName(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}

static std::string joinPath(const std::string& a, const std::string& b) {
    if (b.empty()) return a;
    if (b.size() > 1 && b[1] == ':') return b;
    if (b[0] == '\\' || b[0] == '/') return b;
    return a + "\\" + b;
}

static std::string relativePath(const std::string& dir, const std::string& path) {
    std::string d = lower(dir), p = lower(path);
    if (p.size() > d.size() && p.compare(0, d.size(), d) == 0 &&
        (p[d.size()] == '\\' || p[d.size()] == '/'))
        return path.substr(d.size() + 1);
    return path;
}

static bool readAll(const std::string& path, std::string& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return false; }
    out.assign((size_t)n, 0);
    size_t got = fread(&out[0], 1, (size_t)n, f);
    out.resize(got);
    fclose(f);
    return true;
}

static bool writeAll(const std::string& path, const std::string& data) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    return true;
}

static bool fileExists(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static void detectRoot() {
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir = pathDir(exe);
    std::vector<std::string> candidates;
    candidates.push_back(dir);
    candidates.push_back(pathDir(dir));
    candidates.push_back(pathDir(pathDir(dir)));
    for (const auto& c : candidates) {
        std::string cl = joinPath(c, "toolchain\\msvc-compat\\cl.exe");
        if (fileExists(cl)) {
            g_repo = c;
            g_cl = cl;
            g_dumpbin = joinPath(g_repo, "toolchain\\msvc-compat\\dumpbin.exe");
            return;
        }
    }
    g_repo = dir;
    g_cl = "cl.exe";
    g_dumpbin = "dumpbin.exe";
}

static bool parseProjectContent(const std::string& text, Project& p, bool resolve) {
    p.sources.clear();
    p.resources.clear();
    p.driver = false;
    p.kind = "exe";
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = trim(text.substr(pos, eol - pos));
        pos = eol + 1;
        if (line.empty() || line[0] == '#' || line[0] == '[') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = lower(trim(line.substr(0, eq)));
        std::string value = trim(line.substr(eq + 1));
        if (key == "name") p.name = value;
        else if (key == "type") {
            p.kind = lower(value);
            p.driver = p.kind == "sys" || p.kind == "driver";
        }
        else if (key == "output") p.output = resolve && !value.empty() && value[1] != ':' ? joinPath(p.dir, value) : value;
        else if (key == "source") {
            std::string src = resolve && !value.empty() && value[1] != ':' ? joinPath(p.dir, value) : value;
            if (!src.empty()) p.sources.push_back(src);
        } else if (key == "resource") {
            std::string rc = resolve && !value.empty() && value[1] != ':' ? joinPath(p.dir, value) : value;
            if (!rc.empty()) p.resources.push_back(rc);
        }
    }
    if (p.name.empty()) p.name = baseName(p.file);
    if (p.output.empty()) {
        std::string stem = p.name;
        size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        std::string ext = p.kind == "dll" ? ".dll" : (p.kind == "lib" ? ".lib" : (p.driver ? ".sys" : ".exe"));
        p.output = joinPath(p.dir, stem + ext);
    }
    return true;
}

static std::string projectContent(const Project& p) {
    std::string s = "[myclproj]\n";
    s += "name=" + p.name + "\n";
    s += "type=" + (p.kind.empty() ? std::string(p.driver ? "sys" : "exe") : p.kind) + "\n";
    s += "output=" + relativePath(p.dir, p.output) + "\n";
    for (const auto& src : p.sources)
        s += "source=" + relativePath(p.dir, src) + "\n";
    for (const auto& rc : p.resources)
        s += "resource=" + relativePath(p.dir, rc) + "\n";
    return s;
}

static std::string quoteArg(const std::string& s) {
    std::string escaped;
    for (char c : s) {
        if (c == '"') escaped += "\\\"";
        else escaped += c;
    }
    return "\"" + escaped + "\"";
}

static bool isIdentChar(char c) {
    return std::isalnum((unsigned char)c) || c == '_';
}

static bool isCppKeyword(const std::string& w) {
    static const char* words[] = {
        "auto","break","case","catch","char","class","const","constexpr","continue",
        "default","delete","do","double","else","enum","explicit","export","extern",
        "false","float","for","friend","goto","if","inline","int","long","mutable",
        "namespace","new","nullptr","operator","private","protected","public","register",
        "return","short","signed","sizeof","static","struct","switch","template","this",
        "throw","true","try","typedef","typename","union","unsigned","using","virtual",
        "void","volatile","wchar_t","while","bool","concept","requires"
    };
    for (const char* k : words) if (w == k) return true;
    return false;
}

static bool isCppType(const std::string& w) {
    static const char* words[] = {
        "string","wstring","vector","unordered_map","map","unique_ptr","shared_ptr",
        "NTSTATUS","PVOID","ULONG","UNICODE_STRING","PDRIVER_OBJECT","WDFDRIVER",
        "PWDFDEVICE_INIT","DWORD","HANDLE","BOOL","SIZE_T","GUID"
    };
    for (const char* k : words) if (w == k) return true;
    return false;
}

static void colorRange(HWND edit, long begin, long end, COLORREF color) {
    if (end < begin) return;
    SendMessageA(edit, EM_SETSEL, (WPARAM)begin, (LPARAM)end);
    CHARFORMATA cf;
    memset(&cf, 0, sizeof cf);
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = color;
    SendMessageA(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}

static void highlightCode(HWND edit) {
    if (!edit) return;
    DWORD selStart = 0, selEnd = 0;
    SendMessageA(edit, EM_GETSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
    int len = GetWindowTextLengthA(edit);
    std::string text((size_t)len, 0);
    if (len > 0) GetWindowTextA(edit, &text[0], len + 1);
    SendMessageA(edit, WM_SETREDRAW, FALSE, 0);
    colorRange(edit, 0, len, RGB(212, 212, 212));
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = (unsigned char)text[i];
        if (std::isspace(c)) { ++i; continue; }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            size_t b = i;
            i += 2;
            while (i < text.size() && text[i] != '\n') ++i;
            colorRange(edit, (long)b, (long)i, RGB(106, 153, 85));
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            size_t b = i;
            i += 2;
            while (i + 1 < text.size() && !(text[i] == '*' && text[i + 1] == '/')) ++i;
            if (i + 1 < text.size()) i += 2;
            colorRange(edit, (long)b, (long)i, RGB(106, 153, 85));
            continue;
        }
        if (c == '"' || c == '\'') {
            size_t b = i;
            char quote = (char)c;
            ++i;
            while (i < text.size()) {
                if (text[i] == '\\' && i + 1 < text.size()) { i += 2; continue; }
                if (text[i] == quote) { ++i; break; }
                ++i;
            }
            colorRange(edit, (long)b, (long)i, RGB(206, 145, 120));
            continue;
        }
        if (c == '#') {
            size_t b = i;
            while (i < text.size() && text[i] != '\n') ++i;
            colorRange(edit, (long)b, (long)i, RGB(197, 134, 192));
            continue;
        }
        if (std::isdigit(c) || (c == '.' && i + 1 < text.size() && std::isdigit((unsigned char)text[i + 1]))) {
            size_t b = i;
            while (i < text.size() && (std::isalnum((unsigned char)text[i]) ||
                   text[i] == '.' || text[i] == '_')) ++i;
            colorRange(edit, (long)b, (long)i, RGB(181, 206, 168));
            continue;
        }
        if (std::isalpha(c) || c == '_') {
            size_t b = i;
            while (i < text.size() && isIdentChar(text[i])) ++i;
            std::string word = text.substr(b, i - b);
            COLORREF color = RGB(212, 212, 212);
            if (isCppKeyword(word)) color = RGB(86, 156, 214);
            else if (isCppType(word)) color = RGB(78, 201, 176);
            else {
                size_t j = i;
                while (j < text.size() && std::isspace((unsigned char)text[j])) ++j;
                if (j < text.size() && text[j] == '(') color = RGB(220, 220, 170);
            }
            colorRange(edit, (long)b, (long)i, color);
            continue;
        }
        size_t b = i++;
        colorRange(edit, (long)b, (long)i, RGB(212, 212, 212));
    }
    SendMessageA(edit, EM_SETSEL, (WPARAM)selStart, (LPARAM)selEnd);
    SendMessageA(edit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(edit, nullptr, TRUE);
}

static std::vector<std::string> completionCandidates(const std::string& source,
                                                      const std::string& prefix,
                                                      bool memberOnly) {
    static const char* keywords[] = {
        "auto","break","case","catch","char","class","const","constexpr","continue",
        "default","delete","do","double","else","enum","explicit","extern","false",
        "float","for","friend","if","inline","int","long","namespace","new","nullptr",
        "operator","private","protected","public","return","short","signed","sizeof",
        "static","struct","switch","template","this","throw","true","try","typedef",
        "typename","union","unsigned","using","virtual","void","volatile","while",
        "bool","concept","requires"
    };
    static const char* types[] = {
        "string","wstring","vector","unordered_map","map","unique_ptr","shared_ptr",
        "NTSTATUS","PVOID","ULONG","UNICODE_STRING","PDRIVER_OBJECT","WDFDRIVER",
        "PWDFDEVICE_INIT","DWORD","HANDLE","BOOL","SIZE_T","GUID"
    };
    static const char* members[] = {
        "length","size","empty","c_str","data","push_back","pop_back","clear",
        "begin","end","find","insert","erase","resize","reserve","at","front","back",
        "Length","MaximumLength","Buffer"
    };
    static const char* common[] = {
        "printf","fprintf","malloc","free","memcpy","memset","strlen","strcmp",
        "DbgPrint","RtlInitUnicodeString","WdfDriverCreate","STATUS_SUCCESS",
        "main","DriverEntry"
    };
    std::vector<std::string> out;
    auto add = [&](const std::string& value) {
        if (value.empty()) return;
        if (!prefix.empty() && lower(value).compare(0, prefix.size(), lower(prefix)) != 0) return;
        if (std::find(out.begin(), out.end(), value) == out.end()) out.push_back(value);
    };
    if (memberOnly) {
        for (const char* m : members) add(m);
    } else {
        for (const char* k : keywords) add(k);
        for (const char* t : types) add(t);
        for (const char* c : common) add(c);
    }
    size_t i = 0;
    while (i < source.size()) {
        unsigned char c = (unsigned char)source[i];
        if (std::isalpha(c) || c == '_') {
            size_t b = i;
            while (i < source.size() && isIdentChar(source[i])) ++i;
            std::string word = source.substr(b, i - b);
            if (word.size() > prefix.size() || prefix.empty()) add(word);
        } else {
            ++i;
        }
    }
    if (!memberOnly) out.push_back("AI Complete...");
    std::sort(out.begin(), out.end());
    if (out.size() > 17) out.resize(17);
    return out;
}

static bool completionPrefix(HWND edit, size_t& start, size_t& end, bool& memberOnly) {
    DWORD caretDword = 0, stopDword = 0;
    SendMessageA(edit, EM_GETSEL, (WPARAM)&caretDword, (LPARAM)&stopDword);
    size_t caret = caretDword;
    std::string text = editText(edit);
    if (caret > text.size()) caret = text.size();
    start = caret;
    while (start > 0 && isIdentChar(text[start - 1])) --start;
    end = caret;
    memberOnly = false;
    size_t j = start;
    while (j > 0 && (text[j - 1] == ' ' || text[j - 1] == '\t')) --j;
    if (j > 0 && text[j - 1] == '.') memberOnly = true;
    if (j > 1 && text[j - 1] == '>' && text[j - 2] == '-') memberOnly = true;
    if (j > 1 && text[j - 1] == ':' && text[j - 2] == ':') memberOnly = true;
    return !memberOnly || end > start;
}

static void hideCompletion() {
    if (g_acList) ShowWindow(g_acList, SW_HIDE);
    g_acVisible = false;
    g_acDoc = -1;
}

static void updateCompletion(HWND edit) {
    if (!g_acList || !edit) return;
    int doc = findDocByHwnd(edit);
    if (doc < 0) { hideCompletion(); return; }
    bool memberOnly = false;
    size_t start = 0, end = 0;
    if (!completionPrefix(edit, start, end, memberOnly)) { hideCompletion(); return; }
    std::string prefix = editText(edit).substr(start, end - start);
    if (!memberOnly && prefix.size() < 2) { hideCompletion(); return; }
    g_acItems = completionCandidates(editText(edit), prefix, memberOnly);
    if (g_acItems.empty()) { hideCompletion(); return; }
    SendMessageA(g_acList, LB_RESETCONTENT, 0, 0);
    for (const auto& item : g_acItems)
        SendMessageA(g_acList, LB_ADDSTRING, 0, (LPARAM)item.c_str());
    SendMessageA(g_acList, LB_SETCURSEL, 0, 0);
    g_acStart = start;
    g_acEnd = end;
    g_acDoc = doc;
    POINT pt;
    SendMessageA(edit, EM_POSFROMCHAR, (WPARAM)end, (LPARAM)&pt);
    ClientToScreen(edit, &pt);
    int height = (int)g_acItems.size() * 18 + 6;
    if (height > 240) height = 240;
    SetWindowPos(g_acList, HWND_TOPMOST, pt.x, pt.y + 18, 260, height,
                 SWP_SHOWWINDOW | SWP_NOACTIVATE);
    g_acVisible = true;
}

static void acceptCompletion(int index) {
    if (!g_acVisible || g_acDoc < 0 || index < 0 ||
        index >= (int)g_acItems.size() || g_acDoc >= (int)g_docs.size()) return;
    HWND edit = g_docs[g_acDoc].edit;
    if (g_acItems[index] == "AI Complete...") {
        g_acVisible = false;
        ShowWindow(g_acList, SW_HIDE);
        aiComplete();
        return;
    }
    SendMessageA(edit, EM_SETSEL, (WPARAM)g_acStart, (LPARAM)g_acEnd);
    SendMessageA(edit, EM_REPLACESEL, TRUE, (LPARAM)g_acItems[index].c_str());
    hideCompletion();
    g_docs[g_acDoc].dirty = true;
    updateTabTitle((size_t)g_acDoc);
    highlightCode(edit);
    setStatus("Completed: " + g_acItems[index]);
}

static bool autoPair(char c, char& open, char& close) {
    open = 0; close = 0;
    if (c == '(') { open = '('; close = ')'; return true; }
    if (c == '[') { open = '['; close = ']'; return true; }
    if (c == '{') { open = '{'; close = '}'; return true; }
    if (c == '"') { open = '"'; close = '"'; return true; }
    if (c == '\'') { open = '\''; close = '\''; return true; }
    return false;
}

static LRESULT CALLBACK CodeEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    int docIndex = findDocByHwnd(hwnd);
    WNDPROC old = (docIndex >= 0 && g_docs[docIndex].oldProc)
        ? g_docs[docIndex].oldProc : DefWindowProcA;
    if (msg == WM_KEYDOWN) {
        if (g_acVisible && g_acDoc == docIndex) {
            if (wParam == VK_DOWN || wParam == VK_UP) {
                int cur = (int)SendMessageA(g_acList, LB_GETCURSEL, 0, 0);
                int count = (int)SendMessageA(g_acList, LB_GETCOUNT, 0, 0);
                cur += (wParam == VK_DOWN) ? 1 : -1;
                if (cur < 0) cur = count - 1;
                if (cur >= count) cur = 0;
                SendMessageA(g_acList, LB_SETCURSEL, cur, 0);
                return 0;
            }
            if (wParam == VK_RETURN || wParam == VK_TAB) {
                acceptCompletion((int)SendMessageA(g_acList, LB_GETCURSEL, 0, 0));
                return 0;
            }
            if (wParam == VK_ESCAPE) { hideCompletion(); return 0; }
        }
        if (wParam == VK_SPACE && (GetKeyState(VK_CONTROL) & 0x8000)) {
            updateCompletion(hwnd);
            return 0;
        }
    }
    if (msg == WM_CHAR) {
        char c = (char)(wParam & 0xFF);
        char open = 0, close = 0;
        DWORD a = 0, b = 0;
        SendMessageA(hwnd, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
        std::string text = editText(hwnd);
        if (autoPair(c, open, close)) {
            if (a == b) {
                if (a < text.size() && text[a] == close) {
                    SendMessageA(hwnd, EM_SETSEL, (WPARAM)(a + 1), (LPARAM)(a + 1));
                    return 0;
                }
                char pair[3] = { open, close, 0 };
                SendMessageA(hwnd, EM_REPLACESEL, TRUE, (LPARAM)pair);
                SendMessageA(hwnd, EM_SETSEL, (WPARAM)(a + 1), (LPARAM)(a + 1));
                return 0;
            }
        }
        if ((c == ')' || c == ']' || c == '}') && a == b && a < text.size() && text[a] == c) {
            SendMessageA(hwnd, EM_SETSEL, (WPARAM)(a + 1), (LPARAM)(a + 1));
            return 0;
        }
        LRESULT rc = CallWindowProcA(old, hwnd, msg, wParam, lParam);
        if (std::isalnum((unsigned char)c) || c == '_' || c == '.' || c == '>')
            updateCompletion(hwnd);
        return rc;
    }
    return CallWindowProcA(old, hwnd, msg, wParam, lParam);
}

static std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        unsigned char u = (unsigned char)c;
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (u < 0x20) {
            char buf[16];
            _snprintf_s(buf, sizeof buf, _TRUNCATE, "\\u%04x", u);
            out += buf;
        } else out += c;
    }
    return out;
}

static bool jsonParseString(const std::string& json, size_t pos, std::string& out) {
    while (pos < json.size() && std::isspace((unsigned char)json[pos])) ++pos;
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') return true;
        if (c == '\\' && pos < json.size()) {
            char e = json[pos++];
            if (e == 'n') out += '\n';
            else if (e == 'r') out += '\r';
            else if (e == 't') out += '\t';
            else if (e == '"') out += '"';
            else if (e == '\\') out += '\\';
            else if (e == '/') out += '/';
            else if (e == 'u' && pos + 4 <= json.size()) {
                unsigned int code = 0;
                for (int i = 0; i < 4; ++i) {
                    char h = json[pos++];
                    code <<= 4;
                    if (h >= '0' && h <= '9') code += (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') code += (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') code += (unsigned)(h - 'A' + 10);
                }
                if (code < 0x80) out += (char)code;
                else if (code < 0x800) {
                    out += (char)(0xC0 | (code >> 6));
                    out += (char)(0x80 | (code & 0x3F));
                } else {
                    out += (char)(0xE0 | (code >> 12));
                    out += (char)(0x80 | ((code >> 6) & 0x3F));
                    out += (char)(0x80 | (code & 0x3F));
                }
            } else out += e;
        } else out += c;
    }
    return false;
}

static std::string jsonStringField(const std::string& json, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return std::string();
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return std::string();
    std::string value;
    if (!jsonParseString(json, p + 1, value)) return std::string();
    return value;
}

static std::wstring toWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static bool parseHttpUrl(const std::string& url, std::string& host, std::string& path) {
    std::string u = url;
    size_t scheme = u.find("://");
    if (scheme != std::string::npos) u = u.substr(scheme + 3);
    size_t slash = u.find('/');
    if (slash == std::string::npos) { host = u; path = "/"; }
    else { host = u.substr(0, slash); path = u.substr(slash); }
    return !host.empty();
}

static std::string httpPostJson(const std::string& url, const std::string& key,
                                const std::string& body) {
    std::string host, path;
    if (!parseHttpUrl(url, host, path)) return "invalid API endpoint";
    std::wstring agent = toWide("mycl-devenv/1.0");
    HINTERNET session = WinHttpOpen(agent.c_str(),
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return "WinHttpOpen failed";
    std::wstring wideHost = toWide(host);
    HINTERNET connect = WinHttpConnect(session, wideHost.c_str(),
        INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!connect) { WinHttpCloseHandle(session); return "WinHttpConnect failed"; }
    std::wstring widePath = toWide(path);
    HINTERNET request = WinHttpOpenRequest(connect, L"POST", widePath.c_str(),
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request) {
        WinHttpCloseHandle(connect); WinHttpCloseHandle(session);
        return "WinHttpOpenRequest failed";
    }
    std::string headers = "Content-Type: application/json\r\nAuthorization: Bearer " +
                          key + "\r\nAccept: application/json\r\n";
    std::wstring wideHeaders = toWide(headers);
    BOOL sent = WinHttpSendRequest(request, wideHeaders.c_str(), (DWORD)wideHeaders.size(),
        (LPVOID)body.c_str(), (DWORD)body.size(), (DWORD)body.size(), 0);
    if (!sent || !WinHttpReceiveResponse(request, nullptr)) {
        WinHttpCloseHandle(request); WinHttpCloseHandle(connect); WinHttpCloseHandle(session);
        return "API request failed";
    }
    std::string response;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) break;
        std::vector<char> buf(avail + 1);
        DWORD got = 0;
        if (!WinHttpReadData(request, buf.data(), avail, &got) || got == 0) break;
        response.append(buf.data(), got);
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return response;
}

static int aiProviderIndex() {
    if (g_aiProviderMode < 0 || g_aiProviderMode > 3) return 0;
    return g_aiProviderMode;
}

static const char* aiProviderName(int index) {
    static const char* names[] = {
        "GitHub Copilot CLI", "OpenAI-compatible API", "GLM (Zhipu)", "Kimi (Moonshot)"
    };
    return names[index >= 0 && index <= 3 ? index : 0];
}

static const char* aiDefaultEndpoint(int index) {
    static const char* endpoints[] = {
        "",
        "https://api.openai.com/v1/chat/completions",
        "https://open.bigmodel.cn/api/paas/v4/chat/completions",
        "https://api.moonshot.cn/v1/chat/completions"
    };
    return endpoints[index >= 0 && index <= 3 ? index : 0];
}

static const char* aiDefaultModel(int index) {
    static const char* models[] = {
        "", "gpt-4o-mini", "glm-5.4", "kimi-k3.1-pro"
    };
    return models[index >= 0 && index <= 3 ? index : 0];
}

static const char* aiKeyEnv(int index) {
    static const char* envs[] = {
        "", "OPENAI_API_KEY", "GLM_API_KEY", "MOONSHOT_API_KEY"
    };
    return envs[index >= 0 && index <= 3 ? index : 0];
}

static void updateProviderButtonText() {
    if (!g_aiProvider) return;
    char text[120];
    _snprintf_s(text, sizeof text, _TRUNCATE, "Provider: %s", aiProviderName(aiProviderIndex()));
    SetWindowTextA(g_aiProvider, text);
}

static void applyProviderPreset() {
    int index = aiProviderIndex();
    if (g_aiModel && index > 0) SetWindowTextA(g_aiModel, aiDefaultModel(index));
    if (g_aiEndpoint && index > 0) SetWindowTextA(g_aiEndpoint, aiDefaultEndpoint(index));
    updateProviderButtonText();
}

static std::string aiRequest(const std::string& prompt, bool codeOnly, int& rc) {
    if (aiProviderIndex() == 0) {
        std::string cmd = copilotCommand(prompt, !codeOnly);
        appendOutput("> " + cmd + "\n");
        std::string out;
        rc = runProcessCapture(cmd, out);
        return out;
    }
    int provider = aiProviderIndex();
    std::string key = editText(g_aiKey);
    if (key.empty()) {
        const char* env = std::getenv(aiKeyEnv(provider));
        if (env) key = env;
        if (key.empty() && provider == 2) {
            env = std::getenv("ZHIPU_API_KEY");
            if (env) key = env;
        }
        if (key.empty() && provider == 3) {
            env = std::getenv("KIMI_API_KEY");
            if (env) key = env;
        }
    }
    if (key.empty()) {
        rc = 2;
        return "API key is empty. Enter a key or set " + std::string(aiKeyEnv(provider)) + ".";
    }
    std::string model = editText(g_aiModel);
    if (model.empty()) model = aiDefaultModel(provider);
    std::string endpoint = editText(g_aiEndpoint);
    if (endpoint.empty()) endpoint = aiDefaultEndpoint(provider);
    std::string system = codeOnly
        ? "You are a C/C++ coding assistant. Return only the code fragment, no explanation and no markdown fences."
        : "You are a concise C/C++ coding assistant.";
    std::string body = "{\"model\":\"" + jsonEscape(model) +
        "\",\"messages\":[{\"role\":\"system\",\"content\":\"" + jsonEscape(system) +
        "\"},{\"role\":\"user\",\"content\":\"" + jsonEscape(prompt) + "\"}]";
    if (provider == 2) {
        body += ",\"thinking\":{\"type\":\"enabled\"},\"reasoning_effort\":\"low\",";
        body += "\"temperature\":1,\"top_p\":0.95}";
    } else if (provider == 3) {
        body += ",\"reasoning_effort\":\"low\"}";
    } else {
        body += ",\"temperature\":0.2}";
    }
    appendOutput("> HTTP POST " + endpoint + " (model=" + model + ")\n");
    std::string response = httpPostJson(endpoint, key, body);
    std::string content = jsonStringField(response, "content");
    if (!content.empty()) { rc = 0; return content; }
    rc = 1;
    std::string err = jsonStringField(response, "message");
    return err.empty() ? response : err;
}

static std::string cleanCodeResponse(std::string text) {
    size_t a = 0;
    while (a < text.size() && std::isspace((unsigned char)text[a])) ++a;
    if (text.compare(a, 3, "```") == 0) {
        size_t nl = text.find('\n', a + 3);
        if (nl != std::string::npos) a = nl + 1;
        size_t fence = text.rfind("```");
        if (fence != std::string::npos && fence >= a) text = text.substr(a, fence - a);
        else text = text.substr(a);
    }
    size_t b = text.size();
    while (b > 0 && (text[b - 1] == '\n' || text[b - 1] == '\r')) --b;
    return text.substr(0, b);
}

static void styleRange(HWND edit, size_t start, size_t end, bool aiStyle) {
    if (!edit || end < start) return;
    CHARFORMAT2A cf;
    memset(&cf, 0, sizeof cf);
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_ITALIC | CFM_BACKCOLOR;
    cf.dwEffects = aiStyle ? CFE_ITALIC : 0;
    cf.crBackColor = aiStyle ? RGB(198, 255, 198) : RGB(30, 30, 30);
    SendMessageA(edit, EM_SETSEL, (WPARAM)start, (LPARAM)end);
    SendMessageA(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}

static std::string copilotCommand(const std::string& prompt, bool explain) {
    return std::string("gh copilot ") + (explain ? "explain " : "suggest ") + quoteArg(prompt);
}

static std::string gitCommand(const std::string& subcommand) {
    return "git -C " + quoteArg(g_repo.empty() ? std::string(".") : g_repo) + " " + subcommand;
}

static std::string projectKind(const Project& p) {
    if (!p.kind.empty()) return p.kind;
    return p.driver ? "sys" : "exe";
}

static std::string objectPathFor(const Project& p, const std::string& source) {
    std::string name = baseName(source);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name = name.substr(0, dot);
    return joinPath(p.dir, name + ".obj");
}

static std::string compileObjectCommand(const Project& p, const std::string& source,
                                        const std::string& cl) {
    return quoteArg(cl) + " /nologo /std:c++17 /EHsc /O2 /c " +
           quoteArg(source) + " /Fo:" + quoteArg(objectPathFor(p, source));
}

static std::string libraryCommand(const Project& p) {
    std::string lib = joinPath(g_repo, "toolchain\\msvc-compat\\lib.exe");
    std::string cmd = quoteArg(lib) + " /OUT:" + quoteArg(p.output);
    for (const auto& src : p.sources) cmd += " " + quoteArg(objectPathFor(p, src));
    return cmd;
}

static std::string resourceObjectPath(const Project& p, const std::string& resource) {
    std::string name = baseName(resource);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name = name.substr(0, dot);
    return joinPath(p.dir, name + ".res");
}

static std::string winCompileCommand(const Project& p, const std::string& source) {
    std::string cl = joinPath(g_repo, "toolchain\\msvc-compat\\cl.exe");
    return quoteArg(cl) + " -msvc-full /nologo /std:c++17 /EHsc /O2 /c " +
           quoteArg(source) + " /Fo:" + quoteArg(objectPathFor(p, source));
}

static std::string winResourceCommand(const Project& p, const std::string& resource) {
    std::string rc = joinPath(g_repo, "toolchain\\msvc-compat\\rc.exe");
    return quoteArg(rc) + " -msvc-full /fo " +
           quoteArg(resourceObjectPath(p, resource)) + " " + quoteArg(resource);
}

static std::string winLinkCommand(const Project& p) {
    std::string link = joinPath(g_repo, "toolchain\\msvc-compat\\link.exe");
    std::string cmd = quoteArg(link) + " -msvc-full /nologo /SUBSYSTEM:WINDOWS /MACHINE:X64 /OUT:" +
                      quoteArg(p.output);
    for (const auto& src : p.sources) cmd += " " + quoteArg(objectPathFor(p, src));
    for (const auto& rc : p.resources) cmd += " " + quoteArg(resourceObjectPath(p, rc));
    cmd += " user32.lib gdi32.lib comctl32.lib shell32.lib";
    return cmd;
}

static std::string buildCommand(const Project& p, const std::string& cl) {
    std::string kind = projectKind(p);
    std::string cmd = quoteArg(cl) + " /nologo ";
    if (kind == "win") return winLinkCommand(p);
    if (kind == "sys") cmd += "/kernel /wdm /gs /seh ";
    else if (kind == "dll") cmd += "/std:c++17 /EHsc /O2 /LD ";
    else if (kind == "lib") cmd += "/std:c++17 /EHsc /O2 /c ";
    else cmd += "/std:c++17 /EHsc /O2 ";
    for (const auto& src : p.sources) cmd += quoteArg(src) + " ";
    if (kind == "sys") cmd += "/link /subsystem:native /out:" + quoteArg(p.output);
    else if (kind == "lib") cmd += "/Fo:" + quoteArg(objectPathFor(p, p.sources.empty() ? std::string() : p.sources[0]));
    else cmd += "/Fe:" + quoteArg(p.output);
    return cmd;
}

static void setStatus(const std::string& text) {
    if (g_status) SetWindowTextA(g_status, text.c_str());
}

static void appendOutput(const std::string& text) {
    if (!g_output) return;
    SendMessageA(g_output, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
    SendMessageA(g_output, EM_REPLACESEL, FALSE, (LPARAM)text.c_str());
    SendMessageA(g_output, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
    SendMessageA(g_output, EM_SCROLLCARET, (WPARAM)0, (LPARAM)0);
}

static int runProcessCapture(const std::string& command, std::string& output) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    SECURITY_ATTRIBUTES sa;
    HANDLE rd = nullptr, wr = nullptr;
    memset(&si, 0, sizeof si);
    memset(&pi, 0, sizeof pi);
    memset(&sa, 0, sizeof sa);
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;
    output.clear();
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.wShowWindow = SW_HIDE;
    std::vector<char> cmd(command.begin(), command.end());
    cmd.push_back(0);
    BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, g_repo.empty() ? nullptr : g_repo.c_str(),
                             &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return -1; }
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            char buf[4096];
            DWORD got = 0;
            if (ReadFile(rd, buf, sizeof buf - 1, &got, nullptr) && got) {
                buf[got] = 0;
                output += buf;
            }
        } else if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            break;
        }
        Sleep(5);
    }
    CloseHandle(rd);
    DWORD rc = 0;
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)rc;
}

static int findDocByHwnd(HWND hwnd) {
    for (size_t i = 0; i < g_docs.size(); ++i)
        if (g_docs[i].edit == hwnd) return (int)i;
    return -1;
}

static int findDocByPath(const std::string& path) {
    std::string key = lower(path);
    for (size_t i = 0; i < g_docs.size(); ++i)
        if (lower(g_docs[i].path) == key) return (int)i;
    return -1;
}

static void updateTabTitle(size_t i) {
    if (!g_tab || i >= g_docs.size()) return;
    std::string title = g_docs[i].title + (g_docs[i].dirty ? " *" : "");
    TCITEMA item;
    memset(&item, 0, sizeof item);
    item.mask = TCIF_TEXT;
    item.pszText = (LPSTR)title.c_str();
    TabCtrl_SetItem(g_tab, g_docs[i].tab, &item);
}

static void activateDoc(int i) {
    if (i < 0 || i >= (int)g_docs.size()) return;
    g_active = i;
    TabCtrl_SetCurSel(g_tab, g_docs[i].tab);
    for (size_t k = 0; k < g_docs.size(); ++k)
        ShowWindow(g_docs[k].edit, k == (size_t)i ? SW_SHOW : SW_HIDE);
    RECT rc;
    GetClientRect(g_tab, &rc);
    TabCtrl_AdjustRect(g_tab, FALSE, &rc);
    MoveWindow(g_docs[i].edit, rc.left, rc.top, rc.right - rc.left,
               rc.bottom - rc.top, TRUE);
    SetFocus(g_docs[i].edit);
    setStatus(g_docs[i].path.empty() ? g_docs[i].title : g_docs[i].path);
}

static void refreshTree() {
    if (!g_tree) return;
    TreeView_DeleteAllItems(g_tree);
    g_treePaths.clear();
    TVINSERTSTRUCTA ins;
    memset(&ins, 0, sizeof ins);
    ins.hParent = TVI_ROOT;
    ins.item.mask = TVIF_TEXT | TVIF_PARAM;
    std::string rootName = g_project.name.empty() ? "Solution" : g_project.name + " (Solution)";
    ins.item.pszText = (LPSTR)rootName.c_str();
    ins.item.lParam = 0;
    HTREEITEM hRoot = TreeView_InsertItem(g_tree, &ins);

    std::string sourceCat = "Source Files (" + std::to_string(g_project.sources.size()) + ")";
    ins.hParent = hRoot;
    ins.item.pszText = (LPSTR)sourceCat.c_str();
    ins.item.lParam = 0;
    HTREEITEM hSrc = TreeView_InsertItem(g_tree, &ins);

    for (const auto& src : g_project.sources) {
        g_treePaths.push_back(src);
        ins.hParent = hSrc;
        ins.item.pszText = (LPSTR)baseName(src).c_str();
        ins.item.lParam = (LPARAM)g_treePaths.size();
        TreeView_InsertItem(g_tree, &ins);
    }

    ins.hParent = hRoot;
    ins.item.pszText = (LPSTR)"Project File";
    ins.item.lParam = 0;
    HTREEITEM hProj = TreeView_InsertItem(g_tree, &ins);
    if (!g_project.file.empty()) {
        g_treePaths.push_back(g_project.file);
        ins.hParent = hProj;
        ins.item.pszText = (LPSTR)baseName(g_project.file).c_str();
        ins.item.lParam = (LPARAM)g_treePaths.size();
        TreeView_InsertItem(g_tree, &ins);
    }
    TreeView_Expand(g_tree, hRoot, TVE_EXPAND);
    TreeView_Expand(g_tree, hSrc, TVE_EXPAND);
}

static void openFile(const std::string& path, bool activate = true) {
    int existing = findDocByPath(path);
    if (existing >= 0) { if (activate) activateDoc(existing); return; }
    Doc doc;
    doc.path = path;
    doc.title = path.empty() ? "Untitled.cpp" : baseName(path);
    doc.edit = CreateWindowExA(0, RICHEDIT_CLASSA, "",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | ES_MULTILINE | ES_AUTOVSCROLL |
        ES_WANTRETURN,
        0, 0, 100, 100, g_tab, (HMENU)(INT_PTR)(ID_EDIT_BASE + (int)g_docs.size()),
        nullptr, nullptr);
    SetWindowTheme(doc.edit, L"DarkMode_Explorer", L"");
    SendMessageA(doc.edit, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageA(doc.edit, EM_LIMITTEXT, 4 * 1024 * 1024, 0);
    SendMessageA(doc.edit, EM_SETTEXTMODE, TM_PLAINTEXT, 0);
    std::string text;
    if (!path.empty() && readAll(path, text)) {
        doc.loading = true;
        SetWindowTextA(doc.edit, text.c_str());
        doc.loading = false;
    }
    highlightCode(doc.edit);
    doc.tab = (int)g_docs.size();
    TCITEMA item;
    memset(&item, 0, sizeof item);
    item.mask = TCIF_TEXT | TCIF_PARAM;
    item.pszText = (LPSTR)doc.title.c_str();
    item.lParam = (LPARAM)doc.tab;
    TabCtrl_InsertItem(g_tab, doc.tab, &item);
    g_docs.push_back(doc);
    g_docs.back().oldProc = (WNDPROC)SetWindowLongPtrA(
        g_docs.back().edit, GWLP_WNDPROC, (LONG_PTR)CodeEditProc);
    if (activate) activateDoc((int)g_docs.size() - 1);
}

static bool saveDoc(size_t i) {
    if (i >= g_docs.size()) return false;
    Doc& doc = g_docs[i];
    if (doc.path.empty()) {
        SendMessageA(g_hwnd, WM_COMMAND, ID_SAVE_AS, 0);
        return false;
    }
    int len = GetWindowTextLengthA(doc.edit);
    std::string text((size_t)len, 0);
    if (len > 0) GetWindowTextA(doc.edit, &text[0], len + 1);
    if (!writeAll(doc.path, text)) {
        MessageBoxA(g_hwnd, "Cannot save file", doc.path.c_str(), MB_ICONERROR);
        return false;
    }
    doc.dirty = false;
    updateTabTitle(i);
    setStatus("Saved " + doc.path);
    return true;
}

static bool saveAll() {
    for (size_t i = 0; i < g_docs.size(); ++i)
        if (g_docs[i].dirty && !saveDoc(i)) return false;
    return true;
}

static bool saveProject() {
    if (g_project.file.empty()) return false;
    return writeAll(g_project.file, projectContent(g_project));
}

static void loadProject(const std::string& path) {
    Project p;
    p.file = path;
    p.dir = pathDir(path);
    std::string text;
    if (!readAll(path, text)) {
        MessageBoxA(g_hwnd, "Cannot open project", path.c_str(), MB_ICONERROR);
        return;
    }
    parseProjectContent(text, p, true);
    g_project = p;
    refreshTree();
    setStatus("Loaded project " + g_project.name);
    if (!g_project.sources.empty()) openFile(g_project.sources[0]);
}

struct ProjectTemplate {
    const char* name;
    const char* description;
    const char* kind;
    const char* sourceName;
    const char* source;
};

static const ProjectTemplate kTemplates[] = {
    { "Console Application", "Console .exe with a C++ main function",
      "exe", "main.cpp",
      "#include <cstdio>\n\nint main() {\n    std::printf(\"Hello from mycl devenv\\n\");\n    return 0;\n}\n" },
    { "Empty Project", "Minimal console .exe with an empty main function",
      "exe", "main.cpp",
      "int main() {\n    return 0;\n}\n" },
    { "WDM Driver", "Kernel-mode .sys using DriverEntry and DbgPrint",
      "sys", "driver.c",
      "#include <ntddk.h>\n\n"
      "NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {\n"
      "    UNREFERENCED_PARAMETER(DriverObject);\n"
      "    UNREFERENCED_PARAMETER(RegistryPath);\n"
      "    DbgPrint(\"Hello from mycl WDM template\\n\");\n"
      "    return STATUS_SUCCESS;\n"
      "}\n" },
    { "KMDF Driver", "Kernel-mode .sys using WdfDriverCreate",
      "sys", "driver.c",
      "#include <ntddk.h>\n#include <wdf.h>\n\n"
      "EVT_WDF_DRIVER_DEVICE_ADD EvtDeviceAdd;\n\n"
      "NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {\n"
      "    WDF_DRIVER_CONFIG config;\n"
      "    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);\n"
      "    return WdfDriverCreate(DriverObject, RegistryPath,\n"
      "                           WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);\n"
      "}\n\n"
      "NTSTATUS EvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit) {\n"
      "    UNREFERENCED_PARAMETER(Driver);\n"
      "    UNREFERENCED_PARAMETER(DeviceInit);\n"
      "    return STATUS_SUCCESS;\n"
      "}\n" },
    { "Windows UI Application", "Win32 desktop window with WinMain, WndProc, menu and manifest",
      "win", "main.cpp",
      "#define WIN32_LEAN_AND_MEAN\n"
      "#include <windows.h>\n\n"
      "#define IDM_EXIT 1001\n\n"
      "static const char kClassName[] = \"MyclWinUiWindow\";\n\n"
      "static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {\n"
      "    switch (msg) {\n"
      "    case WM_COMMAND:\n"
      "        if (LOWORD(wParam) == IDM_EXIT) { DestroyWindow(hwnd); return 0; }\n"
      "        return 0;\n"
      "    case WM_PAINT: {\n"
      "        PAINTSTRUCT ps;\n"
      "        HDC hdc = BeginPaint(hwnd, &ps);\n"
      "        const char* text = \"Hello from mycl Windows UI\";\n"
      "        DrawTextA(hdc, text, -1, &ps.rcPaint, DT_CENTER | DT_VCENTER | DT_SINGLELINE);\n"
      "        EndPaint(hwnd, &ps);\n"
      "        return 0;\n"
      "    }\n"
      "    case WM_DESTROY:/n"
      "        PostQuitMessage(0);\n"
      "        return 0;\n"
      "    }\n"
      "    return DefWindowProcA(hwnd, msg, wParam, lParam);\n"
      "}\n\n"
      "int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int cmdShow) {\n"
      "    WNDCLASSEXA wc;\n"
      "    memset(&wc, 0, sizeof wc);\n"
      "    wc.cbSize = sizeof wc;\n"
      "    wc.lpfnWndProc = WndProc;\n"
      "    wc.hInstance = hInstance;\n"
      "    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);\n"
      "    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);\n"
      "    wc.lpszClassName = kClassName;\n"
      "    RegisterClassExA(&wc);\n\n"
      "    HMENU menu = CreateMenu();\n"
      "    HMENU file = CreatePopupMenu();\n"
      "    AppendMenuA(file, MF_STRING, IDM_EXIT, \"Exit\");\n"
      "    AppendMenuA(menu, MF_POPUP, (UINT_PTR)file, \"File\");\n\n"
      "    HWND hwnd = CreateWindowExA(0, kClassName, \"mycl Windows UI\",\n"
      "        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 640, 420,\n"
      "        nullptr, menu, hInstance, nullptr);\n"
      "    if (!hwnd) return 1;\n"
      "    ShowWindow(hwnd, cmdShow);\n"
      "    UpdateWindow(hwnd);\n\n"
      "    MSG msg;\n"
      "    while (GetMessageA(&msg, nullptr, 0, 0)) {\n"
      "        TranslateMessage(&msg);\n"
      "        DispatchMessageA(&msg);\n"
      "    }\n"
      "    return (int)msg.wParam;\n"
      "}\n" },
    { "Windows DLL", "Shared library .dll with DllMain",
      "dll", "dllmain.cpp",
      "int DllMain(void* module, unsigned long reason, void* reserved) {\n"
      "    (void)module;\n    (void)reserved;\n"
      "    return reason != 0;\n"
      "}\n" },
    { "Static Library", "Static .lib with a sample function",
      "lib", "lib.cpp",
      "int mycl_template_add(int a, int b) {\n    return a + b;\n}\n" }
};

static size_t templateCount() {
    return sizeof(kTemplates) / sizeof(kTemplates[0]);
}

static const ProjectTemplate& templateAt(size_t index) {
    if (index >= templateCount()) index = 0;
    return kTemplates[index];
}

static std::string templateOutputName(const std::string& stem, const std::string& kind) {
    if (kind == "sys") return stem + ".sys";
    if (kind == "win") return stem + ".exe";
    if (kind == "dll") return stem + ".dll";
    if (kind == "lib") return stem + ".lib";
    return stem + ".exe";
}

static bool createProjectFromTemplate(const std::string& path,
                                      const std::string& stem, size_t index) {
    const ProjectTemplate& tpl = templateAt(index);
    std::string dir = pathDir(path);
    std::string source = joinPath(dir, stem + "." + std::string(baseName(tpl.sourceName)).substr(std::string(baseName(tpl.sourceName)).find_last_of('.') + 1));
    std::string srcName = tpl.sourceName;
    size_t dot = srcName.find_last_of('.');
    std::string ext = dot == std::string::npos ? "cpp" : srcName.substr(dot + 1);
    source = joinPath(dir, stem + "." + ext);
    if (!writeAll(source, tpl.source)) {
        MessageBoxA(g_hwnd, "Cannot write template source", source.c_str(), MB_ICONERROR);
        return false;
    }
    Project p;
    p.file = path;
    p.dir = dir;
    p.name = stem;
    p.kind = tpl.kind;
    p.driver = std::string(tpl.kind) == "sys";
    p.output = joinPath(dir, templateOutputName(stem, p.kind));
    p.sources.push_back(source);
    if (p.kind == "win") {
        std::string manifestPath = joinPath(dir, stem + ".manifest");
        std::string resourcePath = joinPath(dir, stem + ".rc");
        std::string manifest =
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
            "<assembly manifestVersion=\"1.0\" xmlns=\"urn:schemas-microsoft-com:asm.v1\">\n"
            "  <assemblyIdentity type=\"win32\" name=\"mycl.WinUI\" version=\"1.0.0.0\"/>\n"
            "  <application xmlns=\"urn:schemas-microsoft-com:asm.v3\">\n"
            "    <windowsSettings>\n"
            "      <dpiAware xmlns=\"http://schemas.microsoft.com/SMI/2005/WindowsSettings\">true</dpiAware>\n"
            "    </windowsSettings>\n"
            "  </application>\n"
            "</assembly>\n";
        std::string resource = "1 24 \"" + stem + ".manifest\"\n";
        writeAll(manifestPath, manifest);
        writeAll(resourcePath, resource);
        p.resources.push_back(resourcePath);
    }
    if (!writeAll(path, projectContent(p))) {
        MessageBoxA(g_hwnd, "Cannot write project file", path.c_str(), MB_ICONERROR);
        return false;
    }
    g_project = p;
    refreshTree();
    openFile(source);
    appendOutput("Created " + std::string(tpl.name) + " project: " + path + "\n");
    setStatus("Created " + std::string(tpl.name) + " project " + stem);
    return true;
}

static std::string chooseFile(bool save, const char* title, const char* filter,
                              const char* defExt, const char* initial = nullptr) {
    char file[MAX_PATH];
    file[0] = 0;
    if (initial) _snprintf_s(file, MAX_PATH, _TRUNCATE, "%s", initial);
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = defExt;
    ofn.Flags = save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST;
    if (save ? GetSaveFileNameA(&ofn) : GetOpenFileNameA(&ofn)) return file;
    return std::string();
}

static LRESULT CALLBACK TemplateWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

static int chooseTemplate(std::string& name) {
    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = TemplateWndProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(DKGRAY_BRUSH);
    wc.lpszClassName = "MyclTemplateBox";
    RegisterClassExA(&wc);
    RECT pr;
    GetWindowRect(g_hwnd, &pr);
    int x = pr.left + (pr.right - pr.left - 560) / 2;
    int y = pr.top + (pr.bottom - pr.top - 360) / 2;
    g_templateIndex = 0;
    g_templateDone = false;
    g_templateIndex = 0;
    g_templateName = "MyProject";
    HWND w = CreateWindowExA(WS_EX_DLGMODALFRAME, "MyclTemplateBox",
        "New Project - mycl templates",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, 560, 360, g_hwnd, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (!w) return -1;
    g_templateWindow = w;
    ShowWindow(w, SW_SHOW);
    MSG msg;
    while (!g_templateDone && GetMessageA(&msg, nullptr, 0, 0)) {
        if (msg.hwnd == w || IsChild(w, msg.hwnd)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    DestroyWindow(w);
    g_templateWindow = nullptr;
    name = g_templateName;
    return g_templateIndex;
}

static LRESULT CALLBACK TemplateWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        CreateWindowExA(0, "STATIC", "Select a project template:",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 12, 10, 360, 22,
            hwnd, nullptr, nullptr, nullptr);
        g_templateList = CreateWindowExA(0, "LISTBOX", "",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_HASSTRINGS,
            12, 38, 360, 250, hwnd, (HMENU)(INT_PTR)ID_TPL_LIST, nullptr, nullptr);
        SendMessageA(g_templateList, WM_SETFONT, (WPARAM)g_font, TRUE);
        for (size_t i = 0; i < templateCount(); ++i)
            SendMessageA(g_templateList, LB_ADDSTRING, 0, (LPARAM)kTemplates[i].name);
        SendMessageA(g_templateList, LB_SETCURSEL, 0, 0);
        CreateWindowExA(0, "STATIC", "Project name:",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 384, 38, 160, 22,
            hwnd, nullptr, nullptr, nullptr);
        g_templateNameEdit = CreateWindowExA(0, "EDIT", "MyProject",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            384, 64, 160, 26, hwnd, (HMENU)(INT_PTR)ID_TPL_NAME, nullptr, nullptr);
        SendMessageA(g_templateNameEdit, WM_SETFONT, (WPARAM)g_font, TRUE);
        CreateWindowExA(0, "STATIC", "Description",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 384, 104, 160, 22,
            hwnd, nullptr, nullptr, nullptr);
        {
            g_templateDesc = CreateWindowExA(0, "STATIC", kTemplates[0].description,
                WS_CHILD | WS_VISIBLE | SS_LEFT, 384, 128, 160, 100,
                hwnd, (HMENU)(INT_PTR)ID_TPL_DESC, nullptr, nullptr);
            SendMessageA(g_templateDesc, WM_SETFONT, (WPARAM)g_font, TRUE);
        }
        CreateWindowExA(0, "BUTTON", "Create", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            386, 282, 76, 28, hwnd, (HMENU)(INT_PTR)ID_TPL_OK, nullptr, nullptr);
        CreateWindowExA(0, "BUTTON", "Cancel", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            468, 282, 76, 28, hwnd, (HMENU)(INT_PTR)ID_TPL_CANCEL, nullptr, nullptr);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wParam) == ID_TPL_LIST && HIWORD(wParam) == LBN_SELCHANGE) {
            g_templateIndex = (int)SendMessageA(g_templateList, LB_GETCURSEL, 0, 0);
            if (g_templateIndex >= 0 && (size_t)g_templateIndex < templateCount() && g_templateDesc)
                SetWindowTextA(g_templateDesc, kTemplates[g_templateIndex].description);
            return 0;
        }
        if (LOWORD(wParam) == ID_TPL_OK) {
            g_templateIndex = (int)SendMessageA(g_templateList, LB_GETCURSEL, 0, 0);
            g_templateName = editText(g_templateNameEdit);
            g_templateDone = true;
            return 0;
        }
        if (LOWORD(wParam) == ID_TPL_CANCEL) { g_templateIndex = -1; g_templateDone = true; return 0; }
        return 0;
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wParam, RGB(212, 212, 212));
        SetBkColor((HDC)wParam, RGB(30, 30, 30));
        return (LRESULT)g_editBg;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lParam;
        if (di->CtlType == ODT_BUTTON) {
            FillRect(di->hDC, &di->rcItem, g_panelBg);
            SetTextColor(di->hDC, RGB(212, 212, 212));
            SetBkMode(di->hDC, TRANSPARENT);
            char text[80];
            GetWindowTextA(di->hwndItem, text, sizeof text);
            DrawTextA(di->hDC, text, -1, &di->rcItem,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            return TRUE;
        }
        return FALSE;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wParam, &rc, g_panelBg);
        return 1;
    }
    case WM_CLOSE:
        g_templateIndex = -1;
        g_templateDone = true;
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void newProject() {
    std::string name;
    int index = chooseTemplate(name);
    if (index < 0) return;
    if (name.empty()) name = "MyProject";
    std::string saveName = name + ".myclproj";
    char initial[MAX_PATH];
    _snprintf_s(initial, MAX_PATH, _TRUNCATE, "%s", saveName.c_str());
    std::string path = chooseFile(true, "Create mycl project",
        "mycl project (*.myclproj)\0*.myclproj\0All files (*.*)\0*.*\0\0", "myclproj", initial);
    if (path.empty()) return;
    if (!endsWith(path, ".myclproj")) path += ".myclproj";
    std::string stem = baseName(path);
    size_t dot = stem.find_last_of('.');
    if (dot != std::string::npos) stem = stem.substr(0, dot);
    createProjectFromTemplate(path, stem, (size_t)index);
}

static void newSource() {
    openFile("");
}

static void openCommand() {
    std::string path = chooseFile(false, "Open source or project",
        "Projects and sources\0*.myclproj;*.c;*.cpp;*.cc;*.h;*.hpp\0All files (*.*)\0*.*\0\0", nullptr);
    if (path.empty()) return;
    if (endsWith(path, ".myclproj")) loadProject(path);
    else openFile(path);
}

static void saveAsCommand() {
    if (g_active < 0) return;
    std::string path = chooseFile(true, "Save As",
        "C/C++ source (*.c;*.cpp;*.cc)\0*.c;*.cpp;*.cc\0Header (*.h;*.hpp)\0*.h;*.hpp\0All files (*.*)\0*.*\0\0", "cpp");
    if (path.empty()) return;
    Doc& doc = g_docs[g_active];
    doc.path = path;
    doc.title = baseName(path);
    updateTabTitle((size_t)g_active);
    saveDoc((size_t)g_active);
}

static void closeCommand() {
    if (g_active < 0) return;
    if (g_docs[g_active].dirty) {
        int rc = MessageBoxA(g_hwnd, "Save changes?", g_docs[g_active].title.c_str(),
                             MB_YESNOCANCEL | MB_ICONQUESTION);
        if (rc == IDCANCEL) return;
        if (rc == IDYES) saveDoc((size_t)g_active);
    }
    if (g_docs[g_active].oldProc)
        SetWindowLongPtrA(g_docs[g_active].edit, GWLP_WNDPROC,
                          (LONG_PTR)g_docs[g_active].oldProc);
    hideCompletion();
    DestroyWindow(g_docs[g_active].edit);
    g_docs.erase(g_docs.begin() + g_active);
    TabCtrl_DeleteAllItems(g_tab);
    for (size_t i = 0; i < g_docs.size(); ++i) {
        g_docs[i].tab = (int)i;
        TCITEMA item;
        memset(&item, 0, sizeof item);
        item.mask = TCIF_TEXT | TCIF_PARAM;
        std::string title = g_docs[i].title + (g_docs[i].dirty ? " *" : "");
        item.pszText = (LPSTR)title.c_str();
        item.lParam = (LPARAM)i;
        TabCtrl_InsertItem(g_tab, (int)i, &item);
        SetWindowLongPtrA(g_docs[i].edit, GWLP_ID, ID_EDIT_BASE + (int)i);
    }
    g_active = -1;
    if (!g_docs.empty()) activateDoc((int)g_docs.size() - 1);
}

static void buildCommand(bool clean) {
    if (!saveAll()) return;
    if (clean) {
        if (fileExists(g_project.output)) DeleteFileA(g_project.output.c_str());
        for (const auto& src : g_project.sources) {
            std::string obj = objectPathFor(g_project, src);
            if (fileExists(obj)) DeleteFileA(obj.c_str());
        }
        for (const auto& res : g_project.resources) {
            std::string obj = resourceObjectPath(g_project, res);
            if (fileExists(obj)) DeleteFileA(obj.c_str());
        }
        appendOutput("Clean: " + g_project.output + "\n");
        setStatus("Clean complete");
        return;
    }
    if (g_project.sources.empty()) {
        MessageBoxA(g_hwnd, "No project sources. Create or open a project first.",
                    "Build", MB_ICONINFORMATION);
        return;
    }
    saveProject();
    std::string out;
    int rc = 0;
    if (projectKind(g_project) == "win") {
        for (const auto& src : g_project.sources) {
            std::string cmd = winCompileCommand(g_project, src);
            appendOutput("> " + cmd + "\n");
            rc = runProcessCapture(cmd, out);
            appendOutput(out);
            if (rc != 0) break;
        }
        if (rc == 0) {
            for (const auto& res : g_project.resources) {
                std::string cmd = winResourceCommand(g_project, res);
                appendOutput("> " + cmd + "\n");
                rc = runProcessCapture(cmd, out);
                appendOutput(out);
                if (rc != 0) break;
            }
        }
        if (rc == 0) {
            std::string cmd = winLinkCommand(g_project);
            appendOutput("> " + cmd + "\n");
            rc = runProcessCapture(cmd, out);
            appendOutput(out);
        }
    } else if (projectKind(g_project) == "lib") {
        for (const auto& src : g_project.sources) {
            std::string cmd = compileObjectCommand(g_project, src, g_cl);
            appendOutput("> " + cmd + "\n");
            rc = runProcessCapture(cmd, out);
            appendOutput(out);
            if (rc != 0) break;
        }
        if (rc == 0) {
            std::string cmd = libraryCommand(g_project);
            appendOutput("> " + cmd + "\n");
            rc = runProcessCapture(cmd, out);
            appendOutput(out);
        }
    } else {
        std::string cmd = buildCommand(g_project, g_cl);
        appendOutput("> " + cmd + "\n");
        rc = runProcessCapture(cmd, out);
        appendOutput(out);
    }
    char msg[256];
    _snprintf_s(msg, sizeof msg, _TRUNCATE, "Build exit=%d", rc);
    setStatus(msg);
    appendOutput(std::string("Build exit=") + std::to_string(rc) + "\n");
}

static bool launchProcessDetached(const std::string& command) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    memset(&pi, 0, sizeof pi);
    si.cb = sizeof si;
    std::vector<char> cmd(command.begin(), command.end());
    cmd.push_back(0);
    BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                             CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static void runCommand() {
    if (!saveAll()) return;
    if (!fileExists(g_project.output)) {
        MessageBoxA(g_hwnd, "Build the project first.", "Run", MB_ICONINFORMATION);
        return;
    }
    if (g_project.driver) {
        MessageBoxA(g_hwnd, "Kernel drivers cannot be started from the IDE.\nUse Check Driver instead.",
                    "Run", MB_ICONINFORMATION);
        return;
    }
    appendOutput("> " + g_project.output + "\n");
    if (projectKind(g_project) == "win") {
        bool ok = launchProcessDetached(quoteArg(g_project.output));
        appendOutput(ok ? "Windows UI process launched\n" : "Failed to launch Windows UI process\n");
        setStatus(ok ? "Windows UI launched" : "Windows UI launch failed");
        return;
    }
    std::string out;
    int rc = runProcessCapture(quoteArg(g_project.output), out);
    appendOutput(out);
    appendOutput("Run exit=" + std::to_string(rc) + "\n");
}

static void checkCommand() {
    if (!saveAll()) return;
    if (!fileExists(g_project.output)) {
        MessageBoxA(g_hwnd, "Build the driver first.", "Check", MB_ICONINFORMATION);
        return;
    }
    std::string cmd = quoteArg(g_dumpbin) + " -k " + quoteArg(g_project.output);
    appendOutput("> " + cmd + "\n");
    std::string out;
    int rc = runProcessCapture(cmd, out);
    appendOutput(out);
    appendOutput("Check exit=" + std::to_string(rc) + "\n");
}

static std::string editText(HWND edit) {
    if (!edit) return std::string();
    int len = GetWindowTextLengthA(edit);
    std::string text((size_t)len, 0);
    if (len > 0) GetWindowTextA(edit, &text[0], len + 1);
    return text;
}

static std::string selectedCode() {
    if (g_active < 0 || g_active >= (int)g_docs.size()) return std::string();
    HWND edit = g_docs[g_active].edit;
    DWORD a = 0, b = 0;
    SendMessageA(edit, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
    if (a == b) return std::string();
    std::string all = editText(edit);
    if (a >= all.size()) return std::string();
    size_t end = b > all.size() ? all.size() : (size_t)b;
    return all.substr((size_t)a, end - (size_t)a);
}

static std::string oneLine(std::string s) {
    for (char& c : s) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    return s;
}


static std::string aiPromptText() {
    std::string text = editText(g_aiPrompt);
    if (g_aiPromptPlaceholder || text == kAiPromptPlaceholder) return std::string();
    return text;
}

static void aiAsk(bool explain) {
    std::string prompt = oneLine(aiPromptText());
    std::string sel = selectedCode();
    if (!sel.empty() && prompt.find(sel) == std::string::npos)
        prompt += (prompt.empty() ? std::string() : " ") + "Selected code: " + oneLine(sel);
    if (prompt.empty()) prompt = explain ? "Explain this C/C++ code" : "Suggest an improvement for this C/C++ code";
    int rc = 0;
    std::string out = aiRequest(prompt, false, rc);
    SetWindowTextA(g_aiResponse, out.c_str());
    appendOutput(out);
    appendOutput("\nAI Agent exit=" + std::to_string(rc) + "\n");
    setStatus(rc == 0 ? "AI Agent response ready" : "AI Agent failed; check provider/key/login");
}

static void aiApply() {
    if (g_active < 0 || g_active >= (int)g_docs.size()) return;
    std::string response = cleanCodeResponse(editText(g_aiResponse));
    if (response.empty()) return;
    HWND edit = g_docs[g_active].edit;
    DWORD startDword = 0, endDword = 0;
    SendMessageA(edit, EM_GETSEL, (WPARAM)&startDword, (LPARAM)&endDword);
    std::string text = editText(edit);
    size_t start = startDword <= text.size() ? (size_t)startDword : text.size();
    size_t end = endDword <= text.size() ? (size_t)endDword : start;
    AiEditRecord rec;
    rec.doc = g_active;
    rec.start = start;
    rec.newEnd = start + response.size();
    rec.oldText = text.substr(start, end - start);
    SendMessageA(edit, EM_SETSEL, (WPARAM)start, (LPARAM)end);
    SendMessageA(edit, EM_REPLACESEL, TRUE, (LPARAM)response.c_str());
    g_aiEdits.push_back(rec);
    highlightCode(edit);
    styleRange(edit, rec.start, rec.newEnd, true);
    g_docs[g_active].dirty = true;
    updateTabTitle((size_t)g_active);
    setStatus("AI changes applied; use Reset to undo");
}

static void aiReset() {
    if (g_aiEdits.empty()) { setStatus("No AI changes to reset"); return; }
    AiEditRecord rec = g_aiEdits.back();
    g_aiEdits.pop_back();
    if (rec.doc < 0 || rec.doc >= (int)g_docs.size()) return;
    HWND edit = g_docs[rec.doc].edit;
    SendMessageA(edit, EM_SETSEL, (WPARAM)rec.start, (LPARAM)rec.newEnd);
    SendMessageA(edit, EM_REPLACESEL, TRUE, (LPARAM)rec.oldText.c_str());
    highlightCode(edit);
    styleRange(edit, rec.start, rec.start + rec.oldText.size(), false);
    g_docs[rec.doc].dirty = true;
    updateTabTitle((size_t)rec.doc);
    setStatus("AI change reset");
}

static void aiComplete() {
    if (g_active < 0 || g_active >= (int)g_docs.size()) return;
    HWND edit = g_docs[g_active].edit;
    DWORD caretDword = 0, stopDword = 0;
    SendMessageA(edit, EM_GETSEL, (WPARAM)&caretDword, (LPARAM)&stopDword);
    std::string text = editText(edit);
    size_t caret = caretDword <= text.size() ? (size_t)caretDword : text.size();
    size_t contextStart = caret > 2000 ? caret - 2000 : 0;
    std::string prompt = "Complete the following C/C++ code at the caret. Return only code.\n" +
                         text.substr(contextStart, caret - contextStart);
    int rc = 0;
    std::string out = aiRequest(prompt, true, rc);
    std::string code = cleanCodeResponse(out);
    SetWindowTextA(g_aiResponse, code.c_str());
    if (rc != 0 || code.empty()) {
        appendOutput(out);
        setStatus("AI completion failed");
        return;
    }
    AiEditRecord rec;
    rec.doc = g_active;
    rec.start = caret;
    rec.newEnd = caret + code.size();
    rec.oldText.clear();
    SendMessageA(edit, EM_SETSEL, (WPARAM)caret, (LPARAM)caret);
    SendMessageA(edit, EM_REPLACESEL, TRUE, (LPARAM)code.c_str());
    g_aiEdits.push_back(rec);
    highlightCode(edit);
    styleRange(edit, rec.start, rec.newEnd, true);
    g_docs[g_active].dirty = true;
    updateTabTitle((size_t)g_active);
    setStatus("AI completion inserted; use Reset to undo");
}

static void aiInsert() {
    aiApply();
}


static void gitStatusCommand() {
    std::string cmd = gitCommand("status --short");
    appendOutput("> " + cmd + "\n");
    std::string out;
    int rc = runProcessCapture(cmd, out);
    appendOutput(out);
    appendOutput("\ngit status exit=" + std::to_string(rc) + "\n");
}

static LRESULT CALLBACK InputWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

static std::string inputBox(const std::string& title, const std::string& label) {
    (void)label;
    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = InputWndProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(DKGRAY_BRUSH);
    wc.lpszClassName = "MyclInputBox";
    RegisterClassExA(&wc);
    RECT pr;
    GetWindowRect(g_hwnd, &pr);
    int x = pr.left + (pr.right - pr.left - 460) / 2;
    int y = pr.top + (pr.bottom - pr.top - 170) / 2;
    g_inputResult.clear();
    g_inputDone = false;
    HWND w = CreateWindowExA(WS_EX_DLGMODALFRAME, "MyclInputBox", title.c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, 460, 170, g_hwnd, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (!w) return std::string();
    g_inputWindow = w;
    ShowWindow(w, SW_SHOW);
    SetFocus(g_inputEdit);
    MSG msg;
    while (!g_inputDone && GetMessageA(&msg, nullptr, 0, 0)) {
        if (msg.hwnd == w || IsChild(w, msg.hwnd)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    DestroyWindow(w);
    g_inputWindow = nullptr;
    return g_inputResult;
}

static LRESULT CALLBACK InputWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        CreateWindowExA(0, "STATIC", "Commit message:", WS_CHILD | WS_VISIBLE | SS_LEFT,
            12, 14, 400, 22, hwnd, nullptr, nullptr, nullptr);
        g_inputEdit = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER |
            ES_AUTOHSCROLL, 12, 42, 436, 26, hwnd, nullptr, nullptr, nullptr);
        SendMessageA(g_inputEdit, WM_SETFONT, (WPARAM)g_font, TRUE);
        CreateWindowExA(0, "BUTTON", "Commit", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            292, 86, 74, 28, hwnd, (HMENU)(INT_PTR)ID_INPUT_OK, nullptr, nullptr);
        CreateWindowExA(0, "BUTTON", "Cancel", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            374, 86, 74, 28, hwnd, (HMENU)(INT_PTR)ID_INPUT_CANCEL, nullptr, nullptr);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == ID_INPUT_OK) {
            g_inputResult = editText(g_inputEdit);
            g_inputDone = true;
            return 0;
        }
        if (LOWORD(wParam) == ID_INPUT_CANCEL) { g_inputDone = true; return 0; }
        return 0;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lParam;
        if (di->CtlType == ODT_BUTTON) {
            FillRect(di->hDC, &di->rcItem, g_panelBg);
            SetTextColor(di->hDC, RGB(212, 212, 212));
            SetBkMode(di->hDC, TRANSPARENT);
            char text[80];
            GetWindowTextA(di->hwndItem, text, sizeof text);
            DrawTextA(di->hDC, text, -1, &di->rcItem,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            return TRUE;
        }
        return FALSE;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wParam, RGB(212, 212, 212));
        SetBkColor((HDC)wParam, RGB(30, 30, 30));
        return (LRESULT)g_editBg;
    case WM_CLOSE:
        g_inputDone = true;
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void gitCommitCommand() {
    if (!saveAll()) return;
    std::string message = inputBox("Git Commit", "Commit message");
    if (message.empty()) return;
    std::string addCmd = gitCommand("add -A");
    appendOutput("> " + addCmd + "\n");
    std::string out;
    runProcessCapture(addCmd, out);
    appendOutput(out);
    std::string cmd = gitCommand("commit -m " + quoteArg(oneLine(message)));
    appendOutput("> " + cmd + "\n");
    int rc = runProcessCapture(cmd, out);
    appendOutput(out);
    appendOutput("\ngit commit exit=" + std::to_string(rc) + "\n");
    setStatus(rc == 0 ? "Git commit complete" : "Git commit failed");
}

static void gitPushCommand() {
    std::string cmd = gitCommand("push");
    appendOutput("> " + cmd + "\n");
    std::string out;
    int rc = runProcessCapture(cmd, out);
    appendOutput(out);
    appendOutput("\ngit push exit=" + std::to_string(rc) + "\n");
}

static char* menuText(const char* text) {
    std::string* p = new std::string(text);
    g_menuTexts.push_back(p);
    return (char*)p->c_str();
}

static void addOwnMenuItem(HMENU menu, UINT id, const char* text) {
    MENUITEMINFOA mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    mi.fMask = MIIM_ID | MIIM_TYPE | MIIM_DATA;
    mi.fType = MFT_OWNERDRAW;
    mi.wID = id;
    mi.dwItemData = (ULONG_PTR)menuText(text);
    InsertMenuItemA(menu, GetMenuItemCount(menu), TRUE, &mi);
}

static void addStringPopup(HMENU parent, HMENU popup, UINT id, const char* text) {
    char* stored = menuText(text);
    MENUITEMINFOA mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    mi.fMask = MIIM_ID | MIIM_SUBMENU | MIIM_TYPE | MIIM_DATA;
    mi.fType = MFT_STRING;
    mi.wID = id;
    mi.hSubMenu = popup;
    mi.dwTypeData = stored;
    mi.cch = (UINT)std::strlen(stored);
    mi.dwItemData = (ULONG_PTR)stored;
    InsertMenuItemA(parent, GetMenuItemCount(parent), TRUE, &mi);
}

static HMENU createMenu() {
    HMENU menu = CreatePopupMenu();
    HMENU file = CreatePopupMenu();
    addOwnMenuItem(file, ID_NEW_PROJECT, "New Project\tCtrl+N");
    addOwnMenuItem(file, ID_NEW_SOURCE, "New Source");
    AppendMenuA(file, MF_SEPARATOR, 0, nullptr);
    addOwnMenuItem(file, ID_OPEN, "Open...\tCtrl+O");
    addOwnMenuItem(file, ID_SAVE, "Save\tCtrl+S");
    addOwnMenuItem(file, ID_SAVE_AS, "Save As...");
    addOwnMenuItem(file, ID_CLOSE, "Close Document");
    AppendMenuA(file, MF_SEPARATOR, 0, nullptr);
    addOwnMenuItem(file, ID_EXIT, "Exit");

    HMENU edit = CreatePopupMenu();
    addOwnMenuItem(edit, ID_COMPLETE, "Complete Code\tCtrl+Space");

    HMENU build = CreatePopupMenu();
    addOwnMenuItem(build, ID_BUILD, "Build\tF7");
    addOwnMenuItem(build, ID_REBUILD, "Clean");
    addOwnMenuItem(build, ID_RUN, "Run\tF5");
    addOwnMenuItem(build, ID_CHECK, "Check Driver");

    HMENU ai = CreatePopupMenu();
    addOwnMenuItem(ai, ID_AI_PROVIDER, "Switch Provider");
    addOwnMenuItem(ai, ID_AI_FOCUS_KEY, "Set API Key...");
    addOwnMenuItem(ai, ID_AI_ASK, "Ask AI Agent");
    addOwnMenuItem(ai, ID_AI_EXPLAIN, "Explain Selection");
    addOwnMenuItem(ai, ID_AI_COMPLETE, "Complete with AI");
    addOwnMenuItem(ai, ID_AI_APPLY, "Apply Response");
    addOwnMenuItem(ai, ID_AI_RESET, "Reset AI Changes");

    HMENU git = CreatePopupMenu();
    addOwnMenuItem(git, ID_GIT_STATUS, "Status");
    addOwnMenuItem(git, ID_GIT_COMMIT, "Commit...");
    addOwnMenuItem(git, ID_GIT_PUSH, "Push");

    HMENU help = CreatePopupMenu();
    addOwnMenuItem(help, ID_ABOUT, "About");

    addStringPopup(menu, file, ID_POPUP_FILE, "File");
    addStringPopup(menu, edit, ID_POPUP_EDIT, "Edit");
    addStringPopup(menu, build, ID_POPUP_BUILD, "Build");
    addStringPopup(menu, ai, ID_POPUP_AI, "AI Agent");
    addStringPopup(menu, git, ID_POPUP_GIT, "Git");
    addStringPopup(menu, help, ID_POPUP_HELP, "Help");
    return menu;
}

static HWND addButton(HWND parent, const char* text, int id, int x, int w) {
    return CreateWindowExA(0, "BUTTON", text,
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
        x, 2, w, 28, parent, (HMENU)(INT_PTR)id, nullptr, nullptr);
}

static void createToolbar(HWND parent) {
    addButton(parent, "New Project", ID_NEW_PROJECT, 4, 92);
    addButton(parent, "Open", ID_OPEN, 102, 60);
    addButton(parent, "Save", ID_SAVE, 168, 58);
    addButton(parent, "Build F7", ID_BUILD, 240, 82);
    addButton(parent, "Run F5", ID_RUN, 328, 72);
    addButton(parent, "Check .sys", ID_CHECK, 406, 92);
    addButton(parent, "AI Ask", ID_AI_ASK, 504, 68);
    addButton(parent, "Git Commit", ID_GIT_COMMIT, 578, 92);
    addButton(parent, "AI Complete", ID_AI_COMPLETE, 676, 96);
    addButton(parent, "Menu", ID_MENU, 778, 62);
}

static void layout() {
    if (!g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int w = rc.right, h = rc.bottom;
    int titlebarH = 30, toolbarH = 34, statusH = 24, outputH = 180;
    int sideW = 240, labelH = 22;
    int aiW = w >= 1100 ? 380 : 320;
    int centerW = w - sideW - aiW;
    if (centerW < 320) { aiW = 280; centerW = w - sideW - aiW; }
    if (centerW < 240) { aiW = 0; centerW = w - sideW; }
    if (g_toolbar) MoveWindow(g_toolbar, 0, titlebarH, w, toolbarH, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, ID_WIN_MIN), w - 96, 3, 30, 24, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, ID_WIN_MAX), w - 64, 3, 30, 24, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, ID_WIN_CLOSE), w - 32, 3, 30, 24, TRUE);
    MoveWindow(g_treeLabel, 0, titlebarH + toolbarH, sideW, labelH, TRUE);
    MoveWindow(g_tree, 0, titlebarH + toolbarH + labelH, sideW,
               h - titlebarH - toolbarH - statusH - labelH, TRUE);
    MoveWindow(g_tab, sideW, titlebarH + toolbarH, centerW,
               h - titlebarH - toolbarH - statusH - outputH, TRUE);
    MoveWindow(g_outputLabel, sideW, h - statusH - outputH, centerW, labelH, TRUE);
    MoveWindow(g_output, sideW, h - statusH - outputH + labelH,
               centerW, outputH - labelH, TRUE);
    if (aiW > 0) {
        ShowWindow(g_aiLabel, SW_SHOW); ShowWindow(g_aiProvider, SW_SHOW);
        ShowWindow(g_aiKeyLabel, SW_SHOW); ShowWindow(g_aiKey, SW_SHOW);
        ShowWindow(g_aiModel, SW_SHOW); ShowWindow(g_aiEndpoint, SW_SHOW);
        ShowWindow(g_aiPrompt, SW_SHOW); ShowWindow(g_aiResponse, SW_SHOW);
        ShowWindow(g_aiButtons, SW_SHOW);
        int aiTop = titlebarH + toolbarH + labelH;
        MoveWindow(g_aiLabel, w - aiW, toolbarH, aiW, labelH, TRUE);
        MoveWindow(g_aiProvider, w - aiW, aiTop, aiW, 24, TRUE);
        MoveWindow(g_aiKeyLabel, w - aiW, aiTop + 28, aiW, 16, TRUE);
        MoveWindow(g_aiKey, w - aiW, aiTop + 46, aiW, 24, TRUE);
        MoveWindow(g_aiModel, w - aiW, aiTop + 74, aiW / 2 - 2, 24, TRUE);
        MoveWindow(g_aiEndpoint, w - aiW + aiW / 2 + 2, aiTop + 74,
                   aiW / 2 - 2, 24, TRUE);
        MoveWindow(g_aiPrompt, w - aiW, aiTop + 132, aiW, 70, TRUE);
        MoveWindow(g_aiButtons, w - aiW, aiTop + 208, aiW, 30, TRUE);
        MoveWindow(g_aiResponse, w - aiW, aiTop + 242, aiW,
                   h - aiTop - 242 - statusH, TRUE);
    } else {
        ShowWindow(g_aiLabel, SW_HIDE); ShowWindow(g_aiProvider, SW_HIDE);
        ShowWindow(g_aiKeyLabel, SW_HIDE); ShowWindow(g_aiKey, SW_HIDE); ShowWindow(g_aiModel, SW_HIDE);
        ShowWindow(g_aiEndpoint, SW_HIDE); ShowWindow(g_aiPrompt, SW_HIDE);
        ShowWindow(g_aiResponse, SW_HIDE); ShowWindow(g_aiButtons, SW_HIDE);
    }
    MoveWindow(g_status, 0, h - statusH, w, statusH, TRUE);
    for (size_t i = 0; i < g_docs.size(); ++i) {
        RECT tr;
        GetClientRect(g_tab, &tr);
        TabCtrl_AdjustRect(g_tab, FALSE, &tr);
        MoveWindow(g_docs[i].edit, tr.left, tr.top,
                   tr.right - tr.left, tr.bottom - tr.top, TRUE);
    }
}

static LRESULT CALLBACK ButtonBarProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_COMMAND && g_hwnd) {
        SendMessageA(g_hwnd, WM_COMMAND, wParam, lParam);
        return 0;
    }
    if (msg == WM_DRAWITEM) {
        DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lParam;
        if (di && di->CtlType == ODT_BUTTON) {
            bool selected = (di->itemState & ODS_SELECTED) != 0;
            FillRect(di->hDC, &di->rcItem, selected ? g_accentBg : g_panelBg);
            SetTextColor(di->hDC, RGB(212, 212, 212));
            SetBkMode(di->hDC, TRANSPARENT);
            char text[260];
            GetWindowTextA(di->hwndItem, text, sizeof text);
            DrawTextA(di->hDC, text, -1, &di->rcItem,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            return TRUE;
        }
    }
    if (msg == WM_ERASEBKGND) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wParam, &rc, g_panelBg);
        return 1;
    }
    WNDPROC old = (WNDPROC)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    return old ? CallWindowProcA(old, hwnd, msg, wParam, lParam)
               : DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void subclassButtonBar(HWND bar, WNDPROC& oldProc) {
    if (!bar) return;
    oldProc = (WNDPROC)SetWindowLongPtrA(bar, GWLP_WNDPROC, (LONG_PTR)ButtonBarProc);
    SetWindowLongPtrA(bar, GWLP_USERDATA, (LONG_PTR)oldProc);
}

static LRESULT CALLBACK TabProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_CTLCOLORSCROLLBAR) {
        SetBkColor((HDC)wParam, RGB(37, 37, 38));
        return (LRESULT)g_panelBg;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        FillRect(dc, &ps.rcPaint, g_panelBg);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(212, 212, 212));
        int count = TabCtrl_GetItemCount(hwnd);
        int selected = TabCtrl_GetCurSel(hwnd);
        for (int i = 0; i < count; ++i) {
            RECT itemRect;
            if (!TabCtrl_GetItemRect(hwnd, i, &itemRect)) continue;
            FillRect(dc, &itemRect, i == selected ? g_accentBg : g_panelBg);
            TCITEMA item;
            char text[260];
            memset(&item, 0, sizeof item);
            memset(text, 0, sizeof text);
            item.mask = TCIF_TEXT;
            item.pszText = text;
            item.cchTextMax = sizeof text;
            if (TabCtrl_GetItem(hwnd, i, &item))
                DrawTextA(dc, text, -1, &itemRect,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    WNDPROC old = (WNDPROC)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    return old ? CallWindowProcA(old, hwnd, msg, wParam, lParam)
               : DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void subclassTab(HWND tab) {
    if (!tab) return;
    g_tabOldProc = (WNDPROC)SetWindowLongPtrA(tab, GWLP_WNDPROC, (LONG_PTR)TabProc);
    SetWindowLongPtrA(tab, GWLP_USERDATA, (LONG_PTR)g_tabOldProc);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        g_hwnd = hwnd;
        g_font = CreateFontA(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH, "Consolas");
        g_editBg = CreateSolidBrush(RGB(30, 30, 30));
        g_panelBg = CreateSolidBrush(RGB(37, 37, 38));
        g_accentBg = CreateSolidBrush(RGB(0, 122, 204));
        {
            g_oldScrollbarColor = GetSysColor(COLOR_SCROLLBAR);
            int scrollbarIndex = COLOR_SCROLLBAR;
            COLORREF scrollbarDark = RGB(37, 37, 38);
            SetSysColors(1, &scrollbarIndex, &scrollbarDark);
        }
        g_mainMenu = createMenu();
        {
            ACCEL accels[] = {
                { FCONTROL, 'N', ID_NEW_PROJECT },
                { FCONTROL, 'O', ID_OPEN },
                { FCONTROL, 'S', ID_SAVE },
                { 0, VK_F5, ID_RUN },
                { 0, VK_F7, ID_BUILD },
                { FCONTROL, 'K', ID_AI_ASK },
                { FCONTROL, VK_SPACE, ID_COMPLETE }
            };
            g_accel = CreateAcceleratorTableA(accels, sizeof accels / sizeof accels[0]);
        }
        g_toolbar = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE,
            0, 0, 100, 34, hwnd, nullptr, nullptr, nullptr);
        addButton(hwnd, "-", ID_WIN_MIN, 0, 30);
        addButton(hwnd, "[ ]", ID_WIN_MAX, 0, 30);
        addButton(hwnd, "X", ID_WIN_CLOSE, 0, 30);
        createToolbar(g_toolbar);
        subclassButtonBar(g_toolbar, g_toolbarOldProc);
        g_acList = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "LISTBOX", "",
            WS_POPUP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_HASSTRINGS,
            0, 0, 260, 100, hwnd, (HMENU)(INT_PTR)ID_AC_LIST, nullptr, nullptr);
        SendMessageA(g_acList, WM_SETFONT, (WPARAM)g_font, TRUE);
        ShowWindow(g_acList, SW_HIDE);
        g_treeLabel = CreateWindowExA(0, "STATIC", " Solution Explorer",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 100, 20, hwnd, nullptr, nullptr, nullptr);
        g_outputLabel = CreateWindowExA(0, "STATIC", " Output",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 100, 20, hwnd, nullptr, nullptr, nullptr);
        g_tree = CreateWindowExA(0, WC_TREEVIEWA, "",
            WS_CHILD | WS_VISIBLE | TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS |
            TVS_SHOWSELALWAYS | WS_BORDER, 0, 0, 100, 100, hwnd,
            (HMENU)(INT_PTR)ID_TREE, nullptr, nullptr);
        g_tab = CreateWindowExA(0, WC_TABCONTROLA, "",
            WS_CHILD | WS_VISIBLE | TCS_TABS | TCS_SINGLELINE, 0, 0, 100, 100,
            hwnd, (HMENU)(INT_PTR)ID_TAB, nullptr, nullptr);
        subclassTab(g_tab);
        g_output = CreateWindowExA(0, "EDIT", "",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL |
            ES_WANTRETURN, 0, 0, 100, 100, hwnd,
            (HMENU)(INT_PTR)ID_OUTPUT, nullptr, nullptr);
        g_aiLabel = CreateWindowExA(0, "STATIC", " AI Agent",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 100, 20, hwnd, nullptr, nullptr, nullptr);
        g_aiProvider = CreateWindowExA(0, "BUTTON", "Provider: GitHub Copilot CLI",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 100, 24, hwnd, (HMENU)(INT_PTR)ID_AI_PROVIDER, nullptr, nullptr);
        g_aiKeyLabel = CreateWindowExA(0, "STATIC", "API Key:",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 100, 16, hwnd,
            (HMENU)(INT_PTR)ID_AI_KEY_LABEL, nullptr, nullptr);
        g_aiKey = CreateWindowExA(0, "EDIT", "",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL,
            0, 0, 100, 24, hwnd, (HMENU)(INT_PTR)ID_AI_KEY, nullptr, nullptr);
        g_aiModel = CreateWindowExA(0, "EDIT", "gpt-4o-mini",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 100, 24, hwnd, (HMENU)(INT_PTR)ID_AI_MODEL, nullptr, nullptr);
        g_aiEndpoint = CreateWindowExA(0, "EDIT", "https://api.openai.com/v1/chat/completions",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 100, 24, hwnd, (HMENU)(INT_PTR)ID_AI_ENDPOINT, nullptr, nullptr);
        g_aiPrompt = CreateWindowExA(0, "EDIT", "",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL |
            ES_WANTRETURN, 0, 0, 100, 96, hwnd,
            (HMENU)(INT_PTR)ID_AI_PROMPT, nullptr, nullptr);
        g_aiResponse = CreateWindowExA(0, "EDIT", "",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
            ES_AUTOVSCROLL, 0, 0, 100, 100, hwnd,
            (HMENU)(INT_PTR)ID_AI_RESPONSE, nullptr, nullptr);
        g_aiButtons = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE,
            0, 0, 100, 30, hwnd, nullptr, nullptr, nullptr);
        addButton(g_aiButtons, "Ask", ID_AI_ASK, 4, 62);
        addButton(g_aiButtons, "Explain", ID_AI_EXPLAIN, 70, 70);
        addButton(g_aiButtons, "Apply", ID_AI_APPLY, 144, 62);
        addButton(g_aiButtons, "Reset", ID_AI_RESET, 210, 62);
        addButton(g_aiButtons, "Key", ID_AI_FOCUS_KEY, 276, 58);
        subclassButtonBar(g_aiButtons, g_aiButtonsOldProc);
        g_status = CreateWindowExA(0, "STATIC", "Ready",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 100, 24, hwnd,
            nullptr, nullptr, nullptr);
        SetWindowTheme(g_tree, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_tab, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_output, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_aiPrompt, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_aiResponse, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_aiKey, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_aiModel, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_aiEndpoint, L"DarkMode_Explorer", L"");
        SetWindowTheme(g_acList, L"DarkMode_Explorer", L"");
        SendMessageA(g_tree, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_tab, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_output, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiProvider, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiKeyLabel, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiKey, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiModel, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiEndpoint, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiPrompt, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiResponse, WM_SETFONT, (WPARAM)g_font, TRUE);
        SetWindowTextA(g_aiPrompt, kAiPromptPlaceholder);
        g_aiPromptPlaceholder = true;
        TreeView_SetBkColor(g_tree, RGB(37, 37, 38));
        TreeView_SetTextColor(g_tree, RGB(212, 212, 212));
        SendMessageA(g_treeLabel, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_outputLabel, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_aiLabel, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_status, WM_SETFONT, (WPARAM)g_font, TRUE);
        detectRoot();
        refreshTree();
        setStatus("Ready - " + g_cl);
        layout();
        return 0;
    case WM_SIZE:
        layout();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wParam) == ID_AC_LIST && HIWORD(wParam) == LBN_DBLCLK) {
            acceptCompletion((int)SendMessageA(g_acList, LB_GETCURSEL, 0, 0));
            return 0;
        }
        switch (LOWORD(wParam)) {
        case ID_NEW_PROJECT: newProject(); break;
        case ID_NEW_SOURCE: newSource(); break;
        case ID_OPEN: openCommand(); break;
        case ID_SAVE:
            if (g_active >= 0) saveDoc((size_t)g_active);
            break;
        case ID_SAVE_AS: saveAsCommand(); break;
        case ID_CLOSE: closeCommand(); break;
        case ID_EXIT: DestroyWindow(hwnd); break;
        case ID_BUILD: buildCommand(false); break;
        case ID_REBUILD: buildCommand(true); break;
        case ID_RUN: runCommand(); break;
        case ID_CHECK: checkCommand(); break;
        case ID_AI_ASK: aiAsk(false); break;
        case ID_AI_EXPLAIN: aiAsk(true); break;
        case ID_AI_INSERT: aiInsert(); break;
        case ID_AI_APPLY: aiApply(); break;
        case ID_AI_COMPLETE: aiComplete(); break;
        case ID_AI_RESET: aiReset(); break;
        case ID_AI_FOCUS_KEY:
            if (g_aiKey) {
                ShowWindow(g_aiKey, SW_SHOW);
                SetFocus(g_aiKey);
                SendMessageA(g_aiKey, EM_SETSEL, 0, -1);
                setStatus("Type the API key in the API Key field");
            }
            break;
        case ID_AI_PROVIDER:
            g_aiProviderMode = (g_aiProviderMode + 1) % 4;
            applyProviderPreset();
            setStatus(std::string("AI provider: ") + aiProviderName(aiProviderIndex()));
            break;
        case ID_GIT_STATUS: gitStatusCommand(); break;
        case ID_GIT_COMMIT: gitCommitCommand(); break;
        case ID_GIT_PUSH: gitPushCommand(); break;
        case ID_COMPLETE:
            if (g_active >= 0) updateCompletion(g_docs[g_active].edit);
            break;
        case ID_MENU: {
            HWND menuButton = GetDlgItem(g_toolbar, ID_MENU);
            RECT rc;
            if (menuButton && GetWindowRect(menuButton, &rc)) {
                POINT p = { rc.left, rc.bottom };
                UINT cmd = TrackPopupMenu(g_mainMenu, TPM_LEFTALIGN | TPM_TOPALIGN |
                    TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, nullptr);
                if (cmd) SendMessageA(hwnd, WM_COMMAND, cmd, 0);
            }
            break;
        }
        case ID_WIN_MIN: ShowWindow(hwnd, SW_MINIMIZE); break;
        case ID_WIN_MAX:
            if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            else ShowWindow(hwnd, SW_MAXIMIZE);
            break;
        case ID_WIN_CLOSE: DestroyWindow(hwnd); break;
        case ID_ABOUT:
            MessageBoxA(hwnd, "mycl devenv\nOffline Visual Studio-style IDE\nPure Win32/C++",
                        "About", MB_ICONINFORMATION);
            break;
        default:
            if (HIWORD(wParam) == EN_SETFOCUS && (HWND)lParam == g_aiPrompt) {
                if (g_aiPromptPlaceholder) {
                    g_aiPromptPlaceholder = false;
                    SetWindowTextA(g_aiPrompt, "");
                }
                return 0;
            }
            if (HIWORD(wParam) == EN_CHANGE && (HWND)lParam == g_aiPrompt) {
                std::string text = editText(g_aiPrompt);
                if (g_aiPromptPlaceholder) {
                    if (text != kAiPromptPlaceholder) {
                        g_aiPromptPlaceholder = false;
                        if (text.find(kAiPromptPlaceholder) == 0) {
                            std::string rest = text.substr(std::strlen(kAiPromptPlaceholder));
                            SetWindowTextA(g_aiPrompt, rest.c_str());
                            SendMessageA(g_aiPrompt, EM_SETSEL, (WPARAM)rest.size(), (LPARAM)rest.size());
                        }
                    }
                } else if (text.empty()) {
                    g_aiPromptPlaceholder = true;
                    SetWindowTextA(g_aiPrompt, kAiPromptPlaceholder);
                    SendMessageA(g_aiPrompt, EM_SETSEL, 0, 0);
                }
                return 0;
            }
            if (HIWORD(wParam) == EN_CHANGE) {
                HWND edit = (HWND)lParam;
                for (size_t i = 0; i < g_docs.size(); ++i) {
                    if (g_docs[i].edit == edit && !g_docs[i].loading) {
                        if (!g_docs[i].dirty) {
                            g_docs[i].dirty = true;
                            updateTabTitle(i);
                        }
                        highlightCode(edit);
                        break;
                    }
                }
            }
            break;
        }
        return 0;
    case WM_NOTIFY: {
        NMHDR* hdr = (NMHDR*)lParam;
        if (hdr->code == NM_CUSTOMDRAW && hdr->hwndFrom == g_tab) {
            NMCUSTOMDRAW* cd = (NMCUSTOMDRAW*)lParam;
            if (cd->dwDrawStage == CDDS_PREPAINT) {
                FillRect(cd->hdc, &cd->rc, g_panelBg);
                SetBkMode(cd->hdc, TRANSPARENT);
                SetTextColor(cd->hdc, RGB(212, 212, 212));
                int count = TabCtrl_GetItemCount(g_tab);
                int selected = TabCtrl_GetCurSel(g_tab);
                for (int i = 0; i < count; ++i) {
                    RECT itemRect;
                    if (!TabCtrl_GetItemRect(g_tab, i, &itemRect)) continue;
                    bool active = i == selected;
                    FillRect(cd->hdc, &itemRect, active ? g_accentBg : g_panelBg);
                    TCITEMA item;
                    char text[260];
                    memset(&item, 0, sizeof item);
                    memset(text, 0, sizeof text);
                    item.mask = TCIF_TEXT;
                    item.pszText = text;
                    item.cchTextMax = sizeof text;
                    if (TabCtrl_GetItem(g_tab, i, &item))
                        DrawTextA(cd->hdc, text, -1, &itemRect,
                                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                }
                return CDRF_SKIPDEFAULT;
            }
        }
        if (hdr->code == TCN_SELCHANGE && hdr->hwndFrom == g_tab) {
            int i = TabCtrl_GetCurSel(g_tab);
            for (size_t k = 0; k < g_docs.size(); ++k)
                if (g_docs[k].tab == i) { activateDoc((int)k); break; }
        }
        if (hdr->code == NM_DBLCLK && hdr->hwndFrom == g_tree) {
            NMITEMACTIVATE* ia = (NMITEMACTIVATE*)lParam;
            if (ia->lParam > 0 && (size_t)ia->lParam <= g_treePaths.size())
                openFile(g_treePaths[(size_t)ia->lParam - 1]);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        RECT bar = { 0, 0, rc.right, 30 };
        FillRect(dc, &bar, g_panelBg);
        if (g_appIcon) DrawIconEx(dc, 8, 7, g_appIcon, 16, 16, 0, nullptr, DI_NORMAL);
        char title[260];
        GetWindowTextA(hwnd, title, sizeof title);
        RECT textRect = { 32, 0, rc.right - 110, 30 };
        SetTextColor(dc, RGB(212, 212, 212));
        SetBkMode(dc, TRANSPARENT);
        DrawTextA(dc, title, -1, &textRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT border = rc;
        FrameRect(dc, &border, g_accentBg);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_NCHITTEST: {
        POINT pt = { LOWORD(lParam), HIWORD(lParam) };
        ScreenToClient(hwnd, &pt);
        if (pt.y >= 0 && pt.y < 30) return HTCAPTION;
        break;
    }
    case WM_NCLBUTTONDBLCLK:
        if (wParam == HTCAPTION) {
            if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            else ShowWindow(hwnd, SW_MAXIMIZE);
            return 0;
        }
        break;
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)lParam;
        if (mi->CtlType == ODT_MENU) {
            mi->itemWidth = 120;
            mi->itemHeight = 24;
            if (mi->itemData) {
                HDC dc = GetDC(nullptr);
                SIZE sz;
                std::string text((char*)mi->itemData);
                std::string clean = text;
                size_t tab = clean.find('\t');
                if (tab != std::string::npos) clean = clean.substr(0, tab);
                GetTextExtentPoint32A(dc, clean.c_str(), (int)clean.size(), &sz);
                ReleaseDC(nullptr, dc);
                if (sz.cx + 32 > mi->itemWidth) mi->itemWidth = sz.cx + 32;
                mi->itemHeight = sz.cy + 8;
            }
        }
        return TRUE;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lParam;
        if (di->CtlType == ODT_MENU) {
            bool selected = (di->itemState & ODS_SELECTED) != 0;
            FillRect(di->hDC, &di->rcItem, selected ? g_accentBg : g_panelBg);
            SetTextColor(di->hDC, RGB(212, 212, 212));
            SetBkMode(di->hDC, TRANSPARENT);
            std::string text;
            if (di->itemData) text = (char*)di->itemData;
            else {
                char buf[260];
                GetMenuStringA((HMENU)di->hwndItem, di->itemID, buf, sizeof buf, MF_BYCOMMAND);
                text = buf;
            }
            RECT rc = di->rcItem;
            rc.left += 8;
            DrawTextA(di->hDC, text.c_str(), -1, &rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_EXPANDTABS);
            return TRUE;
        }
        if (di->CtlType == ODT_BUTTON) {
            bool selected = (di->itemState & ODS_SELECTED) != 0;
            FillRect(di->hDC, &di->rcItem, selected ? g_accentBg : g_panelBg);
            SetTextColor(di->hDC, RGB(212, 212, 212));
            SetBkMode(di->hDC, TRANSPARENT);
            char text[260];
            GetWindowTextA(di->hwndItem, text, sizeof text);
            DrawTextA(di->hDC, text, -1, &di->rcItem,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            return TRUE;
        }
        return FALSE;
    }
    case WM_CTLCOLORSCROLLBAR:
        SetBkColor((HDC)wParam, RGB(37, 37, 38));
        return (LRESULT)g_panelBg;
    case WM_CTLCOLORLISTBOX:
        if ((HWND)lParam == g_acList)
            SetTextColor((HDC)wParam, RGB(150, 150, 150));
        else
            SetTextColor((HDC)wParam, RGB(212, 212, 212));
        SetBkColor((HDC)wParam, RGB(30, 30, 30));
        return (LRESULT)g_editBg;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, RGB(212, 212, 212));
        SetBkColor(hdc, RGB(30, 30, 30));
        return (LRESULT)g_editBg;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wParam, &rc, g_panelBg);
        return 1;
    }
    case WM_DESTROY:
        {
            int scrollbarIndex = COLOR_SCROLLBAR;
            SetSysColors(1, &scrollbarIndex, &g_oldScrollbarColor);
        }
        if (g_mainMenu) DestroyMenu(g_mainMenu);
        if (g_accel) DestroyAcceleratorTable(g_accel);
        if (g_font) DeleteObject(g_font);
        if (g_editBg) DeleteObject(g_editBg);
        if (g_panelBg) DeleteObject(g_panelBg);
        if (g_accentBg) DeleteObject(g_accentBg);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static int selfTest() {
    Project p;
    p.dir = "C:\\demo";
    p.file = "C:\\demo\\demo.myclproj";
    std::string text =
        "[myclproj]\nname=demo\ntype=exe\noutput=demo.exe\nsource=main.cpp\n";
    if (!parseProjectContent(text, p, true)) return 1;
    if (p.name != "demo" || p.driver || p.sources.size() != 1) return 2;
    if (p.sources[0] != "C:\\demo\\main.cpp") return 3;
    std::string cmd = buildCommand(p, "C:\\cl\\cl.exe");
    if (cmd.find("/Fe:") == std::string::npos || cmd.find("main.cpp") == std::string::npos) return 4;
    Project d;
    d.dir = "C:\\drv";
    d.name = "drv";
    d.driver = true;
    d.output = "C:\\drv\\drv.sys";
    d.sources.push_back("C:\\drv\\drv.c");
    std::string dcmd = buildCommand(d, "C:\\cl\\cl.exe");
    if (dcmd.find("/kernel") == std::string::npos || dcmd.find("/subsystem:native") == std::string::npos) return 5;
    std::string ask = copilotCommand("explain this", true);
    if (ask.find("gh copilot explain") != 0) return 6;
    std::string gs = gitCommand("status --short");
    if (gs.find("git -C ") != 0 || gs.find("status --short") == std::string::npos) return 7;
    std::string q = quoteArg("a \"quote\"");
    if (q.find("\"") == std::string::npos) return 8;
    std::vector<std::string> candidates =
        completionCandidates("int main(){ std::string s; static int value; }", "st", false);
    bool hasStatic = false, hasString = false;
    for (const auto& item : candidates) {
        if (item == "static") hasStatic = true;
        if (item == "string") hasString = true;
    }
    if (!hasStatic || !hasString) return 9;
    char open = 0, close = 0;
    if (!autoPair('(', open, close) || open != '(' || close != ')') return 10;
    if (templateCount() < 7) return 11;
    Project console;
    console.dir = "C:////demo";
    console.file = "C:////demo////demo.myclproj";
    console.name = "demo";
    console.kind = "dll";
    console.output = "C:////demo////demo.dll";
    if (projectContent(console).find("type=dll") == std::string::npos) return 12;
    Project lib;
    lib.dir = "C:////demo";
    lib.kind = "lib";
    lib.output = "C:////demo////demo.lib";
    lib.sources.push_back("C:////demo////demo.cpp");
    if (libraryCommand(lib).find("lib.exe") == std::string::npos) return 13;
    Project win;
    win.dir = "C:////ui";
    win.kind = "win";
    win.output = "C:////ui////ui.exe";
    win.sources.push_back("C:////ui////main.cpp");
    win.resources.push_back("C:////ui////ui.rc");
    std::string wcmd = winLinkCommand(win);
    if (wcmd.find("-msvc-full") == std::string::npos ||
        wcmd.find("/SUBSYSTEM:WINDOWS") == std::string::npos ||
        wcmd.find("user32.lib") == std::string::npos ||
        wcmd.find(".res") == std::string::npos) return 18;
    if (templateOutputName("ui", "win") != "ui.exe") return 19;
    std::vector<std::string> ac = completionCandidates("int main(){ return 0; }", "in", false);
    bool hasAi = false;
    for (const auto& item : ac) if (item == "AI Complete...") hasAi = true;
    if (!hasAi) return 14;
    std::string enc = jsonEscape("a\"b\n");
    if (enc.find("\\\"") == std::string::npos || enc.find("\\n") == std::string::npos) return 15;
    std::string j = "{\"choices\":[{\"message\":{\"content\":\"hello\\nworld\"}}]}";
    std::string content = jsonStringField(j, "content");
    if (content != "hello\nworld") return 16;
    std::string cleaned = cleanCodeResponse("```cpp\nint x = 1;\n```");
    if (cleaned != "int x = 1;") return 17;
    if (std::string(aiDefaultEndpoint(2)).find("bigmodel.cn") == std::string::npos) return 20;
    if (std::string(aiDefaultEndpoint(3)).find("moonshot.cn") == std::string::npos) return 21;
    if (std::string(aiDefaultModel(2)) != "glm-5.4") return 22;
    if (std::string(aiDefaultModel(3)) != "kimi-k3.1-pro") return 23;
    if (std::string(kAiPromptPlaceholder).empty()) return 24;
    std::printf("mycl devenv selftest OK\n");
    return 0;
}

static BOOL CALLBACK allowDarkChild(HWND hwnd, LPARAM) {
    if (g_allowDarkForWindow) g_allowDarkForWindow(hwnd, true);
    return TRUE;
}

static void enableSystemDarkMode(HWND hwnd) {
    g_uxtheme = LoadLibraryA("uxtheme.dll");
    if (!g_uxtheme) return;
    g_allowDarkForWindow = (AllowDarkModeForWindowFn)
        GetProcAddress(g_uxtheme, MAKEINTRESOURCEA(133));
    g_setPreferredAppMode = (SetPreferredAppModeFn)
        GetProcAddress(g_uxtheme, MAKEINTRESOURCEA(135));
    g_flushMenuThemes = (FlushMenuThemesFn)
        GetProcAddress(g_uxtheme, MAKEINTRESOURCEA(136));
    // 1 = AllowDark, 2 = ForceDark.
    if (g_setPreferredAppMode) g_setPreferredAppMode(2);
    if (g_allowDarkForWindow) {
        g_allowDarkForWindow(hwnd, true);
        EnumChildWindows(hwnd, allowDarkChild, 0);
    }
    if (g_flushMenuThemes) g_flushMenuThemes();
}

static HICON loadAppIcon(int width, int height) {
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir = pathDir(exe);
    std::vector<std::string> candidates;
    candidates.push_back(dir);
    candidates.push_back(pathDir(dir));
    candidates.push_back(pathDir(pathDir(dir)));
    for (const auto& candidate : candidates) {
        std::string path = joinPath(candidate, "icons\\VS1.ico");
        if (!fileExists(path)) continue;
        HICON icon = (HICON)LoadImageA(nullptr, path.c_str(), IMAGE_ICON,
                                       width, height, LR_LOADFROMFILE);
        if (icon) return icon;
    }
    return LoadIcon(nullptr, IDI_APPLICATION);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int cmdShow) {
    if (__argc >= 2 && std::strcmp(__argv[1], "--selftest") == 0)
        return selfTest();
    g_appIcon = loadAppIcon(0, 0);
    g_appIconSmall = loadAppIcon(16, 16);
    g_richEd = LoadLibraryA("riched20.dll");
    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof icc;
    icc.dwICC = ICC_TAB_CLASSES | ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);
    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = g_appIcon;
    wc.hIconSm = g_appIconSmall ? g_appIconSmall : g_appIcon;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = kClassName;
    RegisterClassExA(&wc);
    HWND hwnd = CreateWindowExA(0, kClassName, "mycl devenv - Visual Studio-style IDE",
        WS_POPUP | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        1200, 760, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 2;
    if (g_appIcon) {
        SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM)g_appIcon);
        SendMessageA(hwnd, WM_SETICON, ICON_SMALL,
                     (LPARAM)(g_appIconSmall ? g_appIconSmall : g_appIcon));
    }
    enableSystemDarkMode(hwnd);
    ShowWindow(hwnd, cmdShow);
    UpdateWindow(hwnd);
    {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof dark);
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof dark);
        COLORREF caption = RGB(37, 37, 38);
        COLORREF captionText = RGB(212, 212, 212);
        DwmSetWindowAttribute(hwnd, 35, &caption, sizeof caption);
        DwmSetWindowAttribute(hwnd, 36, &captionText, sizeof captionText);
    }
    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0)) {
        if (!TranslateAcceleratorA(hwnd, g_accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    return (int)msg.wParam;
}
