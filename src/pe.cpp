// pe.cpp - minimal PE/COFF reader: -k kernel compliance, -cer certificate table
// Reads the file directly as bytes (no image mapping), like dumpbin /headers.
#include "pe.h"
#include "seh.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Reader {
    std::vector<unsigned char> d;
    bool ok(const size_t off, const size_t n) const { return off + n <= d.size(); }
    uint16_t u16(size_t o) const {
        return ok(o, 2) ? (uint16_t)(d[o] | (d[o + 1] << 8)) : 0;
    }
    uint32_t u32(size_t o) const {
        return ok(o, 4) ? (uint32_t)d[o] | ((uint32_t)d[o + 1] << 8) |
                          ((uint32_t)d[o + 2] << 16) | ((uint32_t)d[o + 3] << 24) : 0;
    }
};

bool load(const std::string& path, Reader& r, std::string& err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { err = "cannot open '" + path + "'"; return false; }
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 0) { std::fclose(f); err = "empty file"; return false; }
    r.d.resize((size_t)sz);
    size_t n = std::fread(r.d.data(), 1, r.d.size(), f);
    std::fclose(f);
    if (n != r.d.size()) { err = "short read"; return false; }
    if (r.u16(0) != 0x5A4D) { err = "not a PE file (no MZ signature)"; return false; }
    return true;
}

struct Section {
    std::string name;
    uint32_t va = 0;
    uint32_t vsize = 0;
    uint32_t rawSize = 0;
    uint32_t rawOff = 0;
};

struct PeInfo {
    size_t peOff = 0;       // offset of "PE\0\0"
    size_t optOff = 0;      // optional header start
    bool pe32plus = false;
    uint16_t machine = 0;
    uint16_t subsystem = 0;
    uint16_t characteristics = 0;
    uint32_t checksum = 0;
    uint32_t entry = 0;
    uint32_t imageBase = 0;
    uint32_t numDirs = 0;
    size_t dirOff = 0;
    std::vector<Section> sections;
};

bool parse(const Reader& r, PeInfo& p, std::string& err) {
    uint32_t newHdr = r.u32(0x3C);
    if (!r.ok(newHdr, 4) || r.u32(newHdr) != 0x00004550) {
        err = "invalid PE signature"; return false;
    }
    p.peOff = newHdr;
    size_t coff = p.peOff + 4;
    p.machine = r.u16(coff);
    uint16_t numSections = r.u16(coff + 2);
    uint16_t optSize = r.u16(coff + 16);
    p.characteristics = r.u16(coff + 18);
    p.optOff = coff + 20;
    uint16_t magic = r.u16(p.optOff);
    p.pe32plus = (magic == 0x20B);
    if (!p.pe32plus && magic != 0x10B) { err = "unknown optional header magic"; return false; }
    p.entry = r.u32(p.optOff + 16);
    p.imageBase = p.pe32plus ? r.u32(p.optOff + 24) : r.u32(p.optOff + 28);
    size_t checksumOff = p.optOff + 64;
    p.checksum = r.u32(checksumOff);
    p.subsystem = r.u16(p.optOff + 68);
    size_t dir = p.optOff + (p.pe32plus ? 112 : 96);
    p.numDirs = r.u32(dir - 4);
    p.dirOff = dir;

    // Section headers immediately follow the optional header.
    size_t secOff = p.optOff + optSize;
    for (uint16_t i = 0; i < numSections; ++i) {
        size_t s = secOff + (size_t)i * 40;
        if (!r.ok(s, 40)) break;
        Section sec;
        char name[9] = {0};
        std::memcpy(name, r.d.data() + s, 8);
        sec.name = name;
        sec.vsize = r.u32(s + 8);
        sec.va = r.u32(s + 12);
        sec.rawSize = r.u32(s + 16);
        sec.rawOff = r.u32(s + 20);
        p.sections.push_back(sec);
    }
    return true;
}

