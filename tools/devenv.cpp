// devenv.cpp - offline Visual Studio-style desktop IDE for mycl.
// Pure Win32/C++, no Qt/WPF. Builds through toolchain/msvc-compat/cl.exe.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")

struct Project {
    std::string file;
    std::string dir;
    std::string name;
    std::string output;
    bool driver = false;
    std::vector<std::string> sources;
};

struct Doc {
    std::string path;
    std::string title;
    HWND edit = nullptr;
    int tab = -1;
    bool dirty = false;
    bool loading = false;
};

static const char* kClassName = "MyclDevenvWindow";
static const int ID_TAB = 10;
static const int ID_TREE = 11;
static const int ID_OUTPUT = 12;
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
static const int ID_EDIT_BASE = 1000;

static HWND g_hwnd = nullptr;
static HWND g_tab = nullptr;
static HWND g_tree = nullptr;
static HWND g_output = nullptr;
static HWND g_status = nullptr;
static HWND g_treeLabel = nullptr;
static HWND g_outputLabel = nullptr;
static HWND g_toolbar = nullptr;
static HFONT g_font = nullptr;
static HBRUSH g_editBg = nullptr;
static HBRUSH g_panelBg = nullptr;
static HACCEL g_accel = nullptr;
static Project g_project;
static std::vector<Doc> g_docs;
static std::vector<std::string> g_treePaths;
static int g_active = -1;
static std::string g_repo;
static std::string g_cl;
static std::string g_dumpbin;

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
    p.driver = false;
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
        else if (key == "type") p.driver = lower(value) == "sys" || lower(value) == "driver";
        else if (key == "output") p.output = resolve && !value.empty() && value[1] != ':' ? joinPath(p.dir, value) : value;
        else if (key == "source") {
            std::string src = resolve && !value.empty() && value[1] != ':' ? joinPath(p.dir, value) : value;
            if (!src.empty()) p.sources.push_back(src);
        }
    }
    if (p.name.empty()) p.name = baseName(p.file);
    if (p.output.empty()) {
        std::string stem = p.name;
        size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        p.output = joinPath(p.dir, stem + (p.driver ? ".sys" : ".exe"));
    }
    return true;
}

static std::string projectContent(const Project& p) {
    std::string s = "[myclproj]\n";
    s += "name=" + p.name + "\n";
    s += "type=" + std::string(p.driver ? "sys" : "exe") + "\n";
    s += "output=" + relativePath(p.dir, p.output) + "\n";
    for (const auto& src : p.sources)
        s += "source=" + relativePath(p.dir, src) + "\n";
    return s;
}

static std::string quoteArg(const std::string& s) {
    return "\"" + s + "\"";
}

static std::string buildCommand(const Project& p, const std::string& cl) {
    std::string cmd = quoteArg(cl) + " /nologo ";
    if (p.driver) cmd += "/kernel /wdm /gs /seh ";
    else cmd += "/std:c++17 /EHsc /O2 ";
    for (const auto& src : p.sources) cmd += quoteArg(src) + " ";
    if (p.driver) cmd += "/link /subsystem:native /out:" + quoteArg(p.output);
    else cmd += "/Fe:" + quoteArg(p.output);
    return cmd;
}

