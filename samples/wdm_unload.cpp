// wdm_unload.cpp - SAFE minimal WDM driver skeleton for test-signing.
//
// Deliberately calls NO kernel APIs: mycl's multi-argument call ABI is still
// being hardened, and a mis-lowered ExAllocatePoolWithTag call caused
// BugCheck 0x50 (PAGE_FAULT_IN_NONPAGED_AREA). This driver only touches its
// own DriverObject fields, so it cannot fault inside ntoskrnl regardless of
// argument lowering.
//
// Build:
//   cl.exe -sys -gs -seh -wdm samples/wdm_unload.cpp -o devsign_wdm.sys

#include <wdm.h>

extern "C" VOID DriverUnload(PDRIVER_OBJECT DriverObject);
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath);

extern "C" VOID DriverUnload(PDRIVER_OBJECT DriverObject)
{
    if (DriverObject) { }  // no API calls
}

extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath)
{
    if (RegistryPath) { }

    if (DriverObject)
        DriverObject->DriverUnload = DriverUnload;

    // No allocations, no DbgPrint, no kernel API calls at all.
    return 0;
}
