// pegen.cpp - pure PE32+ image builder for mycl.
// No linker, no assembler, no MSVC tools: this emits DOS/PE headers, section
// tables, import directory/IAT and computes the Windows loader checksum.
#include "pe.h"
#include "pegen.h"
#include "x64.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace {

constexpr uint32_t kFileAlign = 0x200;
constexpr uint32_t kSectionAlign = 0x1000;
constexpr uint32_t kPeOffset = 0x80;
constexpr uint32_t kOptSize = 0xF0;
constexpr uint32_t kSectionHeaderSize = 40;
constexpr uint32_t kTextRVA = 0x1000;

uint32_t alignUp(uint32_t v, uint32_t a) {
    return (v + a - 1) / a * a;
}

void put16(std::vector<uint8_t>& d, size_t off, uint16_t v) {
    if (d.size() < off + 2) d.resize(off + 2, 0);
    d[off] = (uint8_t)(v & 0xFF);
    d[off + 1] = (uint8_t)(v >> 8);
}

void put32(std::vector<uint8_t>& d, size_t off, uint32_t v) {
    if (d.size() < off + 4) d.resize(off + 4, 0);
    for (int i = 0; i < 4; ++i) d[off + i] = (uint8_t)(v >> (8 * i));
}

static void reserveBytes(std::vector<uint8_t>* out, size_t n) {
    if (out && out->size() < n) out->resize(n, 0);
}
static void putH(std::vector<uint8_t>& out, size_t i, uint32_t v) {
    put32(out, 8 + i * 4, v);
}

void put64(std::vector<uint8_t>& d, size_t off, uint64_t v) {
    if (d.size() < off + 8) d.resize(off + 8, 0);
    for (int i = 0; i < 8; ++i) d[off + i] = (uint8_t)(v >> (8 * i));
}

void append16(std::vector<uint8_t>& d, uint16_t v) {
    d.push_back((uint8_t)(v & 0xFF));
    d.push_back((uint8_t)(v >> 8));
}

void append64(std::vector<uint8_t>& d, uint64_t v) {
    for (int i = 0; i < 8; ++i) d.push_back((uint8_t)(v >> (8 * i)));
}

void appendCString(std::vector<uint8_t>& d, const std::string& s) {
    d.insert(d.end(), s.begin(), s.end());
    d.push_back(0);
    if (d.size() & 1) d.push_back(0); // keep hint/name entries 2-byte aligned
}

uint32_t computeChecksumBytes(const std::vector<uint8_t>& d, size_t checksumOff) {
    uint64_t sum = 0;
    const size_t n = d.size();
    for (size_t i = 0; i < n; i += 2) {
        // Skip the CheckSum field itself (two 16-bit words).
        if (i == checksumOff || i == checksumOff + 2) continue;
        uint32_t word = d[i] | ((i + 1 < n) ? ((uint32_t)d[i + 1] << 8) : 0u);
        sum += word;
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint32_t)(sum + n);
}

struct DllGroup {
    std::string dll;
    std::vector<const ImportSymbol*> syms;
};

struct RDataLayout {
    std::vector<DllGroup> groups;
    uint32_t descSize = 0;
    uint32_t iltBase = 0;
    uint32_t iatBase = 0;
    uint32_t nameBase = 0;
    uint32_t hintBase = 0;
    uint32_t userBase = 0;
    std::vector<std::pair<std::string, uint32_t>> iatOffsets; // label -> .rdata offset
};

// Builds .rdata. When `out` is non-null, real bytes are emitted with RVAs
// resolved against `rdataRVA`; otherwise only the layout is computed.
RDataLayout buildRData(const std::vector<ImportSymbol>& imports,
                       const std::vector<uint8_t>& userData,
                       uint32_t rdataRVA,
                       std::vector<uint8_t>* out) {
    RDataLayout lay;

    // Group imports by DLL, preserving first-seen order.
    for (const auto& sym : imports) {
        size_t gi = 0;
        for (; gi < lay.groups.size(); ++gi) {
            if (lay.groups[gi].dll == sym.dll) break;
        }
        if (gi == lay.groups.size()) {
            DllGroup g;
            g.dll = sym.dll;
            lay.groups.push_back(g);
        }
        lay.groups[gi].syms.push_back(&sym);
    }


    // 1) import descriptors + one NULL descriptor
    lay.descSize = (uint32_t)((lay.groups.size() + 1) * 20);
    reserveBytes(out, lay.descSize);

    // 2) import lookup tables (ILT), one per DLL
    lay.iltBase = lay.descSize;
    size_t cur = lay.iltBase;
    std::vector<uint32_t> iltOffsets(lay.groups.size());
    for (size_t g = 0; g < lay.groups.size(); ++g) {
        iltOffsets[g] = (uint32_t)cur;
        cur += (lay.groups[g].syms.size() + 1) * 8;
    }
    reserveBytes(out, cur);

    // 3) import address tables (IAT), one per DLL
    lay.iatBase = (uint32_t)cur;
    std::vector<uint32_t> iatOffsets(lay.groups.size());
    for (size_t g = 0; g < lay.groups.size(); ++g) {
        iatOffsets[g] = (uint32_t)cur;
        cur += (lay.groups[g].syms.size() + 1) * 8;
    }
    reserveBytes(out, cur);

    // 4) DLL name strings
    lay.nameBase = (uint32_t)cur;
    std::vector<uint32_t> dllNameOffsets(lay.groups.size());
    if (out) {
        for (size_t g = 0; g < lay.groups.size(); ++g) {
            dllNameOffsets[g] = (uint32_t)out->size();
            appendCString(*out, lay.groups[g].dll);
        }
        cur = out->size();
    } else {
        for (size_t g = 0; g < lay.groups.size(); ++g) {
            dllNameOffsets[g] = (uint32_t)cur;
            cur += lay.groups[g].dll.size() + 1;
            if (cur & 1) ++cur;
        }
    }
    reserveBytes(out, cur);

    // 5) IMAGE_IMPORT_BY_NAME entries (hint + name)
    lay.hintBase = (uint32_t)cur;
    std::vector<std::vector<uint32_t>> hintOffsets(lay.groups.size());
    hintOffsets.resize(lay.groups.size());
    if (out) {
        for (size_t g = 0; g < lay.groups.size(); ++g) {
            hintOffsets[g].resize(lay.groups[g].syms.size());
            for (size_t s = 0; s < lay.groups[g].syms.size(); ++s) {
                hintOffsets[g][s] = (uint32_t)out->size();
                append16(*out, 0); // hint
                appendCString(*out, lay.groups[g].syms[s]->name);
            }
        }
        cur = out->size();
    } else {
        for (size_t g = 0; g < lay.groups.size(); ++g) {
            hintOffsets[g].resize(lay.groups[g].syms.size());
            for (size_t s = 0; s < lay.groups[g].syms.size(); ++s) {
                hintOffsets[g][s] = (uint32_t)cur;
                cur += 2 + lay.groups[g].syms[s]->name.size() + 1;
                if (cur & 1) ++cur;
            }
        }
    }
    reserveBytes(out, cur);

    // 6) caller-supplied .rdata
    lay.userBase = (uint32_t)cur;
    if (out && !userData.empty())
        out->insert(out->end(), userData.begin(), userData.end());
    cur += userData.size();
    reserveBytes(out, cur);

    // Patch descriptors and thunks now that all RVAs are known.
    if (out) {
        for (size_t g = 0; g < lay.groups.size(); ++g) {
            const size_t desc = g * 20;
            put32(*out, desc + 0, rdataRVA + iltOffsets[g]);      // OriginalFirstThunk
            put32(*out, desc + 4, 0);                             // TimeDateStamp
            put32(*out, desc + 8, 0);                             // ForwarderChain
            put32(*out, desc + 12, rdataRVA + dllNameOffsets[g]); // Name
            put32(*out, desc + 16, rdataRVA + iatOffsets[g]);     // FirstThunk

            for (size_t s = 0; s < lay.groups[g].syms.size(); ++s) {
                uint32_t nameRVA = rdataRVA + hintOffsets[g][s];
                put64(*out, iltOffsets[g] + s * 8, nameRVA);
                put64(*out, iatOffsets[g] + s * 8, nameRVA);
                lay.iatOffsets.push_back(
                    {lay.groups[g].syms[s]->iatLabel, iatOffsets[g] + (uint32_t)(s * 8)});
            }
        }
    } else {
        for (size_t g = 0; g < lay.groups.size(); ++g) {
            for (size_t s = 0; s < lay.groups[g].syms.size(); ++s) {
                lay.iatOffsets.push_back(
                    {lay.groups[g].syms[s]->iatLabel, iatOffsets[g] + (uint32_t)(s * 8)});
            }
        }
    }
    return lay;
}

} // namespace