// Maps an RVA to a raw file offset through the section table.
size_t rvaToOffset(const PeInfo& p, uint32_t rva) {
    for (const auto& s : p.sections) {
        uint32_t span = s.vsize ? s.vsize : s.rawSize;
        if (span && rva >= s.va && (uint64_t)rva < (uint64_t)s.va + span)
            return (size_t)s.rawOff + (rva - s.va);
    }
    return 0;
}

static std::vector<std::string> peImportDlls(const Reader& r, const PeInfo& p) {
    std::vector<std::string> out;
    if (p.numDirs < 2) return out;
    uint32_t tableRva = r.u32(p.dirOff + 8);
    if (!tableRva) return out;
    size_t off = rvaToOffset(p, tableRva);
    if (!off) return out;
    for (int guard = 0; guard < 256; ++guard) {
        if (!r.ok(off, 20)) break;
        uint32_t nameRva = r.u32(off + 12);
        if (!nameRva) break;
        size_t noff = rvaToOffset(p, nameRva);
        std::string name;
        if (noff) {
            for (size_t k = 0; k < 256 && r.ok(noff + k, 1); ++k) {
                unsigned char c = r.d[noff + k];
                if (!c) break;
                name.push_back((char)c);
            }
        }
        if (!name.empty()) out.push_back(name);
        off += 20;
    }
    return out;
}

static bool isKernelModeImportDllLocal(const std::string& dll) {
    std::string d = dll;
    for (size_t i = 0; i < d.size(); ++i)
        if (d[i] >= 'A' && d[i] <= 'Z') d[i] = (char)(d[i] - 'A' + 'a');
    static const char* allowed[] = {
        "ntoskrnl.exe", "hal.dll", "wdf01000.sys", "wdfldr.sys",
        "fltmgr.sys", "ndis.sys", "netio.sys"
    };
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i)
        if (d == allowed[i]) return true;
    // WDF class extensions and other kernel components are .sys modules.
    if (d.size() > 4 && d.compare(d.size() - 4, 4, ".sys") == 0) return true;
    return false;
}


static int gPeCheckPass = 0;
static int gPeCheckFail = 0;
static void peCheck(bool cond, const char* what) {
    std::printf("  [%s] %s\n", cond ? "PASS" : "FAIL", what);
    if (cond) ++gPeCheckPass; else ++gPeCheckFail;
}

const char* subsystemName(uint16_t s) {
    switch (s) {
        case 0: return "UNKNOWN";
        case 1: return "NATIVE (no subsystem)";
        case 2: return "GUI";
        case 3: return "CUI (console)";
        case 8: return "NATIVE (kernel driver)";
        case 10: return "EFI application";
        case 11: return "EFI boot service driver";
        case 12: return "EFI runtime driver";
        default: return "OTHER";
    }
}

// Directory 4 = Certificate Table (security directory). Its VirtualAddress
// field is a FILE OFFSET (not an RVA), size = table byte length.
void showCertificates(const Reader& r, const PeInfo& p) {
    std::printf("Certificate Table (security directory, index 4):\n");
    if (p.numDirs < 5) { std::printf("  No security directory (numDirs=%u)\n", p.numDirs); return; }
    uint32_t off = r.u32(p.dirOff + 4 * 8);
    uint32_t size = r.u32(p.dirOff + 4 * 8 + 4);
    if (off == 0 || size == 0) { std::printf("  UNSIGNED (no certificate table)\n"); return; }
    std::printf("  Table file offset: 0x%X, size: %u bytes\n", off, size);
    size_t cur = off;
    size_t end = off + size;
    int idx = 0;
    while (cur + 8 <= end && cur < r.d.size()) {
        uint32_t len = r.u32(cur);
        uint16_t revision = r.u16(cur + 4);
        uint16_t type = r.u16(cur + 6);
        if (len < 8 || cur + len > r.d.size()) break;
        std::printf("  [%d] dwLength=%u wRevision=0x%X wCertificateType=%u\n",
                    idx++, len, revision, type);
        if (type == 0x0002) std::printf("      type: PKCS#7 signedData (Authenticode)\n");
        else if (type == 0x0001) std::printf("      type: X.509 certificate\n");
        // show first 16 bytes of the certificate blob as a fingerprint preview
        std::printf("      blob[0..15]:");
        for (int i = 0; i < 16 && 8 + i < (int)len; ++i)
            std::printf(" %02X", r.d[cur + 8 + i]);
        std::printf("\n");
        cur += len;
    }
}

