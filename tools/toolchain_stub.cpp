// mycl compatibility DLL stub.
// Built with MSVC solely as a placeholder for tool names that mycl does not
// implement as loadable compiler components. It is not a Microsoft DLL.
#ifndef TOOL_NAME
#define TOOL_NAME "mycl_tool_stub"
#endif

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" __declspec(dllexport) const char* mycl_tool_stub_name(void) {
    return TOOL_NAME;
}

extern "C" __declspec(dllexport) int mycl_tool_stub_version(void) {
    return 1;
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID) {
    return reason == DLL_PROCESS_DETACH ? TRUE : TRUE;
}
