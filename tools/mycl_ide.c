// mycl_ide.c - small C-only local IDE HTTP server for the mycl toolchain.
// Serves tools/ide_site and builds through toolchain/msvc-compat/cl.exe.
#define WIN32_LEAN_AND_MEAN
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <direct.h>

#define PORT 8765
#define MAX_REQUEST (1024 * 1024)
#define MAX_OUTPUT (256 * 1024)

static char g_root[MAX_PATH];
static char g_site[MAX_PATH];
static char g_toolchain[MAX_PATH];
static char g_last_artifact[MAX_PATH];

static void path_join(char* dst, size_t cap, const char* a, const char* b) {
    _snprintf_s(dst, cap, _TRUNCATE, "%s\\%s", a, b);
}

static int file_exists(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void find_layout(void) {
    char exe[MAX_PATH];
    char dir[MAX_PATH];
    static const char* rootCandidates[] = {
        "", "\\..", "\\..\\.."
    };
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    strcpy_s(dir, MAX_PATH, exe);
    char* slash = strrchr(dir, '\\');
    if (slash) *slash = 0;

    g_root[0] = 0;
    g_toolchain[0] = 0;
    g_site[0] = 0;
    for (size_t i = 0; i < sizeof(rootCandidates) / sizeof(rootCandidates[0]); ++i) {
        char candidate[MAX_PATH];
        char probe[MAX_PATH];
        _snprintf_s(candidate, MAX_PATH, _TRUNCATE, "%s%s", dir, rootCandidates[i]);
        path_join(probe, MAX_PATH, candidate, "toolchain\\msvc-compat\\cl.exe");
        if (file_exists(probe)) {
            strcpy_s(g_root, MAX_PATH, candidate);
            strcpy_s(g_toolchain, MAX_PATH, "toolchain\\msvc-compat");
            break;
        }
    }
    if (!g_root[0]) strcpy_s(g_root, MAX_PATH, dir);
    if (!g_toolchain[0]) strcpy_s(g_toolchain, MAX_PATH, "toolchain\\msvc-compat");
    path_join(g_site, MAX_PATH, g_root, "tools\\ide_site");
}

static int read_file(const char* path, char* out, size_t cap) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || (size_t)n >= cap) { fclose(f); return 0; }
    size_t got = fread(out, 1, (size_t)n, f);
    fclose(f);
    out[got] = 0;
    return 1;
}

static int write_file(const char* path, const char* data) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    fwrite(data, 1, strlen(data), f);
    fclose(f);
    return 1;
}

static void append_text(char* buf, size_t cap, const char* text) {
    size_t used = strlen(buf);
    size_t left = cap - used - 1;
    if (left == 0) return;
    strncat_s(buf, cap, text, left);
}

static void append_quoted(char* cmd, size_t cap, const char* arg) {
    char part[2048];
    _snprintf_s(part, sizeof part, _TRUNCATE, "\"%s\" ", arg);
    append_text(cmd, cap, part);
}

static int run_process(const char* command, char* output, size_t cap) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    SECURITY_ATTRIBUTES sa;
    HANDLE readPipe = NULL, writePipe = NULL;
    DWORD rc = 0;

    output[0] = 0;
    memset(&si, 0, sizeof si);
    memset(&pi, 0, sizeof pi);
    memset(&sa, 0, sizeof sa);
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;

    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) return -1;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.wShowWindow = SW_HIDE;

    char cmd[MAX_PATH * 4];
    strcpy_s(cmd, sizeof cmd, command);
    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                             NULL, NULL, &si, &pi);
    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        return -1;
    }

    size_t used = 0;
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(readPipe, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            char chunk[4096];
            DWORD got = 0;
            if (ReadFile(readPipe, chunk, sizeof chunk - 1, &got, NULL) && got) {
                chunk[got] = 0;
                size_t left = cap - used - 1;
                if (left > 0) {
                    size_t take = got < left ? got : left;
                    memcpy(output + used, chunk, take);
                    used += take;
                    output[used] = 0;
                }
            }
        } else if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            break;
        }
        Sleep(5);
    }
    CloseHandle(readPipe);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)rc;
}

static int json_string(const char* json, const char* key, char* out, size_t cap) {
    char needle[128];
    _snprintf_s(needle, sizeof needle, _TRUNCATE, "\"%s\"", key);
    const char* p = strstr(json, needle);
    if (!p) return 0;
    p = strchr(p, ':');
    if (!p) return 0;
    p = strchr(p, '"');
    if (!p) return 0;
    ++p;
    size_t n = 0;
    while (*p && n + 1 < cap) {
        if (*p == '"') break;
        if (*p == '\\' && p[1]) {
            ++p;
            if (*p == 'n') out[n++] = '\n';
            else if (*p == 'r') out[n++] = '\r';
            else if (*p == 't') out[n++] = '\t';
            else out[n++] = *p;
        } else {
            out[n++] = *p;
        }
        ++p;
    }
    out[n] = 0;
    return 1;
}

