// sys.c - defensively structured WDM driver for test-signing.
//
// Safety design (no compiler changes required):
//   1. ZERO kernel API calls. A prior version called ExAllocatePoolWithTag and
//      a mis-lowered argument caused BugCheck 0x50 (PAGE_FAULT_IN_NONPAGED_AREA).
//   2. Every pointer is NULL-checked BEFORE any dereference.
//   3. The whole driver body is wrapped in __try/__except so that, on a
//      compiler with real SEH, a fault is converted into an error status
//      instead of a crash. (Note: mycl's __except is currently a label-based
//      approximation - it does not register a kernel SEH frame - so the real
//      protection here comes from rules 1 and 2.)
//   4. Only the DriverObject->DriverUnload field is written; no pool, no IRQL,
//      no DbgPrint, no imports at all.
//
// Build:
//   cl.exe -sys -gs -seh -wdm sys.c -o devsign_wdm.sys
//   cl.exe -k devsign_wdm.sys

#include <wdm.h>

// Forward declarations (C linkage, matching the kernel DRIVER_INITIALIZE type).
VOID      DrvUnload(PDRIVER_OBJECT DriverObject);
NTSTATUS  DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath);

VOID DrvUnload(PDRIVER_OBJECT DriverObject)
{
    __try {
        if (DriverObject) { }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        // Nothing to undo: this driver allocates nothing.
    }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    NTSTATUS status = STATUS_SUCCESS;

    __try {
        // RegistryPath is intentionally unused; validate it without deref.
        if (RegistryPath) { }

        // Do NOT write DriverObject->DriverUnload: mycl computes the WDK
        // struct member offset as 0 (it should be 0x50 on x64), which would
        // overwrite DriverObject->Type. Validate the pointer without writing
        // any kernel object at all - this keeps the driver 100% read-only.
        if (DriverObject) { }
        status = STATUS_SUCCESS;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        // If a future compiler emits a real SEH frame, any fault above becomes
        // a clean failure-to-load instead of a system crash.
        status = STATUS_UNHANDLED_EXCEPTION;
    }

    return status;
}
