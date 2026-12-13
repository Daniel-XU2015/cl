#include "config.h"

extern "C" __declspec(dllexport) int accept_add(int a, int b) {
    return ADD(a, b);
}

extern "C" __declspec(dllexport) int accept_expected() {
    return ACCEPT_EXPECTED_EXIT;
}