static void json_escape_append(char* dst, size_t cap, const char* src) {
    for (; *src && strlen(dst) + 8 < cap; ++src) {
        char c = *src;
        if (c == '"') append_text(dst, cap, "\\\"");
        else if (c == '\\') append_text(dst, cap, "\\\\");
        else if (c == '\n') append_text(dst, cap, "\\n");
        else if (c == '\r') append_text(dst, cap, "\\r");
        else if (c == '\t') append_text(dst, cap, "\\t");
        else {
            char one[2] = { c, 0 };
            append_text(dst, cap, one);
        }
    }
}

static void send_all(SOCKET s, const char* data, int len) {
    while (len > 0) {
        int sent = send(s, data, len, 0);
        if (sent <= 0) break;
        data += sent;
        len -= sent;
    }
}

static void send_status(SOCKET s, int code, const char* reason,
                        const char* type, const char* body, int bodyLen) {
    char head[512];
    int n = _snprintf_s(head, sizeof head, _TRUNCATE,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\n"
        "Connection: close\r\nCache-Control: no-store\r\n\r\n",
        code, reason, type, bodyLen);
    send_all(s, head, n);
    if (bodyLen > 0) send_all(s, body, bodyLen);
}

static void send_text(SOCKET s, const char* text) {
    send_status(s, 200, "OK", "text/plain; charset=utf-8", text, (int)strlen(text));
}

static void send_json_result(SOCKET s, const char* stdoutText,
                             const char* stderrText, int code) {
    char body[MAX_OUTPUT * 2];
    body[0] = 0;
    append_text(body, sizeof body, "{\"stdout\":\"");
    json_escape_append(body, sizeof body, stdoutText);
    append_text(body, sizeof body, "\",\"stderr\":\"");
    json_escape_append(body, sizeof body, stderrText);
    char tail[64];
    _snprintf_s(tail, sizeof tail, _TRUNCATE, "\",\"code\":%d}", code);
    append_text(body, sizeof body, tail);
    send_status(s, 200, "OK", "application/json; charset=utf-8",
                body, (int)strlen(body));
}

static int serve_static(SOCKET s, const char* path) {
    char relpath[MAX_PATH];
    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0)
        strcpy_s(relpath, MAX_PATH, "index.html");
    else if (strcmp(path, "/style.css") == 0)
        strcpy_s(relpath, MAX_PATH, "style.css");
    else if (strcmp(path, "/app.js") == 0)
        strcpy_s(relpath, MAX_PATH, "app.js");
    else
        return 0;
    char full[MAX_PATH];
    path_join(full, MAX_PATH, g_site, relpath);
    static char body[MAX_REQUEST];
    if (!read_file(full, body, sizeof body)) {
        send_text(s, "IDE site file missing");
        return 1;
    }
    const char* type = "text/plain; charset=utf-8";
    if (strstr(full, ".html")) type = "text/html; charset=utf-8";
    else if (strstr(full, ".css")) type = "text/css; charset=utf-8";
    else if (strstr(full, ".js")) type = "application/javascript; charset=utf-8";
    send_status(s, 200, "OK", type, body, (int)strlen(body));
    return 1;
}

static void make_temp_dir(char* dir, size_t cap) {
    char name[128];
    _snprintf_s(name, sizeof name, _TRUNCATE, ".mycl-ide-%lu", (unsigned long)GetTickCount64());
    path_join(dir, cap, g_root, name);
    _mkdir(dir);
}

static int build_source(const char* source, const char* mode, char* stdoutText,
                        size_t outCap, char* artifact) {
    char tmpdir[MAX_PATH];
    make_temp_dir(tmpdir, MAX_PATH);
    const char* ext = strcmp(mode, "sys") == 0 ? ".c" : ".cpp";
    char src[MAX_PATH], out[MAX_PATH], cmd[MAX_PATH * 4];
    path_join(src, MAX_PATH, tmpdir, "ide_input.c");
    strcpy_s(src + strlen(src) - 1, MAX_PATH - (strlen(src) - 1), ext);
    _snprintf_s(out, MAX_PATH, _TRUNCATE, "%s\\ide_input.%s",
                tmpdir, strcmp(mode, "sys") == 0 ? "sys" : "exe");
    if (!write_file(src, source)) {
        strcpy_s(stdoutText, outCap, "cannot write temporary source");
        return 2;
    }
    char cl[MAX_PATH];
    path_join(cl, MAX_PATH, g_root, "toolchain\\msvc-compat\\cl.exe");
    cmd[0] = 0;
    append_quoted(cmd, sizeof cmd, cl);
    append_text(cmd, sizeof cmd, "/nologo ");
    append_text(cmd, sizeof cmd, strcmp(mode, "sys") == 0
        ? "/kernel /GS /EHa " : "/O2 /std:c++17 /EHsc ");
    append_quoted(cmd, sizeof cmd, src);
    char fe[MAX_PATH];
    _snprintf_s(fe, MAX_PATH, _TRUNCATE, "/Fe:%s", out);
    append_quoted(cmd, sizeof cmd, fe);
    int rc = run_process(cmd, stdoutText, outCap);
    if (rc == 0 && file_exists(out)) {
        strcpy_s(artifact, MAX_PATH, out);
        strcpy_s(g_last_artifact, MAX_PATH, out);
        if (strcmp(mode, "sys") == 0) {
            char dumpbin[MAX_PATH], cmd2[MAX_PATH * 4], more[MAX_OUTPUT];
            path_join(dumpbin, MAX_PATH, g_root, "toolchain\\msvc-compat\\dumpbin.exe");
            cmd2[0] = 0;
            append_quoted(cmd2, sizeof cmd2, dumpbin);
            append_text(cmd2, sizeof cmd2, "-k ");
            append_quoted(cmd2, sizeof cmd2, out);
            int krc = run_process(cmd2, more, sizeof more);
            append_text(stdoutText, outCap, "\n--- dumpbin -k ---\n");
            append_text(stdoutText, outCap, more);
            return krc;
        }
    }
    return rc;
}