// --- PE checksum (Windows loader / CheckSumMappedFile algorithm) ---
// Sum all 16-bit little-endian words of the file, folding the carry back into
// the low 16 bits on each step, skipping the 4-byte CheckSum field itself;
// finally add the total file length. Kernel drivers must carry this value or
// the loader rejects the image (bugcheck 0x1A / STATUS_INVALID_IMAGE_HASH).
uint32_t computeChecksumBytes(const std::vector<unsigned char>& d,
                              size_t checksumOff) {
    uint64_t sum = 0;
    size_t n = d.size();
    for (size_t i = 0; i < n; i += 2) {
        // Skip the CheckSum field (two 16-bit words at checksumOff).
        if (i == checksumOff || i == checksumOff + 2) continue;
        uint32_t word = d[i] | ((i + 1 < n) ? ((uint32_t)d[i + 1] << 8) : 0u);
        sum += word;
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint32_t)(sum + n);
}

size_t checksumOffset(const Reader& r) {
    uint32_t pe = r.u32(0x3C);
    if (!r.ok(pe, 4) || r.u32(pe) != 0x00004550) return 0;
    return (size_t)pe + 4 + 20 + 64; // COFF header + OptionalHeader.CheckSum
}

// Kernel-mode PE compliance checks (Windows driver verification essentials).
// Returns true only when every hard requirement passes, so -k can be used
// as a build/CI gate (exit code 1 = NON-COMPLIANT).
bool showKernelCheck(const Reader& r, const PeInfo& p, const std::string& path) {
    std::printf("Kernel-mode PE compliance: %s\n", path.c_str());
    std::printf("  Machine: 0x%X  Subsystem: %u (%s)  Checksum: 0x%X  Entry: 0x%X\n",
                p.machine, p.subsystem, subsystemName(p.subsystem), p.checksum, p.entry);
    gPeCheckPass = 0; gPeCheckFail = 0;

    peCheck(p.peOff != 0, "valid PE header");
    peCheck(p.machine == 0x8664 || p.machine == 0x14C || p.machine == 0xAA64,
          "supported machine (x64 / x86 / ARM64)");
    peCheck(p.subsystem == 8 || p.subsystem == 1 || p.subsystem == 10 ||
          p.subsystem == 11 || p.subsystem == 12,
          "kernel subsystem (NATIVE / EFI), not GUI/CUI");
    peCheck(p.entry != 0, "non-zero entry point (DriverEntry / EFI entry)");
    peCheck(p.checksum != 0, "image checksum present (required for kernel drivers)");
    size_t csOff = checksumOffset(r);
    uint32_t expected = csOff ? computeChecksumBytes(r.d, csOff) : 0;
    if (p.checksum != 0 && expected != 0) {
        std::printf("  [INFO] CheckSum: stored 0x%X, expected 0x%X\n",
                    p.checksum, expected);
        peCheck(p.checksum == expected,
              "checksum correct (loader verifies this for kernel images)");
    } else {
        peCheck(false, "checksum correct (cannot compute for this image)");
    }
    peCheck(!(p.characteristics & 0x2000), "not a DLL image (.sys must be a native image)");
    peCheck((p.characteristics & 0x0002) != 0, "image is executable");

    // A kernel image importing KERNEL32/msvcrt/USER32 will fail to load or
    // BugCheck as soon as the import is used. Treat it as a hard failure.
    std::vector<std::string> dlls = peImportDlls(r, p);
    bool kernelImportsOk = true;
    for (size_t i = 0; i < dlls.size(); ++i) {
        if (!isKernelModeImportDllLocal(dlls[i])) {
            std::printf("  [INFO] unsafe kernel import: %s\n", dlls[i].c_str());
            kernelImportsOk = false;
        }
    }
    peCheck(kernelImportsOk, "kernel imports only from kernel modules");

    // Certificate table presence is informational, not required for loading
    bool signedImage = false;
    if (p.numDirs >= 5) {
        uint32_t co = r.u32(p.dirOff + 32);
        uint32_t cs = r.u32(p.dirOff + 36);
        signedImage = co != 0 && cs != 0;
    }
    std::printf("  [INFO] Authenticode certificate: %s\n", signedImage ? "present" : "absent");
    std::printf("  Result: %d passed, %d failed -> %s\n",
                gPeCheckPass, gPeCheckFail, gPeCheckFail == 0 ? "COMPLIANT" : "NON-COMPLIANT");
    return gPeCheckFail == 0;
}