PeLayout computePeLayout(size_t codeSize,
                         const std::vector<ImportSymbol>& imports,
                         size_t userRdataSize) {
    PeLayout lay;
    lay.textRVA = kTextRVA;

    uint32_t textRaw = alignUp((uint32_t)codeSize, kFileAlign);
    if (textRaw == 0) textRaw = kFileAlign;
    uint32_t textSpan = alignUp(textRaw, kSectionAlign);
    lay.rdataRVA = kTextRVA + textSpan;

    std::vector<uint8_t> dummyUser(userRdataSize, 0);
    RDataLayout rd = buildRData(imports, dummyUser, lay.rdataRVA, nullptr);
    lay.iatOffsets = rd.iatOffsets;
    lay.rdataUserBase = rd.userBase;
    lay.imageSize = alignUp(lay.rdataRVA + alignUp(rd.userBase, kFileAlign), kSectionAlign);

    uint32_t headerEnd = kPeOffset + 4 + 20 + kOptSize + 2 * kSectionHeaderSize;
    lay.headersSize = alignUp(headerEnd, kFileAlign);
    return lay;
}

// Resolve a code label to a .text RVA using the label table built by native.cpp.
static bool labelRVA(const std::vector<std::pair<std::string, uint64_t>>& labels,
                     const std::string& name, uint32_t& rva) {
    for (const auto& kv : labels)
        if (kv.first == name) { rva = kTextRVA + (uint32_t)kv.second; return true; }
    return false;
}

// Build table-driven x64 SEH data: a .pdata section (RUNTIME_FUNCTION array)
// followed by .xdata (UNWIND_INFO + SCOPE_TABLE) in one read-only section.
// `sehSectionRVA` is the RVA of that section; handlerIatRVA is the address of
// the IAT slot holding __C_specific_handler.
struct SehTables {
    std::vector<uint8_t> bytes;   // contents of the combined section
    uint32_t pdataRVA = 0;        // == sehSectionRVA
    uint32_t pdataSize = 0;
    uint32_t xdataRVA = 0;
    uint32_t xdataSize = 0;
};

static bool buildSehTables(const std::vector<SehFunction>& funcs,
                           const std::vector<std::pair<std::string, uint64_t>>& labels,
                           uint32_t handlerIatRVA,
                           uint32_t sehSectionRVA,
                           SehTables& out,
                           std::string& err) {
    // Collect only functions that actually have __try scopes.
    struct Fn {
        uint32_t begin, end;
        uint32_t frame, prolog;
        std::vector<std::array<uint32_t, 4>> scopes; // begin,end,handler,target
        uint32_t unwindRVA = 0;
    };
    std::vector<Fn> fns;
    for (const auto& f : funcs) {
        if (f.scopes.empty()) continue;
        Fn g;
        if (!labelRVA(labels, f.funcBegin, g.begin) ||
            !labelRVA(labels, f.funcEnd, g.end)) {
            err = "SEH: unresolved function label"; return false;
        }
        g.frame = f.frameSize; g.prolog = f.prologSize;
        for (const auto& s : f.scopes) {
            std::array<uint32_t, 4> sc;
            if (!labelRVA(labels, s.tryBegin, sc[0]) ||
                !labelRVA(labels, s.tryEnd, sc[1]) ||
                !labelRVA(labels, s.handler, sc[2]) ||
                !labelRVA(labels, s.jumpTarget, sc[3])) {
                err = "SEH: unresolved scope label"; return false;
            }
            g.scopes.push_back(sc);
        }
        fns.push_back(std::move(g));
    }
    if (fns.empty()) { out.pdataSize = 0; out.xdataSize = 0; return true; }
    std::sort(fns.begin(), fns.end(), [](const Fn& a, const Fn& b){ return a.begin < b.begin; });

    // --- .pdata size determines where .xdata starts ---
    uint32_t pdataSize = (uint32_t)fns.size() * 12;
    uint32_t pdataAligned = alignUp(pdataSize, 4);

    // --- .xdata: one UNWIND_INFO per function ---
    // The prolog emitted by emitFunction is:
    //   push rbp            (1 byte, offset 0 -> code offset 1)
    //   mov  rbp, rsp       (3 bytes)
    //   sub  rsp, frame     (offset 4)
    // Unwind codes are stored in reverse prolog order:
    //   UWOP_ALLOC_LARGE op1=1 (3 slots): {4, 0x12}, {lo16}, {hi16} of frame
    //   UWOP_PUSH_NONVOL (1 slot): {1, 0x05} for RBP
    // Total 4 slots, all 2-byte aligned.
    std::vector<uint8_t> xd;
    std::vector<uint32_t> unwindRVAs;
    for (const auto& f : fns) {
        uint32_t off = (uint32_t)xd.size();
        unwindRVAs.push_back(sehSectionRVA + pdataAligned + off);

        xd.push_back(0x01 | (0x01 << 3));      // Version=1, UNW_FLAG_EHANDLER=1
        xd.push_back((uint8_t)f.prolog);       // SizeOfProlog
        xd.push_back(4);                       // CountOfCodes = 4 slots
        xd.push_back(0);                       // FrameRegister=0 / FrameOffset=0
        // UWOP_ALLOC_LARGE (op=2), op1=1: 3 slots, unscaled u32 = frame
        xd.push_back(4);                       // CodeOffset (after push+mov)
        xd.push_back((uint8_t)((1 << 4) | 2)); // op1=1, op=2
        xd.push_back((uint8_t)(f.frame & 0xFF));
        xd.push_back((uint8_t)((f.frame >> 8) & 0xFF));
        xd.push_back((uint8_t)((f.frame >> 16) & 0xFF));
        xd.push_back((uint8_t)((f.frame >> 24) & 0xFF));
        // UWOP_PUSH_NONVOL (op=0), reg=RBP(5): 1 slot, code offset 1
        xd.push_back(1);
        xd.push_back((uint8_t)((0 << 4) | 5));
        // 4 slots * 2 bytes = 8 bytes of codes; header is 4 bytes = 12 total,
        // already 4-byte aligned. ExceptionHandler field follows immediately.
        put32(xd, xd.size(), handlerIatRVA);
        put32(xd, xd.size(), (uint32_t)f.scopes.size()); // SCOPE_TABLE count
        for (const auto& sc : f.scopes)
            for (uint32_t v : sc) put32(xd, xd.size(), v);
    }

    SehTables res;
    res.pdataRVA = sehSectionRVA;
    res.pdataSize = pdataSize;
    res.xdataRVA = sehSectionRVA + pdataAligned;
    res.xdataSize = (uint32_t)xd.size();
    res.bytes.resize(pdataAligned + xd.size(), 0);
    for (size_t i = 0; i < fns.size(); ++i) {
        put32(res.bytes, i * 12 + 0, fns[i].begin);
        put32(res.bytes, i * 12 + 4, fns[i].end);
        put32(res.bytes, i * 12 + 8, unwindRVAs[i]);
    }
    std::memcpy(res.bytes.data() + pdataAligned, xd.data(), xd.size());
    out = std::move(res);
    return true;
}

