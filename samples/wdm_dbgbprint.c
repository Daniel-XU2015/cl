// wdm_dbgbprint.c - minimal kernel log driver for the mycl WDK shim.
// Build with cl-style options:
//   mycl.exe /nologo /kernel /W4 /WX /GS /EHa samples\wdm_dbgbprint.c ^
//     /link /subsystem:native /entry:DriverEntry /out:wdm_dbgbprint.sys
// Runtime kernel output:
//   DbgPrint("Hello Ring 0")
#include <ntddk.h>
#include <ntifs.h>
#include <wdm.h>

static VOID DriverUnload(PDRIVER_OBJECT DriverObject) {
    (void)DriverObject;
    DbgPrint("Hello Ring 0: unload\n");
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
    (void)RegistryPath;
    if (DriverObject)
        DriverObject->DriverUnload = DriverUnload;
    DbgPrint("Hello Ring 0");
    return STATUS_SUCCESS;
}