static void setStatus(const std::string& text) {
    if (g_status) SendMessageA(g_status, SB_SETTEXTA, 0, (LPARAM)text.c_str());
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
    doc.edit = CreateWindowExA(0, "EDIT", "",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL |
        WS_VSCROLL | WS_HSCROLL | ES_WANTRETURN,
        0, 0, 100, 100, g_tab, (HMENU)(INT_PTR)(ID_EDIT_BASE + (int)g_docs.size()),
        nullptr, nullptr);
    SendMessageA(doc.edit, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageA(doc.edit, EM_LIMITTEXT, 4 * 1024 * 1024, 0);
    std::string text;
    if (!path.empty() && readAll(path, text)) {
        doc.loading = true;
        SetWindowTextA(doc.edit, text.c_str());
        doc.loading = false;
    }
    doc.tab = (int)g_docs.size();
    TCITEMA item;
    memset(&item, 0, sizeof item);
    item.mask = TCIF_TEXT | TCIF_PARAM;
    item.pszText = (LPSTR)doc.title.c_str();
    item.lParam = (LPARAM)doc.tab;
    TabCtrl_InsertItem(g_tab, doc.tab, &item);
    g_docs.push_back(doc);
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

static std::string chooseFile(bool save, const char* title, const char* filter,
                              const char* defExt) {
    char file[MAX_PATH];
    file[0] = 0;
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

static void newProject() {
    std::string path = chooseFile(true, "New mycl project",
        "mycl project (*.myclproj)\0*.myclproj\0All files (*.*)\0*.*\0\0", "myclproj");
    if (path.empty()) return;
    if (!endsWith(path, ".myclproj")) path += ".myclproj";
    std::string dir = pathDir(path);
    std::string stem = baseName(path);
    size_t dot = stem.find_last_of('.');
    if (dot != std::string::npos) stem = stem.substr(0, dot);
    std::string source = joinPath(dir, stem + ".cpp");
    std::string code =
        "#include <cstdio>\n\n"
        "int main() {\n"
        "    std::printf(\"Hello from mycl devenv\\n\");\n"
        "    return 0;\n"
        "}\n";
    if (!fileExists(source)) writeAll(source, code);
    Project p;
    p.file = path;
    p.dir = dir;
    p.name = stem;
    p.driver = false;
    p.output = joinPath(dir, stem + ".exe");
    p.sources.push_back(source);
    writeAll(path, projectContent(p));
    g_project = p;
    refreshTree();
    openFile(source);
    setStatus("Created project " + p.name);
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
    std::string cmd = buildCommand(g_project, g_cl);
    appendOutput("> " + cmd + "\n");
    std::string out;
    int rc = runProcessCapture(cmd, out);
    appendOutput(out);
    char msg[256];
    _snprintf_s(msg, sizeof msg, _TRUNCATE, "Build exit=%d", rc);
    setStatus(msg);
    appendOutput(std::string("Build exit=") + std::to_string(rc) + "\n");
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

static HMENU createMenu() {
    HMENU menu = CreateMenu();
    HMENU file = CreatePopupMenu();
    AppendMenuA(file, MF_STRING, ID_NEW_PROJECT, "New Project\tCtrl+N");
    AppendMenuA(file, MF_STRING, ID_NEW_SOURCE, "New Source");
    AppendMenuA(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(file, MF_STRING, ID_OPEN, "Open...\tCtrl+O");
    AppendMenuA(file, MF_STRING, ID_SAVE, "Save\tCtrl+S");
    AppendMenuA(file, MF_STRING, ID_SAVE_AS, "Save As...");
    AppendMenuA(file, MF_STRING, ID_CLOSE, "Close Document");
    AppendMenuA(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(file, MF_STRING, ID_EXIT, "Exit");
    HMENU build = CreatePopupMenu();
    AppendMenuA(build, MF_STRING, ID_BUILD, "Build\tF7");
    AppendMenuA(build, MF_STRING, ID_REBUILD, "Clean");
    AppendMenuA(build, MF_STRING, ID_RUN, "Run\tF5");
    AppendMenuA(build, MF_STRING, ID_CHECK, "Check Driver");
    HMENU help = CreatePopupMenu();
    AppendMenuA(help, MF_STRING, ID_ABOUT, "About");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR)file, "File");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR)build, "Build");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR)help, "Help");
    return menu;
}