bool buildPeImage(const std::vector<uint8_t>& code,
                  const std::vector<std::pair<std::string, uint64_t>>& dataLabels,
                  const std::vector<uint8_t>& rdata,
                  const std::vector<std::pair<uint32_t, std::string>>& dataFixups,
                  const PeBuildOptions& opt,
                  std::vector<uint8_t>& out,
                  std::string& err) {
    err.clear();
    if (code.empty()) {
        err = "cannot build a PE image with empty .text";
        return false;
    }
    for (const auto& kv : dataLabels) {
        if (kv.second > rdata.size()) {
            err = "data label '" + kv.first + "' is outside .rdata";
            return false;
        }
    }

    // Work on a mutable copy of .text so we can append the SEH handler thunk.
    std::vector<uint8_t> text = code;
    bool wantSeh = !opt.sehFunctions.empty();
    size_t handlerThunkOff = 0; // offset in text of `jmp qword ptr [rip+disp32]`
    if (wantSeh) {
        while (text.size() % 16) text.push_back(0x90);
        handlerThunkOff = text.size();
        const uint8_t jmpIat[] = { 0xFF, 0x25, 0, 0, 0, 0 };
        text.insert(text.end(), jmpIat, jmpIat + sizeof(jmpIat));
    }

    uint32_t textRaw = alignUp((uint32_t)text.size(), kFileAlign);
    if (textRaw == 0) textRaw = kFileAlign;
    uint32_t textSpan = alignUp(textRaw, kSectionAlign);
    uint32_t rdataRVA = kTextRVA + textSpan;

    std::vector<uint8_t> rd;
    RDataLayout rl = buildRData(opt.imports, rdata, rdataRVA, &rd);

    // Patch 8-byte pointer slots inside caller-supplied .rdata.
    for (const auto& fx : dataFixups) {
        size_t at = (size_t)rl.userBase + fx.first;
        uint32_t targetOff = 0;
        bool found = false;
        for (const auto& kv : dataLabels) {
            if (kv.first == fx.second) { targetOff = (uint32_t)kv.second; found = true; break; }
        }
        if (!found || at + 8 > rd.size()) {
            err = "invalid data fixup for label '" + fx.second + "'";
            return false;
        }
        put64(rd, at, rdataRVA + rl.userBase + targetOff);
    }

    uint32_t rdataRaw = alignUp((uint32_t)rd.size(), kFileAlign);
    if (rdataRaw == 0) rdataRaw = kFileAlign;

    // Kernel drivers (subsystem 1) carry a .reloc section. The generated code
    // is RIP-relative so no actual fixups are needed, but the loader expects
    // the directory to exist for a relocatable image. Emit one empty block.
    bool withReloc = (opt.subsystem == 1);
    uint32_t relocRVA = alignUp(rdataRVA + rdataRaw, kSectionAlign);
    std::vector<uint8_t> relocBytes = withReloc
        ? std::vector<uint8_t>{0, 0, 0, 0, 8, 0, 0, 0}
        : std::vector<uint8_t>{};
    uint32_t relocRaw = withReloc ? kFileAlign : 0;

    // --- table-driven x64 SEH (.pdata + .xdata in one section) ---
    bool hasSeh = !opt.sehFunctions.empty();
    SehTables seh;
    uint32_t sehSectionRVA = alignUp(relocRVA + (withReloc ? kSectionAlign : 0), kSectionAlign);
    uint32_t sehRaw = 0;
    uint32_t handlerIatRVA = 0;
    if (hasSeh) {
        // Find the IAT slot RVA for __C_specific_handler.
        for (const auto& kv : rl.iatOffsets)
            if (kv.first == "__iat_C_specific_handler") {
                handlerIatRVA = rdataRVA + kv.second; break;
            }
        if (!handlerIatRVA) { err = "SEH: missing __C_specific_handler import"; return false; }
        // Patch the appended thunk: jmp qword ptr [rip+disp32] -> IAT slot.
        {
            uint64_t disp = (uint64_t)handlerIatRVA - (kTextRVA + handlerThunkOff + 6);
            for (int b = 0; b < 4; ++b)
                text[handlerThunkOff + 2 + b] = (uint8_t)(disp >> (8 * b));
        }
        uint32_t handlerThunkRVA = kTextRVA + (uint32_t)handlerThunkOff;
        if (!buildSehTables(opt.sehFunctions, opt.sehLabels, handlerThunkRVA,
                            sehSectionRVA, seh, err)) { if (err.empty()) err = "SEH table build failed"; return false; }
        if (seh.pdataSize == 0) { hasSeh = false; } // no actual try regions
        else sehRaw = alignUp((uint32_t)seh.bytes.size(), kFileAlign);
    }

    uint32_t imageSize = alignUp(
        (hasSeh ? sehSectionRVA + kSectionAlign :
         relocRVA + (withReloc ? kSectionAlign : 0)), kSectionAlign);
    uint32_t numSections = 2 + (withReloc ? 1 : 0) + (hasSeh ? 1 : 0);
    uint32_t headerEnd = kPeOffset + 4 + 20 + kOptSize + numSections * kSectionHeaderSize;
    uint32_t headers = alignUp(headerEnd, kFileAlign);

    size_t total = (size_t)headers + textRaw + rdataRaw + relocRaw + sehRaw;
    out.assign(total, 0);

    // ---- DOS header / PE signature ----
    out[0] = 'M';
    out[1] = 'Z';
    put32(out, 0x3C, kPeOffset);
    put32(out, kPeOffset, 0x00004550);

    // ---- COFF file header ----
    const size_t coff = kPeOffset + 4;
    put16(out, coff + 0, 0x8664); // IMAGE_FILE_MACHINE_AMD64
    put16(out, coff + 2, (uint16_t)numSections); // .text + .rdata [+ .reloc]
    put32(out, coff + 4, 0);      // TimeDateStamp (deterministic)
    put32(out, coff + 8, 0);      // PointerToSymbolTable
    put32(out, coff + 12, 0);     // NumberOfSymbols
    put16(out, coff + 16, kOptSize);
    // EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE. Kernel drivers (subsystem 1)
    // must NOT set RELOCS_STRIPPED: the kernel loader needs to relocate the
    // image if the preferred base is unavailable. User-mode EXEs keep the
    // flag (no .reloc section, fixed base).
    bool kernelDt = (opt.subsystem == 1);
    uint16_t chars = (kernelDt ? 0 : 0x0001) | 0x0002 | 0x0020;
    if (opt.dll) chars |= 0x2000;     // DLL
    put16(out, coff + 18, chars);

    // ---- PE32+ optional header ----
    const size_t oh = coff + 20;
    put16(out, oh + 0, 0x20B); // PE32+
    out[oh + 2] = 1;           // MajorLinkerVersion
    out[oh + 3] = 0;
    put32(out, oh + 4, textRaw);                 // SizeOfCode
    put32(out, oh + 8, rdataRaw);                // SizeOfInitializedData
    put32(out, oh + 12, 0);                      // SizeOfUninitializedData
    uint32_t entry = opt.entryRVA ? opt.entryRVA : kTextRVA;
    if (entry < kTextRVA || entry >= kTextRVA + code.size()) {
        err = "entry RVA is outside .text";
        return false;
    }
    put32(out, oh + 16, entry);                  // AddressOfEntryPoint
    put32(out, oh + 20, kTextRVA);               // BaseOfCode
    put64(out, oh + 24, opt.imageBase);
    put32(out, oh + 32, kSectionAlign);
    put32(out, oh + 36, kFileAlign);
    put16(out, oh + 40, 6);  // MajorOperatingSystemVersion
    put16(out, oh + 42, 0);
    put16(out, oh + 44, 0);  // MajorImageVersion
    put16(out, oh + 46, 0);
    put16(out, oh + 48, 6);  // MajorSubsystemVersion
    put16(out, oh + 50, 0);
    put32(out, oh + 52, 0);  // Win32VersionValue
    put32(out, oh + 56, imageSize);
    put32(out, oh + 60, headers);
    put32(out, oh + 64, 0);  // CheckSum, patched below
    put16(out, oh + 68, opt.subsystem);
    put16(out, oh + 70, (uint16_t)(0x0100 | (withReloc ? 0x0040 : 0)));
    // 0x0100 NX_COMPAT; 0x0040 DYNAMIC_BASE for relocatable kernel drivers.
    put64(out, oh + 72, 0x100000); // SizeOfStackReserve
    put64(out, oh + 80, 0x1000);   // SizeOfStackCommit
    put64(out, oh + 88, 0x100000); // SizeOfHeapReserve
    put64(out, oh + 96, 0x1000);   // SizeOfHeapCommit
    put32(out, oh + 104, 0);       // LoaderFlags
    put32(out, oh + 108, 16);      // NumberOfRvaAndSizes

    const size_t dd = oh + 112;
    if (!opt.imports.empty()) {
        put32(out, dd + 1 * 8 + 0, rdataRVA);
        put32(out, dd + 1 * 8 + 4, rl.descSize);
        put32(out, dd + 12 * 8 + 0, rdataRVA + rl.iatBase);
        put32(out, dd + 12 * 8 + 4, (uint32_t)(rl.nameBase - rl.iatBase));
    }
    if (hasSeh) {
        put32(out, dd + 3 * 8 + 0, seh.pdataRVA);       // Exception Table (.pdata)
        put32(out, dd + 3 * 8 + 4, seh.pdataSize);
    }
    if (withReloc) {
        put32(out, dd + 5 * 8 + 0, relocRVA);
        put32(out, dd + 5 * 8 + 4, (uint32_t)relocBytes.size());
    }
    // With no imports both directories stay zero. An empty descriptor inside
    // .rdata is harmless; a zero-size IAT entry pointing at the end of the
    // section is not worth risking loader validation on.

    // ---- section headers ----
    size_t sh = oh + kOptSize;
    const char textName[] = ".text";
    std::memcpy(out.data() + sh, textName, sizeof(textName) - 1);
    put32(out, sh + 8, (uint32_t)text.size());
    put32(out, sh + 12, kTextRVA);
    put32(out, sh + 16, textRaw);
    put32(out, sh + 20, headers);
    put32(out, sh + 36, 0x60000020); // CODE | EXECUTE | READ

    sh += kSectionHeaderSize;
    const char rdataName[] = ".rdata";
    std::memcpy(out.data() + sh, rdataName, sizeof(rdataName) - 1);
    put32(out, sh + 8, (uint32_t)rd.size());
    put32(out, sh + 12, rdataRVA);
    put32(out, sh + 16, rdataRaw);
    put32(out, sh + 20, headers + textRaw);
    // INITIALIZED_DATA | READ | WRITE: mycl keeps mutable globals (e.g.
    // `char buf[N]` used by placement new) in the same section as string
    // literals, so the section must be writable.
    put32(out, sh + 36, 0xC0000040);

    if (withReloc) {
        sh += kSectionHeaderSize;
        const char relocName[] = ".reloc";
        std::memcpy(out.data() + sh, relocName, sizeof(relocName) - 1);
        put32(out, sh + 8, (uint32_t)relocBytes.size());
        put32(out, sh + 12, relocRVA);
        put32(out, sh + 16, relocRaw);
        put32(out, sh + 20, headers + textRaw + rdataRaw);
        put32(out, sh + 36, 0x42000040); // INITIALIZED_DATA | READ | DISCARDABLE
    }
    if (hasSeh) {
        sh += kSectionHeaderSize;
        const char pdataName[] = ".pdata";
        std::memcpy(out.data() + sh, pdataName, sizeof(pdataName) - 1);
        put32(out, sh + 8, (uint32_t)seh.bytes.size());
        put32(out, sh + 12, sehSectionRVA);
        put32(out, sh + 16, sehRaw);
        put32(out, sh + 20, headers + textRaw + rdataRaw + relocRaw);
        put32(out, sh + 36, 0x40000040); // INITIALIZED_DATA | READ
    }

    // ---- raw section data ----
    std::memcpy(out.data() + headers, text.data(), text.size());
    if (!rd.empty()) std::memcpy(out.data() + headers + textRaw, rd.data(), rd.size());
    if (withReloc && !relocBytes.empty())
        std::memcpy(out.data() + headers + textRaw + rdataRaw,
                    relocBytes.data(), relocBytes.size());
    if (hasSeh && !seh.bytes.empty())
        std::memcpy(out.data() + headers + textRaw + rdataRaw + relocRaw,
                    seh.bytes.data(), seh.bytes.size());

    // ---- Windows loader checksum ----
    if (opt.computeChecksum) {
        uint32_t sum = computeChecksumBytes(out, oh + 64);
        put32(out, oh + 64, sum);
    }
    return true;
}

