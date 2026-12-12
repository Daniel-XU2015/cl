// mini_crt.cpp - freestanding runtime subset. Must compile without any
// dependency on the MSVC CRT (no memcpy/memset calls inserted by the compiler,
// no exceptions, no RTTI, no /GS cookie).
#include "mini_crt.h"
#include <stdarg.h>

// Declare the handful of Kernel32 imports directly: including <windows.h>
// would pull in CRT-shaped headers and defeat the purpose of this file.
extern "C" {
__declspec(dllimport) void* __stdcall GetStdHandle(unsigned long nStdHandle);
__declspec(dllimport) int __stdcall WriteFile(void* hFile, const void* lpBuffer,
    unsigned long nNumberOfBytesToWrite, unsigned long* lpNumberOfBytesWritten,
    void* lpOverlapped);
__declspec(dllimport) char* __stdcall GetCommandLineA(void);
__declspec(dllimport) void __stdcall ExitProcess(unsigned long uExitCode);
}

static const unsigned long STD_OUTPUT_HANDLE = (unsigned long)-11;

unsigned long mini_strlen(const char* s) {
    unsigned long n = 0;
    while (s[n]) ++n;
    return n;
}

int mini_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return (unsigned char)*a - (unsigned char)*b;
}

void* mini_memcpy(void* dst, const void* src, unsigned long n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    for (unsigned long i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

void* mini_memset(void* dst, int c, unsigned long n) {
    unsigned char* d = (unsigned char*)dst;
    for (unsigned long i = 0; i < n; ++i) d[i] = (unsigned char)c;
    return dst;
}

int mini_memcmp(const void* a, const void* b, unsigned long n) {
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    for (unsigned long i = 0; i < n; ++i)
        if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    return 0;
}

void mini_puts(const char* s) {
    static void* out = nullptr;
    if (!out) out = GetStdHandle(STD_OUTPUT_HANDLE);
    unsigned long written = 0;
    WriteFile(out, s, mini_strlen(s), &written, nullptr);
}

static void appendUInt(char* dst, int& pos, unsigned long long v,
                       unsigned base, int upper) {
    char tmp[32];
    int k = 0;
    do {
        unsigned d = (unsigned)(v % base);
        if (d >= 10)
            tmp[k++] = (char)((upper ? 'A' : 'a') + d - 10);
        else
            tmp[k++] = (char)('0' + d);
        v /= base;
    } while (v);
    while (k) dst[pos++] = tmp[--k];
}

int mini_printf(const char* fmt, ...) {
    char buf[1024];
    int len = 0;
    va_list ap;
    va_start(ap, fmt);
    for (const char* p = fmt; *p && len < 1000; ++p) {
        if (*p != '%') { buf[len++] = *p; continue; }
        ++p;
        if (!*p) break;
        switch (*p) {
            case 's': {
                const char* s = va_arg(ap, const char*);
                if (!s) s = "(null)";
                for (; *s && len < 1000; ++s) buf[len++] = *s;
                break;
            }
            // x64 ABI: every variadic register argument occupies an 8-byte
            // stack slot. Reading each as a 64-bit value keeps va_arg aligned
            // even when the caller passed an int or a pointer.
            case 'd': {
                int v = (int)va_arg(ap, unsigned long long);
                if (v < 0) { buf[len++] = '-'; v = -v; }
                appendUInt(buf, len, (unsigned long long)(unsigned)v, 10, 0);
                break;
            }
            case 'u':
                appendUInt(buf, len, (unsigned long long)(unsigned)va_arg(ap, unsigned long long), 10, 0);
                break;
            case 'x':
                appendUInt(buf, len, (unsigned long long)(unsigned)va_arg(ap, unsigned long long), 16, 0);
                break;
            case 'X':
                appendUInt(buf, len, (unsigned long long)(unsigned)va_arg(ap, unsigned long long), 16, 1);
                break;
            case 'p':
                buf[len++] = '0'; buf[len++] = 'x';
                appendUInt(buf, len, va_arg(ap, unsigned long long), 16, 0);
                break;
            case 'c':
                buf[len++] = (char)(unsigned)va_arg(ap, unsigned long long);
                break;
            case '%':
                buf[len++] = '%';
                break;
            default:
                buf[len++] = '%';
                buf[len++] = *p;
                break;
        }
    }
    va_end(ap);
    buf[len] = 0;
    mini_puts(buf);
    return len;
}

int main(int argc, char** argv);

extern "C" void mini_crt_start(void) {
    char* cmd = GetCommandLineA();
    int argc = 0;
    char* argv[64];
    char* p = cmd;
    while (*p && argc < 63) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        argv[argc++] = p;
        int quoted = 0;
        while (*p) {
            if (*p == '"') { quoted = !quoted; ++p; continue; }
            if (!quoted && (*p == ' ' || *p == '\t')) break;
            ++p;
        }
        if (!*p) break;
        *p++ = 0;
    }
    argv[argc] = nullptr;
    int rc = main(argc, argv);
    ExitProcess((unsigned long)(unsigned)rc);
}
