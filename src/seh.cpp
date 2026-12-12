// seh.cpp - scope table parsing and unwind decision simulation.
#include "seh.h"
#include <algorithm>
#include <cstdio>

namespace {

uint32_t rd32(const unsigned char* d, size_t o) {
    return (uint32_t)d[o] | ((uint32_t)d[o + 1] << 8) |
           ((uint32_t)d[o + 2] << 16) | ((uint32_t)d[o + 3] << 24);
}

} // namespace

ScopeKind classifyScope(const ScopeTableEntry& e) {
    if (e.handlerAddress != 0 && e.jumpTarget == 0) return ScopeKind::Finally;
    if (e.handlerAddress != 0 && e.jumpTarget != 0) return ScopeKind::Except;
    if (e.handlerAddress == 0 && e.jumpTarget != 0) return ScopeKind::Filter;
    return ScopeKind::Unknown;
}

const char* scopeKindName(ScopeKind k) {
    switch (k) {
        case ScopeKind::Except:  return "__except";
        case ScopeKind::Finally: return "__finally";
        case ScopeKind::Filter:  return "filter-only";
        default:                 return "unknown";
    }
}

const ScopeTableEntry* findScope(const ScopeTable& st, uint32_t rva) {
    const ScopeTableEntry* best = nullptr;
    uint64_t bestSpan = ~0ull;
    for (const auto& e : st.entries) {
        if (rva < e.beginAddress || rva >= e.endAddress) continue;
        uint64_t span = (uint64_t)e.endAddress - e.beginAddress;
        if (span < bestSpan) { bestSpan = span; best = &e; }
    }
    return best;
}

std::vector<UnwindStep> simulateUnwind(const ScopeTable& st, uint32_t rva,
                                       bool executeHandler) {
    std::vector<UnwindStep> steps;
    std::vector<const ScopeTableEntry*> hits;
    for (const auto& e : st.entries)
        if (rva >= e.beginAddress && rva < e.endAddress) hits.push_back(&e);

    // Inner-to-outer: the smallest enclosing range is the innermost __try.
    for (size_t i = 0; i < hits.size(); ++i) {
        for (size_t j = i + 1; j < hits.size(); ++j) {
            uint32_t si = hits[i]->endAddress - hits[i]->beginAddress;
            uint32_t sj = hits[j]->endAddress - hits[j]->beginAddress;
            if (sj < si) {
                const ScopeTableEntry* tmp = hits[i];
                hits[i] = hits[j];
                hits[j] = tmp;
            }
        }
    }

    bool accepted = false;
    for (const auto* e : hits) {
        UnwindStep s;
        s.rva = rva;
        s.kind = classifyScope(*e);
        s.target = e->jumpTarget;
        switch (s.kind) {
            case ScopeKind::Finally:
                s.action = "call __finally handler; continue unwind";
                break;
            case ScopeKind::Except:
                if (!accepted && executeHandler) {
                    accepted = true;
                    s.action = "filter == EXCEPTION_EXECUTE_HANDLER; "
                               "unwind frames then resume at JumpTarget";
                } else {
                    s.action = "filter == EXCEPTION_CONTINUE_SEARCH; keep searching";
                }
                break;
            case ScopeKind::Filter:
                s.action = "evaluate filter expression";
                break;
            default:
                s.action = "no language-specific handler";
                break;
        }
        steps.push_back(s);
    }
    return steps;
}

bool parseScopeTable(const unsigned char* data, size_t size,
                     ScopeTable& out, std::string& err) {
    out = ScopeTable();
    if (size < 4) { err = "scope table shorter than Count field"; return false; }
    uint32_t count = rd32(data, 0);
    if (count > 65536) { err = "implausible scope table Count"; return false; }
    if (4 + (size_t)count * 16 > size) {
        err = "scope table Count exceeds available bytes";
        return false;
    }
    out.count = count;
    out.entries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        size_t o = 4 + (size_t)i * 16;
        ScopeTableEntry e;
        e.beginAddress = rd32(data, o);
        e.endAddress = rd32(data, o + 4);
        e.handlerAddress = rd32(data, o + 8);
        e.jumpTarget = rd32(data, o + 12);
        out.entries.push_back(e);
    }
    return true;
}

void dumpScopeTable(const ScopeTable& st) {
    std::printf("  SCOPE TABLE: %u entr%s\n", st.count, st.count == 1 ? "y" : "ies");
    for (uint32_t i = 0; i < st.count; ++i) {
        const auto& e = st.entries[i];
        std::printf("    [%u] range=[0x%X,0x%X) handler=0x%X jump=0x%X  %s\n",
                    i, e.beginAddress, e.endAddress, e.handlerAddress,
                    e.jumpTarget, scopeKindName(classifyScope(e)));
    }
}
