// Acceptance kernel driver: DbgPrint("Hello Ring 0") through mycl WDK shim.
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
