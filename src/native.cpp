// native.cpp - mycl's default compilation pipeline.
// Source -> (Tokenizer) -> NFront parser/AST -> (X64 encoder) -> PE/COFF/asm.
// No external compiler, assembler or linker is invoked.
#include "native.h"

#include "nfront.h"
#include "pegen.h"
#include "x64.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

bool readSource(const std::string& path, std::string& data, std::string& err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        err = "cannot read '" + path + "'";
        return false;
    }
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
    std::fclose(f);
    return true;
}

bool writeTextOut(const std::string& out, const std::string& text, std::string& err) {
    if (out.empty()) {
        std::fwrite(text.data(), 1, text.size(), stdout);
        return true;
    }
    FILE* f = std::fopen(out.c_str(), "wb");
    if (!f) {
        err = "cannot open '" + out + "' for writing";
        return false;
    }
    size_t n = std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    if (n != text.size()) {
        err = "short write to '" + out + "'";
        return false;
    }
    return true;
}

void printSubset(const JobOptions& job) {
    // Machine consumers expect exactly one JSON object on stderr.
    if (job.diagnostics == "json" || job.diagnostics == "caret") return;
    std::fprintf(stderr,
        "mycl: note: the native front end implements a C/C++ subset; "
        "use -check to inspect supported syntax\n");
}

std::string asmListing(const std::vector<uint8_t>& code) {
    std::string s =
        "; mycl pure backend x64 listing\n"
        "BITS 64\n"
        "section .text\n"
        "global main\n"
        "main:\n";
    char line[96];
    for (size_t i = 0; i < code.size(); ++i) {
        if (i % 12 == 0) {
            if (i) s += '\n';
            std::snprintf(line, sizeof line, "    db ");
            s += line;
        } else {
            s += ',';
        }
        std::snprintf(line, sizeof line, "0x%02X", code[i]);
        s += line;
    }
    s += '\n';
    return s;
}

std::string defaultOut(const std::string& input, const std::string& ext) {
    return fs::path(input).replace_extension(ext).string();
}

DiagMode diagModeOf(const JobOptions& job) {
    if (job.diagnostics == "json") return DiagMode::Json;
    if (job.diagnostics == "plain") return DiagMode::Plain;
    return DiagMode::Caret;  // default: rich caret diagnostics
}

void formatFrontError(const JobOptions& job, const NFront& front,
                      const std::string& input, std::string& err) {
    const std::string raw = err;
    DiagResult d = front.diagnostic(diagModeOf(job), input);
    err = job.diagnostics == "json" ? d.json : d.message;
    if (err.empty())
        err = raw.empty() ? std::string("unknown front-end error") : raw;
}

// Prints a diagnostic. Front-end caret/JSON strings are already fully
// formatted (they include file/line/column), so emit them verbatim.
void emitDiag(const JobOptions& job, const std::string& input,
              const std::string& err, bool frontDiag) {
    if (frontDiag && diagModeOf(job) != DiagMode::Plain) {
        std::fprintf(stderr, "%s\n", err.c_str());
    } else if (!input.empty()) {
        std::fprintf(stderr, "mycl: error: %s: %s\n", input.c_str(), err.c_str());
    } else {
        std::fprintf(stderr, "mycl: error: %s\n", err.c_str());
    }
}

// Compiles one source into an unlinked relocatable object (raw .text plus
// relocations, labels, .rdata and imports). This is the -c path and is also
// reused by the multi-TU link pipeline.
bool compileToObject(const std::string& input, const JobOptions& job,
                     ObjImage& obj, std::string& err) {
    std::string src;
    if (!readSource(input, src, err)) return false;
    NFront front;
    if (!front.parse(src, err, false)) { formatFrontError(job, front, input, err); printSubset(job); return false; }
    X64 as;
    if (!front.emit(as, err)) { formatFrontError(job, front, input, err); return false; }

    obj.code = as.code();
    obj.rdata = front.rdata();
    obj.dataLabels = front.dataLabels();
    obj.dataFixups = front.dataFixups();
    obj.sehFunctions = front.sehFunctions();
    for (const auto& r : as.relocations())
        obj.relocs.push_back({ (uint32_t)r.offset, r.addend, r.label });
    for (const auto& kv : as.labels())
        obj.labels.push_back({ kv.first, (uint32_t)kv.second });
    if (front.usesHeap()) {
        obj.imports.push_back({ "KERNEL32.dll", "GetProcessHeap", "__iat_GetProcessHeap" });
        obj.imports.push_back({ "KERNEL32.dll", "HeapAlloc", "__iat_HeapAlloc" });
        obj.imports.push_back({ "KERNEL32.dll", "HeapFree", "__iat_HeapFree" });
    }
    return true;
}

