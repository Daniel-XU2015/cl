// dbg.cpp - minimal readers for Microsoft debug info containers.
#include "dbg.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Reader {
    std::vector<unsigned char> d;
    bool load(const std::string& p, std::string& err) {
        FILE* f = std::fopen(p.c_str(), "rb");
        if (!f) { err = "cannot open '" + p + "'"; return false; }
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz <= 0) { std::fclose(f); err = "empty file"; return false; }
        d.resize((size_t)sz);
        size_t n = std::fread(d.data(), 1, d.size(), f);
        std::fclose(f);
        if (n != d.size()) { err = "short read"; return false; }
        return true;
    }
    bool ok(size_t o, size_t n) const { return o + n <= d.size(); }
    uint16_t u16(size_t o) const {
        return ok(o, 2) ? (uint16_t)(d[o] | (d[o + 1] << 8)) : 0;
    }
    uint32_t u32(size_t o) const {
        return ok(o, 4) ? (uint32_t)d[o] | ((uint32_t)d[o + 1] << 8) |
                          ((uint32_t)d[o + 2] << 16) | ((uint32_t)d[o + 3] << 24) : 0;
    }
    bool match(size_t o, const char* s, size_t n) const {
        return ok(o, n) && std::memcmp(d.data() + o, s, n) == 0;
    }
};

static size_t rvaToOffset(const Reader& r, size_t secOff, uint16_t nsec, uint32_t rva) {
    size_t sh = secOff;
    for (uint16_t i = 0; i < nsec; ++i, sh += 40) {
        if (!r.ok(sh, 40)) return 0;
        uint32_t vs = r.u32(sh + 8), va = r.u32(sh + 12);
        uint32_t rs = r.u32(sh + 16), ro = r.u32(sh + 20);
        uint32_t span = vs ? vs : rs;
        if (span && rva >= va && (uint64_t)rva < (uint64_t)va + span)
            return (size_t)ro + (rva - va);
    }
    return 0;
}


void printGuid(const unsigned char* g) {
    // GUID fields 1..3 are little-endian; the last eight bytes are raw.
    std::printf("%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-",
                g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6],
                g[8], g[9]);
    for (int i = 10; i < 16; ++i) std::printf("%02X", g[i]);
}

void dumpPdb(const Reader& r, const std::string& path) {
    // Split the escape: "\x1aD" alone would be parsed as hex token 0x1AD.
    static const char magic[] =
        "Microsoft C/C++ MSF 7.00\r\n\x1a" "DS\0\0\0";
    const size_t magicLen = sizeof(magic) - 1;
    std::printf("PDB (MSF 7.0): %s\n", path.c_str());
    if (!r.match(0, magic, magicLen)) {
        std::fprintf(stderr, "dbg: not an MSF 7.00 PDB file\n");
        return;
    }
    size_t o = magicLen;
    uint32_t blockSize = r.u32(o);
    uint32_t freeMap = r.u32(o + 4);
    uint32_t numBlocks = r.u32(o + 8);
    uint32_t dirBytes = r.u32(o + 12);
    uint32_t unknown = r.u32(o + 16);
    uint32_t blockMap = r.u32(o + 20);
    std::printf("  Block size       : %u bytes\n", blockSize);
    std::printf("  Block count      : %u  (file size %u)\n", numBlocks, (unsigned)r.d.size());
    std::printf("  Free block map   : block %u\n", freeMap);
    std::printf("  Stream directory : %u bytes\n", dirBytes);
    std::printf("  Directory map    : block %u\n", blockMap);
    std::printf("  Reserved         : %u\n", unknown);
    if (blockSize == 0) {
        std::fprintf(stderr, "dbg: invalid block size\n");
        return;
    }
    uint32_t dirBlocks = dirBytes / blockSize + (dirBytes % blockSize ? 1 : 0);
    std::printf("  Directory blocks : %u\n", dirBlocks);
    // MSF directory: u32 streamCount, then u32 sizes[], then block lists.
    size_t m = (size_t)blockMap * blockSize;
    if (!r.ok(m, 4) || dirBlocks == 0) return;
    uint32_t firstDirBlock = r.u32(m);
    size_t dirOff = (size_t)firstDirBlock * blockSize;
    if (!r.ok(dirOff, 8)) return;
    uint32_t streamCount = r.u32(dirOff);
    std::printf("  Streams          : %u\n", streamCount);
    if (streamCount > 512) return;
    size_t sizesOff = dirOff + 4;
    if (!r.ok(sizesOff, (size_t)streamCount * 4)) return;
    for (uint32_t i = 0; i < streamCount && i < 12; ++i) {
        uint32_t sz = r.u32(sizesOff + (size_t)i * 4);
        std::printf("    stream[%u]: %u bytes%s\n", i, sz,
                    sz == 0xFFFFFFFF ? " (nil)" : "");
    }
    if (streamCount > 12)
        std::printf("    ... %u more streams\n", streamCount - 12);
}

