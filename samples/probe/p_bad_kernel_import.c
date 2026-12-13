// Negative driver probe: uses user-mode heap through new/delete.
// `mycl -sys -wdm samples/probe/p_bad_kernel_import.c` must FAIL.
#include <ntddk.h>
#include <ntifs.h>
#include <wdm.h>

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
    int* p;
    (void)DriverObject;
    (void)RegistryPath;
    p = new int;
    *p = 1;
    delete p;
    return STATUS_SUCCESS;
}