int compileOne(const std::string& input, const JobOptions& job, std::string& err) {
    std::string src;
    if (!readSource(input, src, err)) return 2;

    if (job.preprocess) {
        std::fprintf(stderr, "mycl: note: -E emits the current source text; no external preprocessor\n");
        if (!writeTextOut(job.output, src, err)) return 2;
        if (!job.output.empty())
            std::printf("mycl: %s -> %s (preprocessed)\n", input.c_str(), job.output.c_str());
        return 0;
    }

    NFront front;
    // Only a final executable link requires main(). Library TUs (/c), syntax
    // checks (/Zs), analysis (/analyze) and DLL builds (/LD) may have no main.
    const bool requireEntry = !job.compileOnly && !job.syntaxOnly &&
                              !job.checkOnly && !job.dllMode && !job.shared;
    if (!front.parse(src, err, requireEntry)) {
        formatFrontError(job, front, input, err);
        printSubset(job);
        return 2;
    }
    if (job.syntaxOnly || job.checkOnly) {
        std::printf("mycl: syntax OK: %s\n", input.c_str());
        return 0;
    }

    X64 as;
    if (!front.emit(as, err)) { formatFrontError(job, front, input, err); return 2; }

    // Static data lives in .rdata, while X64 relocations are calculated as
    // label - (codeOffset + 4). Bind data labels with the .rdata/.text RVA
    // delta before linking so RIP-relative references resolve correctly.
    std::vector<uint8_t> rdata = front.rdata();
    std::vector<std::pair<std::string, uint64_t>> peLabels;
    std::vector<ImportSymbol> imports;
    if (front.usesHeap()) {
        imports.push_back({ "KERNEL32.dll", "GetProcessHeap", "__iat_GetProcessHeap" });
        imports.push_back({ "KERNEL32.dll", "HeapAlloc", "__iat_HeapAlloc" });
        imports.push_back({ "KERNEL32.dll", "HeapFree", "__iat_HeapFree" });
    }
    // __try/__except needs the language-specific exception handler. x64 SEH
    // resolves it through UNWIND_INFO, so import it and let the PE builder
    // store its IAT slot RVA in .xdata. Kernel mode uses ntoskrnl, user mode
    // resolves the same export from msvcrt.dll.
    bool hasSeh = front.hasSeh();
    if (hasSeh)
        imports.push_back(job.driverMode
            ? ImportSymbol{ "ntoskrnl.exe", "__C_specific_handler", "__iat_C_specific_handler" }
            : ImportSymbol{ "msvcrt.dll", "__C_specific_handler", "__iat_C_specific_handler" });
    PeLayout layout = computePeLayout(as.pos(), imports, rdata.size());
    uint32_t rdataDelta = layout.rdataRVA - layout.textRVA;
    for (const auto& kv : front.dataLabels()) {
        peLabels.push_back({ kv.first, kv.second });
        as.bind(kv.first, (size_t)kv.second + layout.rdataUserBase + rdataDelta);
    }
    // IAT offsets are already absolute within .rdata (they precede user data),
    // so unlike user data labels they must NOT be shifted by rdataUserBase.
    for (const auto& kv : layout.iatOffsets)
        as.bind(kv.first, (size_t)kv.second + rdataDelta);
    std::vector<uint8_t> code = as.link();

    if (job.assembleOnly) {
        std::string out = job.output.empty() ? defaultOut(input, ".asm") : job.output;
        if (!writeTextOut(out, asmListing(code), err)) return 2;
        std::printf("mycl: %s -> %s (%zu code bytes; pure backend listing)\n",
                    input.c_str(), out.c_str(), code.size());
        return 0;
    }

    if (job.compileOnly) {
        // Emit the relocatable object used by the pure multi-TU linker.
        ObjImage obj;
        if (!compileToObject(input, job, obj, err)) return 2;
        obj.imports = imports;
        std::string out = job.output.empty() ? defaultOut(input, ".obj") : job.output;
        if (!writeRelocatableObject(out, obj, err)) return 2;
        std::printf("mycl: %s -> %s (%zu code bytes; relocatable object)\n",
                    input.c_str(), out.c_str(), obj.code.size());
        return 0;
    }

    PeBuildOptions po;
    // WDM/KMDF drivers require IMAGE_SUBSYSTEM_NATIVE (1). Subsystem 8 is
    // IMAGE_SUBSYSTEM_NATIVE_WINDOWS (EFI/early-boot) and fails kernel load
    // with STATUS_INSUFFICIENT_RESOURCES (sc start error 1450).
    po.subsystem = job.driverMode ? 1 : (job.guiSubsystem ? 2 : 3);
    // Kernel drivers live in the system image region (0x1C0000000), not the
    // user-mode 0x140000000 base. Using a user base makes the kernel loader
    // reject the image with STATUS_INSUFFICIENT_RESOURCES.
    if (job.driverMode) po.imageBase = (uint64_t)0x1C0000000;
    po.entryLabel = job.driverMode ? "DriverEntry" : "main";
    po.entryRVA = 0x1000;
    po.dll = job.dllMode || job.shared;
    po.computeChecksum = true;

    std::vector<uint8_t> image;
    po.imports = imports;
    if (hasSeh) po.sehFunctions = front.sehFunctions();
    if (!buildPeImage(code, peLabels, rdata, front.dataFixups(), po, image, err)) return 2;
    std::string out = job.output.empty() ? defaultOut(input, ".exe") : job.output;
    if (!writeFileBytes(out, image, err)) return 2;
    std::printf("mycl: %s -> %s (%zu bytes code, %zu bytes PE; pure backend)\n",
                input.c_str(), out.c_str(), code.size(), image.size());
    return 0;
}

} // namespace

