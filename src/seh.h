// seh.h - Microsoft x64 SEH scope table model and unwind decision engine.
// This is the shared exception-unwinding mechanism used by BOTH user-mode
// and kernel-mode code on Windows; the kernel just owns a different dispatcher.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Emitted by cl into .xdata as the language-specific handler data for
// __C_specific_handler. All addresses are RVAs relative to the image base.
struct ScopeTableEntry {
    uint32_t beginAddress = 0;   // RVA where the protected scope starts
    uint32_t endAddress = 0;     // RVA where it ends
    uint32_t handlerAddress = 0; // RVA of the filter (__except) / handler (__finally)
    uint32_t jumpTarget = 0;     // __except: resume RVA; __finally: 0
};

struct ScopeTable {
    uint32_t count = 0;
    std::vector<ScopeTableEntry> entries;
};

enum class ScopeKind { Except, Finally, Filter, Unknown };

// __finally entries carry JumpTarget == 0; __except entries carry a resume RVA.
// A zero handler with a non-zero jump target is a filter-only entry.
ScopeKind classifyScope(const ScopeTableEntry& e);
const char* scopeKindName(ScopeKind k);

// Finds the innermost scope covering an RVA (smallest enclosing range wins).
const ScopeTableEntry* findScope(const ScopeTable& st, uint32_t rva);

struct UnwindStep {
    uint32_t rva = 0;
    ScopeKind kind = ScopeKind::Unknown;
    uint32_t target = 0;
    std::string action;
};

// Simulates the two-pass unwind decision:
//   pass 1 (search): call each __except filter from inner to outer
//   pass 2 (unwind): execute __finally for frames being popped, then transfer
//                    control to the JumpTarget of the accepting __except.
// executeHandler=true models "an inner filter accepted the exception".
std::vector<UnwindStep> simulateUnwind(const ScopeTable& st, uint32_t rva,
                                       bool executeHandler);

// Reads a raw scope table blob (u32 Count followed by Count * 4 u32s).
bool parseScopeTable(const unsigned char* data, size_t size,
                     ScopeTable& out, std::string& err);

void dumpScopeTable(const ScopeTable& st);
