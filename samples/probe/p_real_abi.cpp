// Real C ABI probe for kernel-facing structures.
#include <ntddk.h>

static int check_unicode_string() {
    UNICODE_STRING s;
    unsigned short* words;
    unsigned char* bytes;
    if (sizeof(s) != 16) return 1;
    s.Length = 10;
    s.MaximumLength = 12;
    s.Buffer = 0;
    words = &s.Length;
    if (words[0] != 10) return 2;
    if (words[1] != 12) return 3;
    bytes = (unsigned char*)&s;
    if (bytes[0] != 10) return 4;
    if (bytes[2] != 12) return 5;
    return 0;
}

int main() {
    return check_unicode_string();
}
