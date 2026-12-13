// wdm_template.c - WDM driver template built entirely through mycl's shim.
// Demonstrates the common cl/WDK driver shape: DriverUnload, MajorFunction,
// IoCreateDevice, symbolic link, and IoCompleteRequest.
#include <ntddk.h>
#include <ntifs.h>
#include <wdm.h>

static unsigned short g_devName[] = {'\\','D','e','v','i','c','e','\\','M','Y','C','L','T','E','M','P','L',0};
static unsigned short g_linkName[] = {'\\','D','o','s','D','e','v','i','c','e','s','\\','M','Y','C','L','T','E','M','P','L',0};
static PDEVICE_OBJECT g_device = 0;

static void initUnicodeString(PUNICODE_STRING s, void* buffer, USHORT bytes) {
    s->Length = bytes;
    s->MaximumLength = (USHORT)(bytes + 2);
    s->Buffer = buffer;
}

static VOID DriverUnload(PDRIVER_OBJECT driverObject) {
    UNICODE_STRING link;
    (void)driverObject;
    initUnicodeString(&link, g_linkName, 40);
    IoDeleteSymbolicLink(&link);
    if (g_device != 0) IoDeleteDevice(g_device);
    g_device = 0;
}

static NTSTATUS DispatchIrp(PDEVICE_OBJECT deviceObject, PIRP irp) {
    (void)deviceObject;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT_TYPED driverObject, PUNICODE_STRING registryPath) {
    UNICODE_STRING dev;
    UNICODE_STRING link;
    NTSTATUS status;

    (void)registryPath;
    driverObject->DriverUnload = DriverUnload;
    driverObject->MajorFunction[IRP_MJ_CREATE] = DispatchIrp;
    driverObject->MajorFunction[IRP_MJ_CLOSE] = DispatchIrp;
    driverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchIrp;

    initUnicodeString(&dev, g_devName, 34);
    initUnicodeString(&link, g_linkName, 40);
    status = IoCreateDevice(driverObject, 0, &dev, FILE_DEVICE_UNKNOWN,
                            DO_BUFFERED_IO, TRUE, &g_device);
    if (status == STATUS_SUCCESS)
        status = IoCreateSymbolicLink(&link, &dev);
    if (status != STATUS_SUCCESS && g_device != 0) {
        IoDeleteDevice(g_device);
        g_device = 0;
    }
    return status;
}