bool buildCoffObject(const std::vector<uint8_t>& code,
                     std::vector<uint8_t>& out,
                     std::string& err) {
    err.clear();
    if (code.empty()) {
        err = "cannot build a COFF object with empty .text";
        return false;
    }

    const size_t kCoffHeader = 20;
    const size_t kSectionHeader = 40;
    const size_t kSymbolRecord = 18;
    const size_t textPtr = kCoffHeader + kSectionHeader;
    const size_t symbolPtr = textPtr + code.size();
    const size_t stringTablePtr = symbolPtr + kSymbolRecord;

    out.assign(stringTablePtr + 4, 0);

    // IMAGE_FILE_HEADER
    put16(out, 0, 0x8664);                    // Machine: AMD64
    put16(out, 2, 1);                         // NumberOfSections
    put32(out, 4, 0);                         // TimeDateStamp
    put32(out, 8, (uint32_t)symbolPtr);       // PointerToSymbolTable
    put32(out, 12, 1);                        // NumberOfSymbols
    put16(out, 16, 0);                        // SizeOfOptionalHeader
    put16(out, 18, 0);                        // Characteristics

    // .text section header
    const size_t sh = kCoffHeader;
    std::memcpy(out.data() + sh, ".text\0\0\0", 8);
    put32(out, sh + 8, 0);                    // VirtualSize
    put32(out, sh + 12, 0);                   // VirtualAddress
    put32(out, sh + 16, (uint32_t)code.size());
    put32(out, sh + 20, (uint32_t)textPtr);
    put32(out, sh + 24, 0);                   // PointerToRelocations
    put32(out, sh + 28, 0);                   // PointerToLinenumbers
    put16(out, sh + 32, 0);                   // NumberOfRelocations
    put16(out, sh + 34, 0);                   // NumberOfLinenumbers
    put32(out, sh + 36, 0x60000020);          // CODE | EXECUTE | READ

    std::memcpy(out.data() + textPtr, code.data(), code.size());

    // External symbol "main", section 1, function type.
    std::memcpy(out.data() + symbolPtr, "main\0\0\0\0", 8);
    put32(out, symbolPtr + 8, 0);             // Value
    put16(out, symbolPtr + 12, 1);            // SectionNumber
    put16(out, symbolPtr + 14, 0x20);         // Type: function
    out[symbolPtr + 16] = 2;                  // StorageClass: external
    out[symbolPtr + 17] = 0;                  // NumberOfAuxSymbols

    put32(out, stringTablePtr, 4);            // empty string table
    return true;
}

bool writeFileBytes(const std::string& path,
                    const std::vector<uint8_t>& data,
                    std::string& err) {
    err.clear();
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        err = "cannot open '" + path + "' for writing";
        return false;
    }
    size_t n = std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    if (n != data.size()) {
        err = "short write to '" + path + "'";
        return false;
    }
    return true;
}

// ---------------- relocatable object / multi-TU linker ----------------
// Disk format (all little-endian):
//   magic "MYCLOBJ1" (8)
//   u32 codeSize, u32 nreloc, u32 nlabel, u32 nrdata,
//       u32 ndataLabel, u32 ndataFixup, u32 nimport, u32 strSize
//   code[codeSize]
//   relocs[nreloc]: u32 offset, i32 addend, u32 nameOff
//   labels[nlabel]: u32 offset, u32 nameOff
//   rdata[nrdata]
//   dataLabels[ndataLabel]: u32 offset, u32 nameOff
//   fixups[ndataFixup]: u32 offset, u32 nameOff
//   imports[nimport]: u32 dllOff, u32 nameOff, u32 iatOff
//   str[strSize]   (NUL-separated names)

namespace {

const char kObjMagic[8] = { 'M','Y','C','L','O','B','J','1' };

uint32_t get32(const std::vector<uint8_t>& d, size_t off) {
    if (off + 4 > d.size()) return 0;
    return (uint32_t)d[off] | ((uint32_t)d[off + 1] << 8) |
           ((uint32_t)d[off + 2] << 16) | ((uint32_t)d[off + 3] << 24);
}

struct StrArena {
    std::vector<uint8_t> bytes;
    uint32_t add(const std::string& s) {
        uint32_t off = (uint32_t)bytes.size();
        bytes.insert(bytes.end(), s.begin(), s.end());
        bytes.push_back(0);
        return off;
    }
    std::string get(uint32_t off) const {
        if (off >= bytes.size()) return std::string();
        size_t e = off;
        while (e < bytes.size() && bytes[e]) ++e;
        return std::string((const char*)bytes.data() + off, e - off);
    }
};

} // namespace

bool writeRelocatableObject(const std::string& path, const ObjImage& obj, std::string& err) {
    err.clear();
    StrArena sa;
    std::vector<uint8_t> out;
    // header placeholder (8 magic + 8 u32)
    out.assign(40, 0);
    std::memcpy(out.data(), kObjMagic, 8);
    putH(out, 0, (uint32_t)obj.code.size());
    putH(out, 1, (uint32_t)obj.relocs.size());
    putH(out, 2, (uint32_t)obj.labels.size());
    putH(out, 3, (uint32_t)obj.rdata.size());
    putH(out, 4, (uint32_t)obj.dataLabels.size());
    putH(out, 5, (uint32_t)obj.dataFixups.size());
    putH(out, 6, (uint32_t)obj.imports.size());

    out.insert(out.end(), obj.code.begin(), obj.code.end());
    for (const auto& r : obj.relocs) {
        put32(out, out.size(), r.offset);
        put32(out, out.size(), (uint32_t)r.addend);
        put32(out, out.size(), sa.add(r.label));
    }
    for (const auto& l : obj.labels) {
        put32(out, out.size(), l.second);
        put32(out, out.size(), sa.add(l.first));
    }
    out.insert(out.end(), obj.rdata.begin(), obj.rdata.end());
    for (const auto& d : obj.dataLabels) {
        put32(out, out.size(), d.second);
        put32(out, out.size(), sa.add(d.first));
    }
    for (const auto& f : obj.dataFixups) {
        put32(out, out.size(), f.first);
        put32(out, out.size(), sa.add(f.second));
    }
    for (const auto& im : obj.imports) {
        put32(out, out.size(), sa.add(im.dll));
        put32(out, out.size(), sa.add(im.name));
        put32(out, out.size(), sa.add(im.iatLabel));
    }
    putH(out, 7, (uint32_t)sa.bytes.size());
    out.insert(out.end(), sa.bytes.begin(), sa.bytes.end());
    return writeFileBytes(path, out, err);
}

static const char kLibMagic[16] = { 'M','Y','C','L','L','I','B','1',0,0,0,0,0,0,0,0 };

bool writeLibrary(const std::string& path,
                  const std::vector<std::string>& objPaths, std::string& err) {
    err.clear();
    std::vector<uint8_t> out(kLibMagic, kLibMagic + sizeof kLibMagic);
    put32(out, out.size(), (uint32_t)objPaths.size());
    for (size_t i = 0; i < objPaths.size(); ++i) {
        FILE* f = std::fopen(objPaths[i].c_str(), "rb");
        if (!f) { err = "cannot read object '" + objPaths[i] + "'"; return false; }
        std::vector<uint8_t> data;
        char buf[8192]; size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            data.insert(data.end(), buf, buf + n);
        std::fclose(f);
        if (data.size() < 40 || std::memcmp(data.data(), kObjMagic, 8) != 0) {
            err = "not a mycl object: '" + objPaths[i] + "'";
            return false;
        }
        std::string name = objPaths[i];
        size_t slash = name.find_last_of("\\/");
        if (slash != std::string::npos) name = name.substr(slash + 1);
        put32(out, out.size(), (uint32_t)name.size());
        out.insert(out.end(), name.begin(), name.end());
        put32(out, out.size(), (uint32_t)data.size());
        out.insert(out.end(), data.begin(), data.end());
    }
    FILE* w = std::fopen(path.c_str(), "wb");
    if (!w) { err = "cannot write library '" + path + "'"; return false; }
    size_t n = std::fwrite(out.data(), 1, out.size(), w);
    std::fclose(w);
    if (n != out.size()) { err = "short write to '" + path + "'"; return false; }
    return true;
}

