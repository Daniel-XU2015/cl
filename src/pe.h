// pe.h - minimal PE/COFF inspector for mycl dumpbin-style options
#pragma once
#include <string>

struct PeOptions {
    bool kernelCheck = false;  // -k: kernel-mode PE compliance
    bool certificates = false; // -cer: show Authenticode certificate table
    bool seh = false;          // -seh: .pdata/.xdata runtime function + unwind info
    bool fixChecksum = false;  // -fixchecksum: recompute and write the PE checksum
};

// Windows loader-compatible PE checksum (ones-complement 16-bit sum of words
// with the checksum field zeroed, plus the file length).
uint32_t peComputeChecksum(const std::string& file, std::string& err);
// Recompute and write the checksum back into the file. Returns the new value.
uint32_t peFixChecksum(const std::string& file, std::string& err);

int runPeTool(const std::string& file, const PeOptions& opt);