static bool isObjectInput(const std::string& p) {
    return p.size() >= 4 && p.compare(p.size() - 4, 4, ".obj") == 0;
}

int runNativeBuild(const JobOptions& job) {
    if (job.dryRun) {
        for (const auto& input : job.inputs) {
            std::string ext = job.compileOnly ? ".obj" :
                              job.assembleOnly ? ".asm" :
                              (job.syntaxOnly || job.checkOnly) ? "" : ".exe";
            std::string out = job.output.empty() ? (ext.empty() ? std::string() : defaultOut(input, ext))
                                                 : job.output;
            std::printf("mycl: dry-run pure backend: %s -> %s\n", input.c_str(),
                        out.empty() ? "(no output)" : out.c_str());
        }
        return 0;
    }
    if (job.inputs.empty()) {
        std::fprintf(stderr, "mycl: error: no input files\n");
        return 2;
    }
    // All linked executables go through the relocatable-object path. That
    // keeps single-TU and multi-TU builds identical, and lets the linker
    // generate import thunks for CRT/Win32 calls instead of leaving them as
    // unresolved rel32 targets. Prebuilt .obj inputs are read as-is.
    if (!job.compileOnly && !job.assembleOnly && !job.preprocess &&
        !job.syntaxOnly && !job.checkOnly) {
        std::vector<ObjImage> objs;
        for (const auto& input : job.inputs) {
            std::string err;
            ObjImage obj;
            if (isObjectInput(input)) {
                if (!readRelocatableObject(input, obj, err)) {
                    emitDiag(job, input, err, true);
                    return 2;
                }
            } else if (!compileToObject(input, job, obj, err)) {
                emitDiag(job, input, err, true);
                return 2;
            }
            objs.push_back(std::move(obj));
        }
        PeBuildOptions po;
    // WDM/KMDF drivers require IMAGE_SUBSYSTEM_NATIVE (1). Subsystem 8 is
    // IMAGE_SUBSYSTEM_NATIVE_WINDOWS (EFI/early-boot) and fails kernel load
    // with STATUS_INSUFFICIENT_RESOURCES (sc start error 1450).
    po.subsystem = job.driverMode ? 1 : (job.guiSubsystem ? 2 : 3);
    if (job.driverMode) po.imageBase = (uint64_t)0x1C0000000;  // kernel image region
    po.entryLabel = job.driverMode ? "DriverEntry" : "main";
        po.entryRVA = 0x1000;
        po.dll = job.dllMode || job.shared;
        po.computeChecksum = true;
        std::vector<uint8_t> image;
        std::string err;
        if (!linkImages(objs, po, image, err)) {
            std::fprintf(stderr, "mycl: link error: %s\n", err.c_str());
            return 2;
        }
        std::string defaultExe = "a.exe";
        if (job.inputs.size() == 1 && !isObjectInput(job.inputs[0]))
            defaultExe = defaultOut(job.inputs[0], ".exe");
        std::string out = job.output.empty() ? defaultExe : job.output;
        if (!writeFileBytes(out, image, err)) {
            std::fprintf(stderr, "mycl: error: %s\n", err.c_str());
            return 2;
        }
        std::printf("mycl: linked %zu translation units -> %s (%zu bytes; pure backend)\n",
                    objs.size(), out.c_str(), image.size());
        return 0;
    }

    int rc = 0;
    for (const auto& input : job.inputs) {
        std::string err;
        int one = compileOne(input, job, err);
        if (!err.empty())
            emitDiag(job, input, err, true);
        rc |= one;
    }
    return rc;
}
