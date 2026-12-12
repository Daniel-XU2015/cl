// Minimal WDF class-extension client skeleton for mycl.
//
// This sample uses NetAdapterCx as the concrete class extension. Change the
// include and -class= value for gpio/sercx/spbcx/hwn/udecx etc. The skeleton
// demonstrates the build shape, not a functional network device.
//
// Preflight:  mycl -wdm-check -kmdf -class=netadapter
// Build:      mycl -sys -kmdf=1.33 -class=netadapter -O2 \
//                 samples/class_minimal.cpp -o class_minimal.sys

#include <ntddk.h>
#include <wdf.h>
#include <netadaptercx.h>

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD ClassEvtDeviceAdd;

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, ClassEvtDeviceAdd);
    return WdfDriverCreate(DriverObject,
                           RegistryPath,
                           WDF_NO_OBJECT_ATTRIBUTES,
                           &config,
                           WDF_NO_HANDLE);
}

NTSTATUS
ClassEvtDeviceAdd(
    _In_ WDFDRIVER Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
    )
{
    UNREFERENCED_PARAMETER(Driver);
    UNREFERENCED_PARAMETER(DeviceInit);

    // A real NetAdapterCx client creates the net adapter here and registers
    // EVT_NET_ADAPTER_* callbacks. The WDK headers and class-extension lib are
    // discovered by mycl from the selected kit.
    return STATUS_SUCCESS;
}
