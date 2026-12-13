#include "config.h"

int add_values(int a, int b) {
    return ADD(a, b);
}

#ifndef EXPECTED
#define EXPECTED ACCEPT_EXPECTED_EXIT
#endif

int main() {
    return add_values(40, 2) == EXPECTED ? 0 : 1;
}
