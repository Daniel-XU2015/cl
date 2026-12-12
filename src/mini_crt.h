// mini_crt.h - a deliberately tiny C runtime subset for freestanding builds.
// Links with /NODEFAULTLIB + /ENTRY:mini_crt_start and Kernel32 only.
// No global constructors, no iostream, no exceptions/RTTI in client code.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

unsigned long mini_strlen(const char* s);
int mini_strcmp(const char* a, const char* b);
void* mini_memcpy(void* dst, const void* src, unsigned long n);
void* mini_memset(void* dst, int c, unsigned long n);
int mini_memcmp(const void* a, const void* b, unsigned long n);
void mini_puts(const char* s);
int mini_printf(const char* fmt, ...);   // %s %d %u %x %p %c %%

// Entry point used with /ENTRY:mini_crt_start.
void mini_crt_start(void);

#ifdef __cplusplus
}
#endif