// x64 exception unwinding: .pdata holds RUNTIME_FUNCTION triples and .xdata
// holds UNWIND_INFO records. This is the same unwinding mechanism in kernel
// and user mode; only the dispatcher that walks it differs.
void dumpUnwindInfo(const Reader& r, const PeInfo& p) {
    std::printf("Exception unwind tables (.pdata / .xdata):\n");
    const Section* pdata = nullptr;
    for (const auto& s : p.sections)
        if (s.name == ".pdata") { pdata = &s; break; }
    if (!pdata || pdata->rawSize < 12) {
        std::printf("  No .pdata section (no x64 exception/unwind tables)\n");
        return;
    }
    uint32_t total = pdata->rawSize / 12;
    uint32_t shown = total < 24 ? total : 24;
    std::printf("  %u RUNTIME_FUNCTION entries (%u shown)\n", total, shown);

    for (uint32_t i = 0; i < shown; ++i) {
        size_t o = (size_t)pdata->rawOff + (size_t)i * 12;
        if (!r.ok(o, 12)) break;
        uint32_t begin = r.u32(o), end = r.u32(o + 4), unwind = r.u32(o + 8);
        std::printf("  [%u] function [0x%X,0x%X)  unwind RVA 0x%X\n",
                    i, begin, end, unwind);

        size_t uo = rvaToOffset(p, unwind);
        if (!uo || !r.ok(uo, 4)) {
            std::printf("      unwind RVA is not mapped to any section\n");
            continue;
        }
        uint32_t ver = r.d[uo] & 7;
        uint32_t flags = r.d[uo] >> 3;
        uint32_t prolog = r.d[uo + 1];
        uint32_t codeCount = r.d[uo + 2];
        uint32_t frameReg = r.d[uo + 3] & 0xF;
        uint32_t frameOff = r.d[uo + 3] >> 4;
        std::printf("      UNWIND_INFO v%u flags=0x%X prolog=%u codes=%u\n",
                    ver, flags, prolog, codeCount);
        std::printf("        %s%s%s\n",
                    flags & 0x1 ? "EHANDLER " : "",
                    flags & 0x2 ? "UHANDLER " : "",
                    flags & 0x4 ? "CHAININFO" : (flags & 0x3 ? "" : "no handler"));
        if (frameReg)
            std::printf("        frame register r%u, offset scale %u\n", frameReg, frameOff);

        // Unwind codes are 2 bytes each; the array is padded to an even count.
        size_t handlerOff = uo + 4 + (size_t)((codeCount + 1) & ~1u) * 2;
        if ((flags & 0x3) && !(flags & 0x4) && r.ok(handlerOff, 8)) {
            uint32_t handlerRva = r.u32(handlerOff);
            uint32_t handlerData = r.u32(handlerOff + 4);
            // The language-specific handler data layout is chosen by the
            // handler itself (__C_specific_handler uses a packed scope table
            // in some toolchains, an RVA in others). Report the raw dword and
            // only interpret it when it maps to a real section AND starts
            // with a plausible scope-table Count.
            std::printf("        language handler RVA 0x%X, data dword 0x%X\n",
                        handlerRva, handlerData);
            if (i < 4) {
                size_t so = rvaToOffset(p, handlerData);
                bool plausible = false;
                if (so && r.ok(so, 4)) {
                    uint32_t cnt = r.u32(so);
                    plausible = cnt > 0 && cnt < 256 &&
                                r.ok(so, 4 + (size_t)cnt * 16);
                }
                if (plausible) {
                    ScopeTable st;
                    std::string err;
                    if (parseScopeTable(r.d.data() + so, r.d.size() - so, st, err))
                        dumpScopeTable(st);
                } else {
                    std::printf("        handler data is not an image-RVA scope table; "
                                "shown raw\n");
                }
            }
        }
    }
    if (total > shown)
        std::printf("  ... %u more entries\n", total - shown);
}

} // namespace

