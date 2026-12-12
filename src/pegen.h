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

struct PeBuildOptions {
    uint16_t subsystem = 3;            // 3 = CUI, 2 = GUI, 8 = NATIVE (kernel driver)
    uint64_t imageBase = 0x140000000ull;
    std::vector<ImportSymbol> imports;
    std::string entryLabel = "main";   // kept for diagnostics / callers
    uint32_t entryRVA = 0;             // 0 means "start of .text"
    bool dll = false;
    bool computeChecksum = true;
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
};

bool writeRelocatableObject(const std::string& path, const ObjImage& obj, std::string& err);
bool readRelocatableObject(const std::string& path, ObjImage& obj, std::string& err);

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
