// seh_demo.cpp - exercises the SEH unwind decision engine in seh.cpp.
// Build:  mycl -std=c++17 samples/seh_demo.cpp src/seh.cpp -o seh_demo.exe
#include "seh.h"
#include <cstdio>

int main() {
    // Two nested __try regions, laid out like an MSVC x64 SCOPE_TABLE.
    ScopeTable st;
    st.entries = {
        {0x1000, 0x1100, 0x2000, 0x1200}, // outer __except
        {0x1040, 0x10C0, 0x2100, 0},      // inner __finally
        {0x1060, 0x10A0, 0x2200, 0x1300}, // innermost __except
    };
    st.count = (uint32_t)st.entries.size();

    std::printf("classify: outer=%s finally=%s inner=%s\n",
        scopeKindName(classifyScope(st.entries[0])),
        scopeKindName(classifyScope(st.entries[1])),
        scopeKindName(classifyScope(st.entries[2])));

    const ScopeTableEntry* hit = findScope(st, 0x1070);
    std::printf("findScope(0x1070) -> [%d, 0x%X)\n",
        hit ? (int)(hit - st.entries.data()) : -1,
        hit ? hit->endAddress : 0);

    dumpScopeTable(st);

    auto steps = simulateUnwind(st, 0x1070, true);
    std::printf("unwind simulation (inner -> outer): %u steps\n", (unsigned)steps.size());
    for (size_t i = 0; i < steps.size(); ++i)
        std::printf("  [%u] %s -> %s\n", (unsigned)i,
                    scopeKindName(steps[i].kind), steps[i].action.c_str());
    return 0;
}
