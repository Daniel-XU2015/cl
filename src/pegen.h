// pegen.h - build a PE32+ executable image directly from x64 machine code.
// No linker, no cl.exe: writes DOS/PE headers, .text/.rdata sections, and a
// Win32 import table, then computes the loader checksum.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct ImportSymbol {
    std::string dll;      // e.g. "kernel32.dll"
    std::string name;     // e.g. "ExitProcess"
    std::string iatLabel; // label used by code for call [rip+iatLabel]
};

// One __try/__except region inside a function, expressed as code labels that
// the PE builder resolves to RVAs via the label table. Emits a SCOPE_TABLE
// entry consumed by __C_specific_handler.
struct SehScope {
    std::string tryBegin;   // first instruction of the protected block
    std::string tryEnd;     // first instruction after the protected block
    std::string handler;    // __except body entry
    std::string jumpTarget; // continuation after handler (usually == tryEnd)
};

// Aggregated per function for the x64 table-driven SEH (.pdata/.xdata).
struct SehFunction {
    std::string funcBegin;  // function entry label (RUNTIME_FUNCTION.BeginAddress)
    std::string funcEnd;    // function end label (EndAddress)
    uint32_t frameSize = 0; // sub rsp, N in prolog (for UWOP_ALLOC)
    uint32_t prologSize = 0;// prolog byte length
    std::vector<SehScope> scopes;
};

struct PeBuildOptions {
    uint16_t subsystem = 3;            // 3 = CUI, 2 = GUI, 8 = NATIVE (kernel driver)
    uint64_t imageBase = (uint64_t)0x140000000;
    std::vector<ImportSymbol> imports;
    std::string entryLabel = "main";   // kept for diagnostics / callers
    uint32_t entryRVA = 0;             // 0 means "start of .text"
    bool dll = false;
    bool computeChecksum = true;
    std::vector<SehFunction> sehFunctions; // empty => no .pdata/.xdata emitted
    // code label -> code offset, used to resolve SEH scope labels to RVAs.
    std::vector<std::pair<std::string, uint64_t>> sehLabels;
};

// Layout computed before linking, so callers can bind external labels (IAT
// slots) to absolute virtual addresses inside X64.
struct PeLayout {
    uint32_t textRVA = 0x1000;
    uint32_t rdataRVA = 0;
    uint32_t rdataUserBase = 0; // byte offset of caller-supplied rdata inside .rdata
    uint32_t imageSize = 0;
    uint32_t headersSize = 0;
    // label -> byte offset inside .rdata (add rdataRVA to get the RVA)
    std::vector<std::pair<std::string, uint32_t>> iatOffsets;
};

PeLayout computePeLayout(size_t codeSize,
                         const std::vector<ImportSymbol>& imports,
                         size_t userRdataSize);

// Builds a complete in-memory PE image. `code` is the linked .text bytes with
// labels already resolved. Returns true on success; fills `err` on failure.
bool buildPeImage(const std::vector<uint8_t>& code,
                  const std::vector<std::pair<std::string, uint64_t>>& dataLabels,
                  const std::vector<uint8_t>& rdata,
                  const std::vector<std::pair<uint32_t, std::string>>& dataFixups,
                  const PeBuildOptions& opt,
                  std::vector<uint8_t>& out,
                  std::string& err);

// ---------------- relocatable object / multi-TU linker ----------------
// One relocatable object holds raw (unlinked) .text, its relocations, defined
// code labels, .rdata with labels/fixups, and imports. Produced by `mycl -c`.
struct ObjReloc {
    uint32_t offset = 0;   // offset of the disp32 field in .text
    int32_t addend = 0;
    std::string label;
};
struct ObjImage {
    std::vector<uint8_t> code;
    std::vector<ObjReloc> relocs;
    std::vector<std::pair<std::string, uint32_t>> labels;  // label -> code offset
    std::vector<uint8_t> rdata;
    std::vector<std::pair<std::string, uint32_t>> dataLabels;
    std::vector<std::pair<uint32_t, std::string>> dataFixups;
    std::vector<ImportSymbol> imports;
    std::vector<SehFunction> sehFunctions; // in-memory SEH regions (not serialized)
};

bool writeRelocatableObject(const std::string& path, const ObjImage& obj, std::string& err);
bool readRelocatableObject(const std::string& path, ObjImage& obj, std::string& err);
// mycl static library: a simple archive of complete mycl .obj files.
bool writeLibrary(const std::string& path,
                  const std::vector<std::string>& objPaths, std::string& err);
bool readLibrary(const std::string& path, std::vector<ObjImage>& objs, std::string& err);

// Links one or more objects into a single PE image. Labels beginning with '.'
// are TU-local; other labels are global and must have exactly one definition.
bool linkImages(const std::vector<ObjImage>& objs,
                const PeBuildOptions& opt,
                std::vector<uint8_t>& out,
                std::string& err);
bool linkObjects(const std::vector<std::string>& objPaths,
                 const PeBuildOptions& opt,
                 std::vector<uint8_t>& out,
                 std::string& err);

// Minimal AMD64 COFF object for `mycl -c`: one .text section + external main.
bool buildCoffObject(const std::vector<uint8_t>& code,
                     std::vector<uint8_t>& out,
                     std::string& err);

bool writeFileBytes(const std::string& path, const std::vector<uint8_t>& data,
                    std::string& err);