bool isKernelModeImportDll(const std::string& dll) {
    return isKernelModeImportDllLocal(dll);
}

uint32_t peComputeChecksum(const std::string& file, std::string& err) {
    Reader r;
    if (!load(file, r, err)) return 0;
    size_t off = checksumOffset(r);
    if (!off) { err = "invalid PE header"; return 0; }
    return computeChecksumBytes(r.d, off);
}

uint32_t peFixChecksum(const std::string& file, std::string& err) {
    Reader r;
    if (!load(file, r, err)) return 0;
    size_t off = checksumOffset(r);
    if (!off || !r.ok(off, 4)) { err = "invalid PE header"; return 0; }
    // Zero the field, compute, then write the value back in place.
    r.d[off] = r.d[off + 1] = r.d[off + 2] = r.d[off + 3] = 0;
    uint32_t sum = computeChecksumBytes(r.d, off);
    r.d[off] = (unsigned char)(sum & 0xFF);
    r.d[off + 1] = (unsigned char)((sum >> 8) & 0xFF);
    r.d[off + 2] = (unsigned char)((sum >> 16) & 0xFF);
    r.d[off + 3] = (unsigned char)((sum >> 24) & 0xFF);
    FILE* f = std::fopen(file.c_str(), "wb");
    if (!f) { err = "cannot open for write '" + file + "'"; return 0; }
    size_t n = std::fwrite(r.d.data(), 1, r.d.size(), f);
    std::fclose(f);
    if (n != r.d.size()) { err = "short write"; return 0; }
    return sum;
}

int runPeTool(const std::string& file, const PeOptions& opt) {
    Reader r;
    std::string err;
    if (!load(file, r, err)) {
        std::fprintf(stderr, "mycl-dumpbin: %s\n", err.c_str());
        return 2;
    }
    PeInfo p;
    if (!parse(r, p, err)) {
        std::fprintf(stderr, "mycl-dumpbin: %s\n", err.c_str());
        return 2;
    }
    if (opt.fixChecksum) {
        std::string ferr;
        uint32_t sum = peFixChecksum(file, ferr);
        if (!ferr.empty()) {
            std::fprintf(stderr, "mycl-dumpbin: %s\n", ferr.c_str());
            return 2;
        }
        std::printf("CheckSum: wrote 0x%X to %s\n", sum, file.c_str());
        // Reload so the subsequent compliance check sees the patched value.
        if (!load(file, r, err) || !parse(r, p, err)) {
            std::fprintf(stderr, "mycl-dumpbin: %s\n", err.c_str());
            return 2;
        }
    }
    bool compliant = true;
    if (opt.kernelCheck) compliant = showKernelCheck(r, p, file);
    bool needSep = opt.kernelCheck;
    if (opt.certificates) {
        if (needSep) std::printf("\n");
        showCertificates(r, p);
        needSep = true;
    }
    if (opt.seh) {
        if (needSep) std::printf("\n");
        dumpUnwindInfo(r, p);
    }
    // -k doubles as a CI gate: non-zero means the image failed compliance.
    return (opt.kernelCheck && !compliant) ? 1 : 0;
}