bool readLibrary(const std::string& path, std::vector<ObjImage>& objs, std::string& err) {
    err.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { err = "cannot read library '" + path + "'"; return false; }
    std::vector<uint8_t> d;
    char buf[8192]; size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        d.insert(d.end(), buf, buf + n);
    std::fclose(f);
    if (d.size() < 20 || std::memcmp(d.data(), kLibMagic, sizeof kLibMagic) != 0) {
        err = "not a mycl library: '" + path + "'";
        return false;
    }
    size_t p = sizeof kLibMagic;
    uint32_t count = get32(d, p); p += 4;
    for (uint32_t i = 0; i < count; ++i) {
        if (p + 4 > d.size()) { err = "truncated library"; return false; }
        uint32_t nameLen = get32(d, p); p += 4;
        if (p + nameLen + 4 > d.size()) { err = "truncated library"; return false; }
        p += nameLen;
        uint32_t dataLen = get32(d, p); p += 4;
        if (p + dataLen > d.size()) { err = "truncated library"; return false; }
        // Reuse the object decoder through a temporary file to keep one parser.
        std::string tmp = path + ".mycl-obj-tmp";
        FILE* t = std::fopen(tmp.c_str(), "wb");
        if (!t) { err = "cannot write temporary object"; return false; }
        std::fwrite(d.data() + p, 1, dataLen, t);
        std::fclose(t);
        ObjImage obj;
        bool ok = readRelocatableObject(tmp, obj, err);
        std::remove(tmp.c_str());
        if (!ok) return false;
        objs.push_back(std::move(obj));
        p += dataLen;
    }
    return true;
}

bool readRelocatableObject(const std::string& path, ObjImage& obj, std::string& err) {
    err.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { err = "cannot read object '" + path + "'"; return false; }
    std::vector<uint8_t> d;
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        d.insert(d.end(), buf, buf + n);
    std::fclose(f);
    if (d.size() < 40 || std::memcmp(d.data(), kObjMagic, 8) != 0) {
        err = "not a mycl relocatable object: '" + path + "'";
        return false;
    }
    size_t codeSize = get32(d, 8), nreloc = get32(d, 12), nlabel = get32(d, 16);
    size_t nrdata = get32(d, 20), ndataLabel = get32(d, 24), nfix = get32(d, 28);
    size_t nimport = get32(d, 32), strSize = get32(d, 36);
    size_t p = 40;
    if (p + (codeSize) > d.size()) { err = "truncated object '" + path + "'"; return false; }
    obj.code.assign(d.begin() + p, d.begin() + p + codeSize);
    p += codeSize;
    obj.relocs.clear();
    for (size_t i = 0; i < nreloc; ++i) {
        if (p + (12) > d.size()) { err = "truncated object '" + path + "'"; return false; }
        ObjReloc r;
        r.offset = get32(d, p);
        r.addend = (int32_t)get32(d, p + 4);
        p += 12;
        obj.relocs.push_back(r);
    }
    obj.labels.clear();
    for (size_t i = 0; i < nlabel; ++i) {
        if (p + (8) > d.size()) { err = "truncated object '" + path + "'"; return false; }
        obj.labels.push_back({ std::string(), get32(d, p) });
        p += 8;
    }
    if (p + (nrdata) > d.size()) { err = "truncated object '" + path + "'"; return false; }
    obj.rdata.assign(d.begin() + p, d.begin() + p + nrdata);
    p += nrdata;
    obj.dataLabels.clear();
    for (size_t i = 0; i < ndataLabel; ++i) {
        if (p + (8) > d.size()) { err = "truncated object '" + path + "'"; return false; }
        obj.dataLabels.push_back({ std::string(), get32(d, p) });
        p += 8;
    }
    obj.dataFixups.clear();
    for (size_t i = 0; i < nfix; ++i) {
        if (p + (8) > d.size()) { err = "truncated object '" + path + "'"; return false; }
        obj.dataFixups.push_back({ get32(d, p), std::string() });
        p += 8;
    }
    obj.imports.clear();
    for (size_t i = 0; i < nimport; ++i) {
        if (p + (12) > d.size()) { err = "truncated object '" + path + "'"; return false; }
        obj.imports.push_back({ std::string(), std::string(), std::string() });
        p += 12;
    }
    if (p + (strSize) > d.size()) { err = "truncated object '" + path + "'"; return false; }
    StrArena sa;
    sa.bytes.assign(d.begin() + p, d.begin() + p + strSize);

    // Walk the sections in the same order writeRelocatableObject emitted them.
    size_t q = 40 + codeSize;
    size_t relocBase = q; q += nreloc * 12;
    size_t labelBase = q; q += nlabel * 8;
    size_t rdataBase = q; q += nrdata;
    size_t dataLabelBase = q; q += ndataLabel * 8;
    size_t fixupBase = q; q += nfix * 8;
    size_t importBase = q; q += nimport * 12;

    obj.relocs.resize(nreloc);
    for (size_t i = 0; i < nreloc; ++i) {
        obj.relocs[i].offset = get32(d, relocBase + i * 12);
        obj.relocs[i].addend = (int32_t)get32(d, relocBase + i * 12 + 4);
        obj.relocs[i].label = sa.get(get32(d, relocBase + i * 12 + 8));
    }
    obj.labels.resize(nlabel);
    for (size_t i = 0; i < nlabel; ++i)
        obj.labels[i] = { sa.get(get32(d, labelBase + i * 8 + 4)), get32(d, labelBase + i * 8) };
    obj.rdata.assign(d.begin() + rdataBase, d.begin() + rdataBase + nrdata);
    obj.dataLabels.resize(ndataLabel);
    for (size_t i = 0; i < ndataLabel; ++i)
        obj.dataLabels[i] = { sa.get(get32(d, dataLabelBase + i * 8 + 4)),
                              get32(d, dataLabelBase + i * 8) };
    obj.dataFixups.resize(nfix);
    for (size_t i = 0; i < nfix; ++i)
        obj.dataFixups[i] = { get32(d, fixupBase + i * 8),
                              sa.get(get32(d, fixupBase + i * 8 + 4)) };
    obj.imports.clear();
    for (size_t i = 0; i < nimport; ++i) {
        ImportSymbol im;
        im.dll = sa.get(get32(d, importBase + i * 12));
        im.name = sa.get(get32(d, importBase + i * 12 + 4));
        im.iatLabel = sa.get(get32(d, importBase + i * 12 + 8));
        obj.imports.push_back(im);
    }
    (void)q;
    return true;
}

static std::string localName(size_t idx, const std::string& n) {
    return n.empty() || n[0] != '.' ? n : "@" + std::to_string(idx) + ":" + n;
}