void dumpCvRecord(const Reader& r, size_t o, size_t end, int idx) {
    if (r.match(o, "RSDS", 4)) {
        const unsigned char* g = r.d.data() + o + 4;
        std::printf("  [%d] RSDS (PDB 7.0):\n", idx);
        std::printf("      GUID  : {");
        printGuid(g);
        std::printf("}\n");
        std::printf("      Age   : %u\n", r.u32(o + 20));
        const char* path = (const char*)r.d.data() + o + 24;
        size_t max = end > o + 24 ? end - (o + 24) : 0;
        std::string p;
        for (size_t i = 0; i < max && path[i]; ++i) p += path[i];
        std::printf("      PDB   : %s\n", p.c_str());
    } else if (r.match(o, "NB10", 4)) {
        const char* path = (const char*)r.d.data() + o + 16;
        size_t max = end > o + 16 ? end - (o + 16) : 0;
        std::string p;
        for (size_t i = 0; i < max && path[i]; ++i) p += path[i];
        std::printf("  [%d] NB10 (PDB 2.0):\n", idx);
        std::printf("      Offset: 0x%X  Timestamp: 0x%X  Age: %u\n",
                    r.u32(o + 4), r.u32(o + 8), r.u32(o + 12));
        std::printf("      PDB   : %s\n", p.c_str());
    }
}

void dumpCodeView(const Reader& r, const std::string& path) {
    std::printf("CodeView debug info: %s\n", path.c_str());
    bool peImage = r.match(0, "MZ", 2);
    int found = 0, idx = 0;
    size_t secOff;
    uint16_t nsec;
    if (peImage) {
        uint32_t pe = r.u32(0x3C);
        size_t opt = pe + 4 + 20;
        secOff = opt + r.u16(pe + 4 + 16);
        nsec = r.u16(pe + 4 + 2);

        // PE images put a RSDS/NB10 blob in the Debug Directory (data dir 6).
        // Map its RVA through the section table, then walk 28-byte entries.
        bool plus = r.u16(opt) == 0x20B;
        size_t dir = opt + (plus ? 112 : 96);
        uint32_t dbgRva = r.u32(dir + 6 * 8);
        uint32_t dbgSize = r.u32(dir + 6 * 8 + 4);
        size_t dbo = rvaToOffset(r, secOff, nsec, dbgRva);
        if (dbo && r.ok(dbo, dbgSize)) {
            for (uint32_t o = 0; o + 28 <= dbgSize; o += 28) {
                size_t e = dbo + o;
                // IMAGE_DEBUG_DIRECTORY: Characteristics, TimeDateStamp,
                // Version(2+2), Type, SizeOfData, AddressOfRawData (RVA),
                // PointerToRawData (file offset).
                uint32_t type = r.u32(e + 12);
                uint32_t sz = r.u32(e + 16);
                uint32_t ptr = r.u32(e + 24);  // file offset on disk
                if (type == 2 && r.ok(ptr, sz)) {  // IMAGE_DEBUG_TYPE_CODEVIEW
                    size_t lim = ptr + sz;
                    if (r.match(ptr, "RSDS", 4) || r.match(ptr, "NB10", 4)) {
                        dumpCvRecord(r, ptr, lim, idx++);
                        ++found;
                    }
                }
            }
        }
    } else {
        // COFF object: 20-byte file header, no optional header.
        nsec = r.u16(2);
        secOff = 20 + r.u16(16);
    }
    if (!r.ok(secOff, (size_t)nsec * 40)) {
        std::fprintf(stderr, "dbg: invalid section table\n");
        return;
    }
    for (uint16_t i = 0; i < nsec; ++i) {
        size_t sh = secOff + (size_t)i * 40;
        char name[9] = {0};
        std::memcpy(name, r.d.data() + sh, 8);
        if (std::strcmp(name, ".debug$S") != 0) continue;
        uint32_t rawSize = r.u32(sh + 16);
        uint32_t rawOff = r.u32(sh + 20);
        if (!r.ok(rawOff, rawSize)) continue;
        std::printf("  section .debug$S: %u bytes at 0x%X\n", rawSize, rawOff);
        size_t p = rawOff, end = rawOff + rawSize;
        while (p + 8 <= end) {
            uint32_t subType = r.u32(p);
            uint32_t subSize = r.u32(p + 4);
            if (subSize < 8 || p + subSize > end) break;
            // IMAGE_DEBUG_TYPE_CODEVIEW symbol subsection. Its payload is a
            // sequence of CV records: u32 Length (excluding the length field)
            // followed by u16 leaf type and the record body.
            if (subType == 0) {
                size_t q = p + 8, qend = p + subSize;
                while (q + 4 <= qend) {
                    uint32_t recLen = r.u32(q);
                    if (recLen < 2 || q + 4 + recLen > qend) break;
                    // Some compilers emit the RSDS/NB10 signature directly
                    // as the record payload rather than behind a leaf type.
                    if (r.match(q + 4, "RSDS", 4) || r.match(q + 4, "NB10", 4)) {
                        dumpCvRecord(r, q + 4, qend, idx++);
                        ++found;
                    }
                    q += 4 + recLen;
                }
            }
            p += subSize;
        }
    }
    if (!found) std::printf("  No RSDS/NB10 CodeView record found.\n");
}

} // namespace

int runDebugTool(const std::string& file, const DebugOptions& opt) {
    Reader r;
    std::string err;
    if (!r.load(file, err)) {
        std::fprintf(stderr, "mycl-dumpbin: %s\n", err.c_str());
        return 2;
    }
    if (opt.pdb) dumpPdb(r, file);
    if (opt.codeview) {
        if (opt.pdb) std::printf("\n");
        dumpCodeView(r, file);
    }
    return 0;
}
