// mini_demo.cpp - run with the freestanding CRT subset (-crt=mini).
#include "mini_crt.h"

static int add(int a, int b) { return a + b; }

int main(int argc, char** argv) {
    mini_printf("mini CRT: argc=%d\n", argc);
    for (int i = 0; i < argc; ++i)
        mini_printf("  argv[%d] = %s\n", i, argv[i]);
    mini_printf("sum=%d hex=0x%x ptr=%p\n", add(2, 3), 0x1234, (void*)&argc);
    return 7;
}