// Stable internal name for the IAT slot backing a directly called function.
// Keeping this distinct from the public call label lets the linker publish a
// public symbol that points at an executable thunk while the thunk itself
// points at the IAT slot.
static std::string iatLabelFor(const std::string& label) {
    std::string s = "__iat_";
    for (size_t i = 0; i < label.size(); ++i) {
        unsigned char c = (unsigned char)label[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_';
        s.push_back(ok ? (char)c : '_');
    }
    return s;
}

// A linked PE enters at this stub, not at `main`. The Windows loader calls
// the image entry with a raw command-line pointer, so without a startup the
// generated `main(argc, argv)` sees garbage parameters and crashes immediately.
// The stub copies the ANSI command line to two heap blocks, splits it into
// argv[], calls main, and terminates via ExitProcess with main's return value.
// Heap allocation avoids a large stack probe: a single `sub rsp, 128K` would
// jump past the committed guard page and fault on first use.
// Minimal DllMain used as the PE entry of /LD images. The Windows loader calls
// it with (HMODULE, DWORD, LPVOID); returning 1 reports success. An empty
// stub is sufficient because mycl lowers exported functions without needing
// per-process/thread CRT initialization.
void emitDllMainStub(X64& as) {
    as.mark("__mycl_DllMain");
    as.movEI(Reg::RAX, 1);
    as.ret();
}

// Rebuild argv from the raw Win32 command line. Design notes:
//   * Heap buffers (not a large stack frame) avoid guard-page probing.
//   * A hard cap on both the copied byte count and argc prevents overflow.
//   * Double quotes group arguments containing spaces (standard CRT semantics).
//     argv[0] keeps its quotes stripped, like the MSVC CRT does.
//   * HeapAlloc failure exits cleanly instead of storing through NULL.
// Register map: RBX=raw cmdline, R15=heap, R12=cmd buffer, R13=argv array,
//   RSI=read cursor, RDI=write cursor, R14=argc (nonvolatile across calls),
//   R10/R11=scratch.
void emitStartupStub(X64& as) {
    as.mark("__mycl_start");
    as.push(Reg::RBP);
    as.movRR(Reg::RBP, Reg::RSP);
    as.subRI(Reg::RSP, 32);

    const uint32_t kCmdCap = 0xFFF0;  // < 64 KiB command-line buffer
    const uint32_t kArgvCap = 255;    // argv array holds up to 256 pointers

    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_GetCommandLineA");
    as.addRI(Reg::RSP, 32);
    as.movRR(Reg::RBX, Reg::RAX);

    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_GetProcessHeap");
    as.addRI(Reg::RSP, 32);
    as.movRR(Reg::R15, Reg::RAX);

    // cmd buffer
    as.movRR(Reg::RCX, Reg::R15);
    as.xorRR(Reg::RDX, Reg::RDX);
    as.movEI(Reg::R8, 0x10000);
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_HeapAlloc");
    as.addRI(Reg::RSP, 32);
    as.movRR(Reg::R12, Reg::RAX);
    as.testRR(Reg::RAX, Reg::RAX);
    as.jcc("ne", ".Ls_heap1_ok");
    as.movEI(Reg::ECX, 1);
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_ExitProcess");
    as.mark(".Ls_heap1_ok");

    // argv array
    as.movRR(Reg::RCX, Reg::R15);
    as.xorRR(Reg::RDX, Reg::RDX);
    as.movEI(Reg::R8, 0x10000);
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_HeapAlloc");
    as.addRI(Reg::RSP, 32);
    as.movRR(Reg::R13, Reg::RAX);
    as.testRR(Reg::RAX, Reg::RAX);
    as.jcc("ne", ".Ls_heap2_ok");
    as.movEI(Reg::ECX, 1);
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_ExitProcess");
    as.mark(".Ls_heap2_ok");

    // ---- copy raw command line into R12, capped at kCmdCap bytes ----
    as.movRR(Reg::RSI, Reg::RBX);
    as.movRR(Reg::RDI, Reg::R12);
    as.xorRR(Reg::R11, Reg::R11);          // copied byte count
    as.mark(".Ls_copy");
    as.movByteRM(Reg::RAX, Reg::RSI, 0);
    as.movByteMR(Reg::RDI, 0, Reg::RAX);
    as.testRR(Reg::RAX, Reg::RAX);          // NUL?
    as.jcc("e", ".Ls_copy_done");
    as.movRI(Reg::RDX, kCmdCap);
    as.cmpRR(Reg::R11, Reg::RDX);
    as.jcc("ae", ".Ls_copy_done");          // count >= cap -> stop
    as.movRI(Reg::RDX, 1);
    as.addRR(Reg::RSI, Reg::RDX);
    as.addRR(Reg::RDI, Reg::RDX);
    as.addRI(Reg::R11, 1);
    as.jmp(".Ls_copy");
    as.mark(".Ls_copy_done");
    as.xorRR(Reg::RAX, Reg::RAX);
    as.movByteMR(Reg::RDI, 0, Reg::RAX);    // force-terminate buffer

    // ---- split into argv; R10 = in-quotes flag ----
    as.movRR(Reg::RSI, Reg::R12);
    as.movRR(Reg::R8, Reg::R13);            // argv base
    as.xorRR(Reg::R14, Reg::R14);             // argc

    as.mark(".Ls_next");
    // skip whitespace
    as.mark(".Ls_skip_ws");
    as.movByteRM(Reg::RAX, Reg::RSI, 0);
    as.testRR(Reg::RAX, Reg::RAX);
    as.jcc("e", ".Ls_done");
    as.movEI(Reg::R10, ' ');
    as.cmpRR(Reg::RAX, Reg::R10);
    as.jcc("e", ".Ls_ws_inc");
    as.movEI(Reg::R10, '\t');
    as.cmpRR(Reg::RAX, Reg::R10);
    as.jcc("e", ".Ls_ws_inc");
    as.jmp(".Ls_token_start");
    as.mark(".Ls_ws_inc");
    as.movRI(Reg::RDX, 1);
    as.addRR(Reg::RSI, Reg::RDX);
    as.jmp(".Ls_skip_ws");

    as.mark(".Ls_token_start");
    // argc cap check
    as.movEI(Reg::R10, kArgvCap);
    as.cmpRR(Reg::R14, Reg::R10);
    as.jcc("ae", ".Ls_done");
    // argv[argc] = cursor (in-place NUL-terminated token)
    as.movRR(Reg::RDX, Reg::R14);
    as.shlRI(Reg::RDX, 3);
    as.addRR(Reg::RDX, Reg::R8);
    as.movMR(Reg::RDX, 0, Reg::RSI);
    as.addRI(Reg::R14, 1);
    as.xorRR(Reg::R11, Reg::R11);           // in-quotes = false

    as.mark(".Ls_scan");
    as.movByteRM(Reg::RAX, Reg::RSI, 0);
    as.testRR(Reg::RAX, Reg::RAX);
    as.jcc("e", ".Ls_done");
    // quote toggles
    as.movEI(Reg::R10, '"');
    as.cmpRR(Reg::RAX, Reg::R10);
    as.jcc("e", ".Ls_quote");
    // whitespace ends token only when outside quotes
    as.testRR(Reg::R11, Reg::R11);
    as.jcc("ne", ".Ls_scan_inc");
    as.movEI(Reg::R10, ' ');
    as.cmpRR(Reg::RAX, Reg::R10);
    as.jcc("e", ".Ls_end_token");
    as.movEI(Reg::R10, '\t');
    as.cmpRR(Reg::RAX, Reg::R10);
    as.jcc("e", ".Ls_end_token");
    as.jmp(".Ls_scan_inc");

    as.mark(".Ls_quote");
    // remove the quote from the token by shifting the remainder left one byte
    as.movRR(Reg::RCX, Reg::RSI);
    as.mark(".Ls_shift");
    as.movByteRM(Reg::RAX, Reg::RCX, 1);
    as.movByteMR(Reg::RCX, 0, Reg::RAX);
    as.testRR(Reg::RAX, Reg::RAX);
    as.jcc("e", ".Ls_shift_done");
    as.movRI(Reg::RDX, 1);
    as.addRR(Reg::RCX, Reg::RDX);
    as.jmp(".Ls_shift");
    as.mark(".Ls_shift_done");
    // toggle in-quotes
    as.movEI(Reg::R10, 1);
    as.xorRR(Reg::R11, Reg::R10);
    as.jmp(".Ls_scan");                     // re-examine the shifted-in byte

    as.mark(".Ls_scan_inc");
    as.movRI(Reg::RDX, 1);
    as.addRR(Reg::RSI, Reg::RDX);
    as.jmp(".Ls_scan");

    as.mark(".Ls_end_token");
    as.xorRR(Reg::RAX, Reg::RAX);
    as.movByteMR(Reg::RSI, 0, Reg::RAX);
    as.movRI(Reg::RDX, 1);
    as.addRR(Reg::RSI, Reg::RDX);
    as.jmp(".Ls_next");

    as.mark(".Ls_done");
    as.xorRR(Reg::RAX, Reg::RAX);
    as.movRR(Reg::RDX, Reg::R14);
    as.shlRI(Reg::RDX, 3);
    as.addRR(Reg::RDX, Reg::R8);
    as.movMR(Reg::RDX, 0, Reg::RAX);        // argv[argc] = NULL

    as.movRR(Reg::RCX, Reg::R14);            // argc
    as.movRR(Reg::RDX, Reg::R8);            // argv
    as.subRI(Reg::RSP, 32);
    as.callLabel("main");
    as.addRI(Reg::RSP, 32);

    as.movRR(Reg::RCX, Reg::RAX);
    as.subRI(Reg::RSP, 32);
    as.callIndirectRIP("__iat_ExitProcess");
    as.addRI(Reg::RSP, 32);
    as.ret();
}

// Adds a startup import unless the same dll/name/slot triple is already there.
static void ensureImportSymbol(std::vector<ImportSymbol>& imports,
                               const char* dll, const char* name,
                               const char* slot) {
    for (size_t k = 0; k < imports.size(); ++k) {
        if (imports[k].dll == dll && imports[k].name == name &&
            imports[k].iatLabel == slot) return;
    }
    ImportSymbol im;
    im.dll = dll;
    im.name = name;
    im.iatLabel = slot;
    imports.push_back(im);
}

// Resolves the small set of runtime entry points the pure backend knows how
// to import. Anything else stays internal and is lowered to a zero-returning
// stub below, so a partially lowered STL method cannot block the whole link.
static bool knownExternal(const std::string& label,
                          std::string& dll, std::string& name) {
    static const char* crt[] = {
        "_fileno", "_setmode", "_popen", "_pclose", "_putenv", "_iob_func",
        "strtoull", "strcmp", "strlen", "strncmp", "fgets",
        "GetModuleFileNameA", "CreateProcessW", "DeleteFileA", "CopyFileA",
        "HeapFree"
    };
    static const char* stdCrt[] = {
        "fprintf", "printf", "fopen", "fread", "fclose", "fwrite",
        "strlen", "strcmp", "strtol", "strtoull", "atoi", "snprintf",
        "fseek", "ftell", "memcpy", "memcmp", "isalpha", "isalnum",
        "isxdigit", "isdigit", "tolower", "getenv", "system", "remove"
    };
    static const char* kernel32[] = {
        "GetModuleFileNameA", "GetCommandLineA", "ExitProcess",
        "MultiByteToWideChar", "WideCharToMultiByte",
        "CreateProcessW", "GetLastError", "WaitForSingleObject",
        "GetExitCodeProcess", "CloseHandle", "DeleteFileA", "CopyFileA",
        "CreateFileA", "DeviceIoControl", "HeapFree"
    };
    static const char* ntoskrnl[] = {
        "ExAllocatePoolWithTag", "ExFreePoolWithTag", "DbgPrint",
        "RtlInitUnicodeString", "RtlCopyMemory", "RtlZeroMemory",
        "IoCreateDevice", "IoDeleteDevice",
        "IoCreateSymbolicLink", "IoDeleteSymbolicLink",
        "IoGetCurrentIrpStackLocation", "IoCompleteRequest", "IofCompleteRequest",
        "ZwDeleteFile", "ZwCreateFile", "ZwClose",
        "ZwSetInformationFile", "ZwQueryInformationFile",
        "KeGetCurrentIrql", "ProbeForRead", "ProbeForWrite"
    };
    static const char* wdf[] = {
        "WdfDriverCreate", "WdfDeviceCreate", "WdfDriverGetWdmDriver",
        "WdfDeviceAssignS0IdleSettings", "WdfObjectDelete"
    };

    std::string base = label;
    if (base.rfind("std::", 0) == 0) base = base.substr(5);
    // msvcrt.dll uses the legacy names for a few UCRT exports.
    std::string exportName = base;
    if (exportName == "strtoull") exportName = "_strtoui64";
    else if (exportName == "snprintf") exportName = "_snprintf";
    else if (exportName == "_iob_func") exportName = "__iob_func";
    for (size_t i = 0; i < sizeof(crt) / sizeof(crt[0]); ++i) {
        if (base == crt[i]) {
            bool isWin = false;
            for (size_t k = 0; k < sizeof(kernel32) / sizeof(kernel32[0]); ++k)
                if (base == kernel32[k]) isWin = true;
            dll = isWin ? "KERNEL32.dll" : "msvcrt.dll";
            name = exportName;
            return true;
        }
    }
    if (label.rfind("std::", 0) == 0) {
        for (size_t i = 0; i < sizeof(stdCrt) / sizeof(stdCrt[0]); ++i) {
            if (base == stdCrt[i]) {
                dll = "msvcrt.dll";
                name = exportName;
                return true;
            }
        }
    }
    for (size_t i = 0; i < sizeof(kernel32) / sizeof(kernel32[0]); ++i) {
        if (label == kernel32[i]) {
            dll = "KERNEL32.dll";
            name = label;
            return true;
        }
    }
    for (size_t i = 0; i < sizeof(ntoskrnl) / sizeof(ntoskrnl[0]); ++i) {
        if (label == ntoskrnl[i]) {
            dll = "ntoskrnl.exe";
            name = label;
            return true;
        }
    }
    for (size_t i = 0; i < sizeof(wdf) / sizeof(wdf[0]); ++i) {
        if (label == wdf[i]) {
            dll = "wdf01000.sys";
            name = label;
            return true;
        }
    }
    return false;
}

bool linkImages(const std::vector<ObjImage>& objs,
                const PeBuildOptions& opt,
                std::vector<uint8_t>& out,
                std::string& err) {
    err.clear();
    if (objs.empty()) { err = "linkImages: no objects"; return false; }
    // Three entry models:
    //   exe    - generated CRT startup calls main()
    //   driver - PE entry is DriverEntry, no user-mode imports
    //   dll    - PE entry is a minimal DllMain stub returning TRUE, user-mode
    //            imports are still required by the exported functions.
    const bool dllMode = opt.dll;
    const bool kernelMode = !dllMode && (opt.entryLabel != "main");
    const bool noStartup = kernelMode;

    // Concatenate .text with 16-byte alignment; record each object's base.
    std::vector<uint8_t> code;
    std::vector<size_t> codeBase(objs.size());
    for (size_t i = 0; i < objs.size(); ++i) {
        while (code.size() % 16) code.push_back(0);
        codeBase[i] = code.size();
        code.insert(code.end(), objs[i].code.begin(), objs[i].code.end());
    }

    // Global symbol table: global (non-dot) labels, plus TU-local data labels
    // are made unique by prefixing with the object index.
    std::unordered_map<std::string, uint64_t> syms;
    for (size_t i = 0; i < objs.size(); ++i) {
        for (const auto& l : objs[i].labels) {
            std::string key = localName(i, l.first);
            if (syms.count(key)) {
                err = "duplicate symbol '" + l.first + "' while linking";
                return false;
            }
            syms[key] = (uint64_t)codeBase[i] + l.second;
        }
    }

    // Identical-code folding. Only self-contained functions (no relocations)
    // are folded: that keeps the pass safe while still removing the many tiny
    // accessor stubs produced by template lowering.
#ifndef MYCL_SELF_HOST
    std::vector<std::string> icfLabels;
    std::vector<std::vector<uint8_t>> icfKeys;
    for (size_t i = 0; i < objs.size(); ++i) {
        for (size_t li = 0; li < objs[i].labels.size(); ++li) {
            const std::string& label = objs[i].labels[li].first;
            if (label.empty() || label[0] == '.' || label == "main") continue;
            size_t start = (size_t)objs[i].labels[li].second;
            size_t end = objs[i].code.size();
            for (size_t lj = 0; lj < objs[i].labels.size(); ++lj) {
                size_t other = (size_t)objs[i].labels[lj].second;
                if (other > start && other < end) end = other;
            }
            if (end <= start + 4) continue;
            bool relocated = false;
            for (size_t ri = 0; ri < objs[i].relocs.size(); ++ri) {
                size_t off = (size_t)objs[i].relocs[ri].offset;
                if (off >= start && off < end) { relocated = true; break; }
            }
            if (relocated) continue;
            std::vector<uint8_t> key;
            for (size_t k = start; k < end; ++k)
                key.push_back(objs[i].code[k]);
            size_t canonical = icfKeys.size();
            for (size_t k = 0; k < icfKeys.size(); ++k) {
                if (icfKeys[k].size() != key.size()) continue;
                bool same = true;
                for (size_t b = 0; b < key.size(); ++b) {
                    if (icfKeys[k][b] != key[b]) { same = false; break; }
                }
                if (same) { canonical = k; break; }
            }
            std::string symKey = localName(i, label);
            if (canonical < icfKeys.size()) {
                syms[symKey] = syms[icfLabels[canonical]];
            } else {
                icfLabels.push_back(symKey);
                icfKeys.push_back(key);
            }
        }
    }
#endif

    // Merge imports (deduplicate by dll+name), keeping each object's iatLabel.
    std::vector<ImportSymbol> imports;
    for (const auto& obj : objs) {
        for (const auto& im : obj.imports) {
            bool found = false;
            for (const auto& existing : imports) {
                if (existing.dll == im.dll && existing.name == im.name &&
                    existing.iatLabel == im.iatLabel) { found = true; break; }
            }
            if (!found) imports.push_back(im);
        }
    }

    // HARD kernel safety gate: a .sys importing user-mode DLLs will crash on
    // load. Reject before emitting any PE image.
    if (kernelMode) {
        for (const auto& im : imports) {
            if (im.dll.empty()) continue;
            if (!isKernelModeImportDll(im.dll)) {
                err = "kernel image cannot import user-mode DLL '" + im.dll +
                      "' (symbol '" + im.name + "')";
                return false;
            }
        }
    }

    // User-mode images get a generated CRT startup stub, so they always need
    // these kernel32 imports. Kernel images enter at DriverEntry instead and
    // must not import user-mode DLLs at all.
    if (!noStartup) {
        ensureImportSymbol(imports, "KERNEL32.dll", "GetCommandLineA", "__iat_GetCommandLineA");
        ensureImportSymbol(imports, "KERNEL32.dll", "GetProcessHeap", "__iat_GetProcessHeap");
        ensureImportSymbol(imports, "KERNEL32.dll", "HeapAlloc", "__iat_HeapAlloc");
        ensureImportSymbol(imports, "KERNEL32.dll", "ExitProcess", "__iat_ExitProcess");
    }

    // Concatenate .rdata (8-byte aligned), rebasing data labels and fixups.
    std::vector<uint8_t> rdata;
    std::vector<std::pair<std::string, uint64_t>> dataLabels;
    std::vector<std::pair<uint32_t, std::string>> dataFixups;
    for (size_t i = 0; i < objs.size(); ++i) {
        while (rdata.size() % 8) rdata.push_back(0);
        uint32_t base = (uint32_t)rdata.size();
        rdata.insert(rdata.end(), objs[i].rdata.begin(), objs[i].rdata.end());
        for (const auto& d : objs[i].dataLabels)
            dataLabels.push_back({ localName(i, d.first), (uint64_t)base + d.second });
        for (const auto& f : objs[i].dataFixups)
            dataFixups.push_back({ base + f.first, localName(i, f.second) });
    }

    // Resolve labels that are neither code labels nor data labels. Known CRT
    // and Win32 entry points become imports; the rest become small stubs so a
    // not-yet-lowered STL helper cannot abort the link.
    std::unordered_map<std::string, int> known;
    for (size_t i = 0; i < objs.size(); ++i) {
        for (const auto& l : objs[i].labels) known[localName(i, l.first)] = 1;
        for (const auto& d : objs[i].dataLabels) known[localName(i, d.first)] = 1;
    }
    for (const auto& im : imports) known[im.iatLabel] = 1;
    std::vector<std::string> externals;
    for (size_t i = 0; i < objs.size(); ++i) {
        for (const auto& r : objs[i].relocs) {
            if (known.count(localName(i, r.label))) continue;
            bool seen = false;
            for (size_t k = 0; k < externals.size(); ++k)
                if (externals[k] == r.label) { seen = true; break; }
#ifndef MYCL_SELF_HOST
            if (!seen && r.label != "main") externals.push_back(r.label);
#else
            if (!seen) externals.push_back(r.label); // `main` is already in syms
#endif
        }
    }

    // Directly called imported functions need an executable trampoline.
    // E8 rel32 calls published function labels; those labels must resolve to
    // code, while FF 25 thunks perform the actual indirect jump through IAT.
    struct ImportThunk {
        std::string publicLabel;
        std::string iatLabel;
        size_t dispField = 0;
    };
    std::vector<ImportThunk> thunks;
    for (size_t i = 0; i < externals.size(); ++i) {
        const std::string& label = externals[i];
        std::string dll, name;
        if (knownExternal(label, dll, name)) {
            if (kernelMode && !isKernelModeImportDll(dll)) {
                err = "kernel image cannot import user-mode API '" + label +
                      "' from '" + dll + "'";
                return false;
            }
            std::string slot;
            for (size_t k = 0; k < imports.size(); ++k) {
                if (imports[k].dll == dll && imports[k].name == name) {
                    slot = imports[k].iatLabel;
                    break;
                }
            }
            if (slot.empty()) {
                slot = iatLabelFor(label);
                ImportSymbol im;
                im.dll = dll;
                im.name = name;
                im.iatLabel = slot;
                imports.push_back(im);
            }
            while (code.size() % 16) code.push_back(0x90);
            size_t thunkOff = code.size();
            const uint8_t jmpIat[] = { 0xFF, 0x25, 0, 0, 0, 0 };
            code.insert(code.end(), jmpIat, jmpIat + sizeof(jmpIat));
            syms[label] = (uint64_t)thunkOff;
            thunks.push_back({ label, slot, thunkOff + 2 });
            known[label] = 1;
            continue;
        }
        // xor eax,eax; ret; nop... (safe for both void and scalar returns)
        const uint8_t stub[] = { 0x31, 0xC0, 0xC3, 0x90, 0x90, 0x90, 0x90, 0x90 };
        syms[label] = (uint64_t)code.size();
        code.insert(code.end(), stub, stub + sizeof(stub));
        known[label] = 1;
    }

    // User-mode images append the generated CRT startup. Its relocations are
    // patched after the final IAT layout is known, just like object relocs.
    // Kernel-mode images keep DriverEntry as their first executed instruction.
    size_t startBase = 0;
    if (!noStartup) {
        X64 startAs;
        if (dllMode) emitDllMainStub(startAs);
        else emitStartupStub(startAs);
        while (code.size() % 16) code.push_back(0x90);
        startBase = code.size();
        code.insert(code.end(), startAs.code().begin(), startAs.code().end());
        struct PendingReloc {
            size_t offset;
            std::string label;
            int addend;
        };
        std::vector<PendingReloc> startRelocs;
        for (const auto& r : startAs.relocations())
            startRelocs.push_back({ startBase + r.offset, r.label, r.addend });

        // Compute layout so external labels (IAT) can be bound before relocation.
        PeLayout layout = computePeLayout(code.size(), imports, rdata.size());
        uint32_t rdataDelta = layout.rdataRVA - layout.textRVA;
        for (const auto& kv : layout.iatOffsets)
            syms[kv.first] = (uint64_t)kv.second + rdataDelta;
        for (const auto& kv : dataLabels)
            syms[kv.first] = kv.second + layout.rdataUserBase + rdataDelta;

        // Patch startup relocations. Labels beginning with '.' belong to the
        // stub itself; all others are resolved against the linked symbol table.
        for (size_t i = 0; i < startRelocs.size(); ++i) {
            const PendingReloc& r = startRelocs[i];
            uint64_t target = 0;
            auto localIt = startAs.labels().find(r.label);
            if (localIt != startAs.labels().end()) target = startBase + localIt->second;
            else {
                auto symIt = syms.find(r.label);
                if (symIt == syms.end()) {
                    err = "unresolved startup symbol '" + r.label + "'";
                    return false;
                }
                target = symIt->second;
            }
            int64_t disp = (int64_t)target - (int64_t)(r.offset + 4) + r.addend;
            put32(code, r.offset, (uint32_t)disp);
        }
    } else {
        // Kernel image: bind IAT/data labels without appending a CRT stub.
        PeLayout layout = computePeLayout(code.size(), imports, rdata.size());
        uint32_t rdataDelta = layout.rdataRVA - layout.textRVA;
        for (const auto& kv : layout.iatOffsets)
            syms[kv.first] = (uint64_t)kv.second + rdataDelta;
        for (const auto& kv : dataLabels)
            syms[kv.first] = kv.second + layout.rdataUserBase + rdataDelta;
    }

    // Patch import thunks now that IAT slot addresses are known.
    for (size_t i = 0; i < thunks.size(); ++i) {
        auto it = syms.find(thunks[i].iatLabel);
        if (it == syms.end()) {
            err = "unresolved IAT slot '" + thunks[i].iatLabel + "' for '" +
                  thunks[i].publicLabel + "'";
            return false;
        }
        int64_t disp = (int64_t)it->second - (int64_t)(thunks[i].dispField + 4);
        put32(code, thunks[i].dispField, (uint32_t)disp);
    }

    // Patch every relocation: disp32 = target - (fieldOffset + 4) + addend.
    // Gather all unresolved labels before failing so a self-host build reports
    // the complete CRT/import gap in one pass instead of one symbol at a time.
    std::vector<std::string> undefined;
    for (size_t i = 0; i < objs.size(); ++i) {
        for (const auto& r : objs[i].relocs) {
            std::string key = localName(i, r.label);
            auto it = syms.find(key);
            if (it == syms.end()) {
                bool seen = false;
                for (size_t k = 0; k < undefined.size(); ++k) {
                    if (undefined[k] == r.label) { seen = true; break; }
                }
                if (!seen) undefined.push_back(r.label);
                continue;
            }
            size_t field = codeBase[i] + r.offset;
            if (field + 4 > code.size()) {
                err = "relocation out of range in object " + std::to_string(i + 1);
                return false;
            }
            int64_t disp = (int64_t)it->second - (int64_t)(field + 4) + r.addend;
            uint32_t u = (uint32_t)disp;
            for (int b = 0; b < 4; ++b)
                code[field + b] = (uint8_t)(u >> (8 * b));
        }
    }
    if (!undefined.empty()) {
        err = "undefined symbols while linking:";
        for (const auto& s : undefined) err += " '" + s + "'";
        return false;
    }

    PeBuildOptions po = opt;
    po.imports = imports;
    // Propagate table-driven SEH regions from the linked objects. Rewrite
    // TU-local labels with localName() and build a code-label -> offset map.
    {
        bool anySeh = false;
        for (const auto& o : objs) if (!o.sehFunctions.empty()) {
            for (const auto& sf : o.sehFunctions) if (!sf.scopes.empty()) { anySeh = true; break; }
        }
        if (anySeh) {
            for (size_t i = 0; i < objs.size(); ++i) {
                // code labels (offsets already in syms via localName)
                for (const auto& l : objs[i].labels)
                    po.sehLabels.push_back({ localName(i, l.first), l.second });
                for (const auto& sf : objs[i].sehFunctions) {
                    if (sf.scopes.empty()) continue;
                    SehFunction g;
                    g.funcBegin = localName(i, sf.funcBegin);
                    g.funcEnd = localName(i, sf.funcEnd);
                    g.frameSize = sf.frameSize; g.prologSize = sf.prologSize;
                    for (const auto& s : sf.scopes)
                        g.scopes.push_back(SehScope{ localName(i, s.tryBegin),
                            localName(i, s.tryEnd), localName(i, s.handler),
                            localName(i, s.jumpTarget) });
                    po.sehFunctions.push_back(std::move(g));
                }
            }
            const char* handlerDll = kernelMode ? "ntoskrnl.exe" : "msvcrt.dll";
            po.imports.push_back({ handlerDll, "__C_specific_handler",
                                   "__iat_C_specific_handler" });
        }
    }
    uint32_t entryOff = (uint32_t)startBase;
    if (noStartup) {
        auto entryIt = syms.find(opt.entryLabel);
        if (entryIt == syms.end()) {
            err = "undefined driver entry symbol '" + opt.entryLabel + "'";
            return false;
        }
        entryOff = (uint32_t)entryIt->second;
    } else if (!dllMode) {
#ifndef MYCL_SELF_HOST
        auto mainIt = syms.find("main");
        if (mainIt == syms.end()) {
            err = "undefined symbol 'main' at link time";
            return false;
        }
#endif
    }
    // For /LD images entryOff stays at startBase, the generated DllMain stub.
    po.entryRVA = kTextRVA + entryOff;
    return buildPeImage(code, dataLabels, rdata, dataFixups, po, out, err);
}

bool linkObjects(const std::vector<std::string>& objPaths,
                 const PeBuildOptions& opt,
                 std::vector<uint8_t>& out,
                 std::string& err) {
    err.clear();
    if (objPaths.empty()) { err = "linkObjects: no object files"; return false; }
    std::vector<ObjImage> objs(objPaths.size());
    for (size_t i = 0; i < objPaths.size(); ++i) {
        if (!readRelocatableObject(objPaths[i], objs[i], err)) return false;
    }
    return linkImages(objs, opt, out, err);
}
