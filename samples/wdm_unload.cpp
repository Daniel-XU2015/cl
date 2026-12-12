// wdm_unload.cpp - test-signed WDM driver WITH an unload routine.
// Safe to load and unload repeatedly (unlike wdm_minimal.cpp which sets
// DriverUnload = nullptr).
//
// Build:
//   cl.exe -sys -gs -seh -wdm samples/wdm_unload.cpp -o devsign_wdm.sys

#include <wdm.h>

extern "C" VOID DriverUnload(PDRIVER_OBJECT DriverObject);
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath);

extern "C" VOID DriverUnload(PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    DbgPrint("mycl test-signed driver: unloaded\n");
}

extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);

    DriverObject->DriverUnload = DriverUnload;

    __try
    {
        PVOID buffer = ExAllocatePoolWithTag(NonPagedPool, 256, 'lcyM');
        if (buffer == nullptr)
            return STATUS_INSUFFICIENT_RESOURCES;
        ExFreePoolWithTag(buffer, 'lcyM');
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return STATUS_UNHANDLED_EXCEPTION;
    }

    DbgPrint("mycl test-signed driver: loaded (DriverEntry OK)\n");
    return STATUS_SUCCESS;
}
