// kmdf_mycl_minimal.cpp - KMDF skeleton written for mycl's pure front end.
//
// Build:
//   mycl -sys -gs -seh -wdm -kmdf=1.33 samples/kmdf_mycl_minimal.cpp -o kmdf_mycl_minimal.sys
// Verify:
//   mycl -k kmdf_mycl_minimal.sys
//
// This avoids WDK SAL macros and typedef-style DRIVER_INITIALIZE declarations
// so the source can be parsed by the native subset directly.

#include <ntddk.h>
#include <wdf.h>

extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath);

NTSTATUS KmdfEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit);

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, KmdfEvtDeviceAdd);
    return WdfDriverCreate(DriverObject,
                           RegistryPath,
                           WDF_NO_OBJECT_ATTRIBUTES,
                           &config,
                           WDF_NO_HANDLE);
}

NTSTATUS KmdfEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    return STATUS_SUCCESS;
}
