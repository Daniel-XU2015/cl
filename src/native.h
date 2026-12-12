// native.h - mycl's own front-end/backend pipeline (no external compiler).
#pragma once
#include "driver.h"

// Compiles the supported C subset directly to a PE32+ image using X64 + pegen.
// Returns the process exit code (0 on success).
int runNativeBuild(const JobOptions& job);
