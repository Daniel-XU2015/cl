// dbg.h - PDB (MSF 7.0) and CodeView (NB10/RSDS) readers for mycl dumpbin.
#pragma once
#include <string>

struct DebugOptions {
    bool pdb = false;       // -pdb <file>
    bool codeview = false;  // -cv <file>  (COFF object or image)
};

int runDebugTool(const std::string& file, const DebugOptions& opt);
