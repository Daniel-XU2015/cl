// DLL 示例：mycl -dll samples/dll_demo.cpp -o mycl_demo.dll
#include <cstdio>
extern "C" __declspec(dllexport) int add(int a, int b) { return a + b; }
extern "C" __declspec(dllexport) void hello() { std::printf("hello from mycl dll\n"); }
