// wdm_minimal.cpp - minimal WDM driver skeleton for the mycl driver route.
//
// Build once the Windows Driver Kit is installed:
//   mycl -sys -gs -seh -wdm -c wdm_minimal.cpp -o wdm_minimal.obj
//   mycl -sys -gs -seh -wdm wdm_minimal.cpp -o wdm_minimal.sys
//
// -sys   -> /kernel /GR- /link /SUBSYSTEM:NATIVE /DRIVER /ENTRY:DriverEntry
// -gs    -> /GS       (buffer security checks in kernel mode)
// -seh   -> /EHa      (async SEH frames; __try/__except is the same
//                      mechanism in kernel and user mode)
// -wdm   -> injects the WDK km headers/libs so <wdm.h> resolves
//
// Verify the result with:
//   mycl -k wdm_minimal.sys

#include <wdm.h>

extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath);

#pragma code_seg("INIT")
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);

    DriverObject->DriverUnload = nullptr;

    __try
    {
        // Kernel SEH frame. -seh selects /EHa so C++ and structured
        // exceptions share the same unwind model as user-mode code.
        PVOID buffer = ExAllocatePoolWithTag(NonPagedPool, 256, 'lcyM');
        if (buffer == nullptr)
        {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        ExFreePoolWithTag(buffer, 'lcyM');
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return STATUS_UNHANDLED_EXCEPTION;
    }

    return STATUS_SUCCESS;
}