static void handle_api(SOCKET s, const char* path, const char* body) {
    static char stdoutText[MAX_OUTPUT], stderrText[MAX_OUTPUT];
    stdoutText[0] = 0;
    stderrText[0] = 0;
    static char source[MAX_REQUEST];
    char mode[64];
    source[0] = 0;
    strcpy_s(mode, sizeof mode, "exe");
    json_string(body, "source", source, sizeof source);
    json_string(body, "mode", mode, sizeof mode);

    if (strcmp(path, "/api/build") == 0 || strcmp(path, "/api/check") == 0) {
        char artifact[MAX_PATH];
        int rc = build_source(source,
            strcmp(path, "/api/check") == 0 ? "sys" : mode,
            stdoutText, sizeof stdoutText, artifact);
        send_json_result(s, stdoutText, stderrText, rc);
        return;
    }
    if (strcmp(path, "/api/run") == 0) {
        if (!g_last_artifact[0] || !file_exists(g_last_artifact)) {
            send_json_result(s, "", "no build artifact", 2);
            return;
        }
        char cmd[MAX_PATH * 2];
        cmd[0] = 0;
        append_quoted(cmd, sizeof cmd, g_last_artifact);
        int rc = run_process(cmd, stdoutText, sizeof stdoutText);
        send_json_result(s, stdoutText, stderrText, rc);
        return;
    }
    send_text(s, "unknown API");
}

int main(void) {
    WSADATA wsa;
    find_layout();
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "mycl-ide: WSAStartup failed\n");
        return 2;
    }
    SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (server == INVALID_SOCKET) {
        WSACleanup();
        return 2;
    }
    int reuse = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, sizeof reuse);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    addr.sin_port = htons(PORT);
    if (bind(server, (struct sockaddr*)&addr, sizeof addr) == SOCKET_ERROR ||
        listen(server, 8) == SOCKET_ERROR) {
        closesocket(server);
        WSACleanup();
        fprintf(stderr, "mycl-ide: cannot listen on 127.0.0.1:%d\n", PORT);
        return 2;
    }
    printf("mycl IDE (C): http://127.0.0.1:%d\n", PORT);
    printf("site: %s\nCtrl+C to stop\n", g_site);
    for (;;) {
        SOCKET client = accept(server, NULL, NULL);
        if (client == INVALID_SOCKET) continue;
        static char request[MAX_REQUEST];
        memset(request, 0, sizeof request);
        int len = recv(client, request, sizeof request - 1, 0);
        if (len <= 0) { closesocket(client); continue; }
        request[len] = 0;
        char* end = strstr(request, "\r\n\r\n");
        if (!end) { closesocket(client); continue; }
        size_t headerLen = (size_t)(end - request) + 4;
        int contentLen = 0;
        char* clHeader = strstr(request, "Content-Length:");
        if (clHeader) contentLen = atoi(clHeader + 15);
        int bodyLen = len - (int)headerLen;
        while (bodyLen < contentLen && (size_t)len + 8192 < sizeof request) {
            int more = recv(client, request + len, sizeof request - len - 1, 0);
            if (more <= 0) break;
            len += more;
            request[len] = 0;
            bodyLen += more;
        }
        char* body = request + headerLen;
        if (strncmp(request, "GET ", 4) == 0) {
            char* path = request + 4;
            char* space = strchr(path, ' ');
            if (space) *space = 0;
            if (!serve_static(client, path)) send_text(client, "Not found");
        } else if (strncmp(request, "POST ", 5) == 0) {
            char* path = request + 5;
            char* space = strchr(path, ' ');
            if (space) *space = 0;
            handle_api(client, path, body);
        } else {
            send_text(client, "Method not allowed");
        }
        closesocket(client);
    }
    closesocket(server);
    WSACleanup();
    return 0;
}