static HWND addButton(HWND parent, const char* text, int id, int x, int w) {
    return CreateWindowExA(0, "BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                           x, 2, w, 28, parent, (HMENU)(INT_PTR)id, nullptr, nullptr);
}

static void createToolbar(HWND parent) {
    addButton(parent, "New Project", ID_NEW_PROJECT, 4, 92);
    addButton(parent, "Open", ID_OPEN, 102, 60);
    addButton(parent, "Save", ID_SAVE, 168, 58);
    addButton(parent, "Build F7", ID_BUILD, 240, 82);
    addButton(parent, "Run F5", ID_RUN, 328, 72);
    addButton(parent, "Check .sys", ID_CHECK, 406, 92);
}

static void layout() {
    if (!g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int w = rc.right, h = rc.bottom;
    int toolbarH = 34, statusH = 24, outputH = 180, sideW = 240, labelH = 22;
    if (g_toolbar) MoveWindow(g_toolbar, 0, 0, w, toolbarH, TRUE);
    MoveWindow(g_treeLabel, 0, toolbarH, sideW, labelH, TRUE);
    MoveWindow(g_tree, 0, toolbarH + labelH, sideW, h - toolbarH - statusH - labelH, TRUE);
    MoveWindow(g_tab, sideW, toolbarH, w - sideW, h - toolbarH - statusH - outputH, TRUE);
    MoveWindow(g_outputLabel, sideW, h - statusH - outputH, w - sideW, labelH, TRUE);
    MoveWindow(g_output, sideW, h - statusH - outputH + labelH,
               w - sideW, outputH - labelH, TRUE);
    MoveWindow(g_status, 0, h - statusH, w, statusH, TRUE);
    for (size_t i = 0; i < g_docs.size(); ++i) {
        RECT tr;
        GetClientRect(g_tab, &tr);
        TabCtrl_AdjustRect(g_tab, FALSE, &tr);
        MoveWindow(g_docs[i].edit, tr.left, tr.top,
                   tr.right - tr.left, tr.bottom - tr.top, TRUE);
    }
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
        SetMenu(hwnd, createMenu());
        {
            ACCEL accels[] = {
                { FCONTROL, 'N', ID_NEW_PROJECT },
                { FCONTROL, 'O', ID_OPEN },
                { FCONTROL, 'S', ID_SAVE },
                { 0, VK_F5, ID_RUN },
                { 0, VK_F7, ID_BUILD }
            };
            g_accel = CreateAcceleratorTableA(accels, sizeof accels / sizeof accels[0]);
        }
        g_toolbar = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE,
            0, 0, 100, 34, hwnd, nullptr, nullptr, nullptr);
        createToolbar(g_toolbar);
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
        g_output = CreateWindowExA(0, "EDIT", "",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL |
            WS_VSCROLL | WS_HSCROLL | ES_WANTRETURN, 0, 0, 100, 100, hwnd,
            (HMENU)(INT_PTR)ID_OUTPUT, nullptr, nullptr);
        g_status = CreateWindowExA(0, STATUSCLASSNAMEA, "Ready",
            WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 100, 24, hwnd,
            nullptr, nullptr, nullptr);
        SendMessageA(g_tree, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_tab, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_output, WM_SETFONT, (WPARAM)g_font, TRUE);
        TreeView_SetBkColor(g_tree, RGB(37, 37, 38));
        TreeView_SetTextColor(g_tree, RGB(212, 212, 212));
        SendMessageA(g_treeLabel, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageA(g_outputLabel, WM_SETFONT, (WPARAM)g_font, TRUE);
        detectRoot();
        refreshTree();
        setStatus("Ready - " + g_cl);
        layout();
        return 0;
    case WM_SIZE:
        layout();
        return 0;
    case WM_COMMAND:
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
        case ID_ABOUT:
            MessageBoxA(hwnd, "mycl devenv\nOffline Visual Studio-style IDE\nPure Win32/C++",
                        "About", MB_ICONINFORMATION);
            break;
        default:
            if (HIWORD(wParam) == EN_CHANGE) {
                HWND edit = (HWND)lParam;
                for (size_t i = 0; i < g_docs.size(); ++i) {
                    if (g_docs[i].edit == edit && !g_docs[i].loading) {
                        if (!g_docs[i].dirty) {
                            g_docs[i].dirty = true;
                            updateTabTitle(i);
                        }
                        break;
                    }
                }
            }
            break;
        }
        return 0;
    case WM_NOTIFY: {
        NMHDR* hdr = (NMHDR*)lParam;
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
        if (g_accel) DestroyAcceleratorTable(g_accel);
        if (g_font) DeleteObject(g_font);
        if (g_editBg) DeleteObject(g_editBg);
        if (g_panelBg) DeleteObject(g_panelBg);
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
    std::printf("mycl devenv selftest OK\n");
    return 0;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int cmdShow) {
    if (__argc >= 2 && std::strcmp(__argv[1], "--selftest") == 0)
        return selfTest();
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
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = kClassName;
    RegisterClassExA(&wc);
    HWND hwnd = CreateWindowExA(0, kClassName, "mycl devenv - Visual Studio-style IDE",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        1200, 760, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 2;
    ShowWindow(hwnd, cmdShow);
    UpdateWindow(hwnd);
    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0)) {
        if (!TranslateAcceleratorA(hwnd, g_accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    return (int)msg.wParam;
}
