// force_delete_driver.c - minimal WDM driver that deletes a caller-supplied
// file path with ZwDeleteFile. Every kernel call is wrapped in __try/__except.
// Device name: \Device\MCLDEL   Win32 link: \\.\MCLDEL
// IOCTL: CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
typedef unsigned char UCHAR;
typedef unsigned short USHORT;
typedef unsigned long ULONG;
typedef unsigned long long ULONGLONG;
typedef long NTSTATUS;
typedef void* PVOID;

struct _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PVOID Buffer;
};
typedef struct _UNICODE_STRING UNICODE_STRING;

struct _OBJECT_ATTRIBUTES {
    ULONG Length;
    PVOID RootDirectory;
    UNICODE_STRING* ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
};
typedef struct _OBJECT_ATTRIBUTES OBJECT_ATTRIBUTES;

extern NTSTATUS IoCreateDevice(PVOID DriverObject, ULONG ExtensionSize,
                               UNICODE_STRING* DeviceName,
                               ULONG DeviceType, ULONG DeviceCharacteristics,
                               UCHAR Exclusive, PVOID* DeviceObject);
extern NTSTATUS IoCreateSymbolicLink(UNICODE_STRING* SymbolicLinkName,
                                     UNICODE_STRING* DeviceName);
extern NTSTATUS IoDeleteSymbolicLink(UNICODE_STRING* SymbolicLinkName);
extern void IoDeleteDevice(PVOID DeviceObject);
extern PVOID IoGetCurrentIrpStackLocation(PVOID Irp);
extern void IofCompleteRequest(PVOID Irp, UCHAR PriorityBoost);
extern NTSTATUS ZwDeleteFile(OBJECT_ATTRIBUTES* ObjectAttributes);

#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER -1073741811
#define STATUS_ACCESS_DENIED -1073741790
#define IRP_MJ_CREATE 0
#define IRP_MJ_CLOSE 2
#define IRP_MJ_DEVICE_CONTROL 14
#define FILE_DEVICE_UNKNOWN 0x22

unsigned short g_devName[] = {'\\','D','e','v','i','c','e','\\','M','C','L','D','E','L',0};
unsigned short g_linkName[] = {'\\','D','o','s','D','e','v','i','c','e','s','\\','M','C','L','D','E','L',0};
PVOID g_device = 0;

void initUnicodeString(UNICODE_STRING* s, PVOID buffer, USHORT bytes) {
    s->Length = bytes;
    s->MaximumLength = (USHORT)(bytes + 2);
    s->Buffer = buffer;
}

void unloadDriver(PVOID driverObject) {
    UNICODE_STRING link;
    initUnicodeString(&link, g_linkName, 36);
    __try {
        IoDeleteSymbolicLink(&link);
        if (g_device != 0) IoDeleteDevice(g_device);
        g_device = 0;
    } __except (1) {
        g_device = 0;
    }
}

NTSTATUS dispatchIrp(PVOID deviceObject, PVOID irp) {
    PVOID stack;
    UCHAR major;
    ULONG inputLen;
    PVOID inputBuffer;
    UNICODE_STRING fileName;
    OBJECT_ATTRIBUTES attr;
    NTSTATUS status = STATUS_SUCCESS;
    unsigned char* p;

    (void)deviceObject;
    __try {
        stack = IoGetCurrentIrpStackLocation(irp);
        major = *(UCHAR*)stack;
        if (major == IRP_MJ_CREATE || major == IRP_MJ_CLOSE) {
            p = (unsigned char*)irp;
            *(long*)(p + 48) = STATUS_SUCCESS;
            *(ULONGLONG*)(p + 56) = 0;
            IofCompleteRequest(irp, 0);
            return STATUS_SUCCESS;
        }
        if (major != IRP_MJ_DEVICE_CONTROL) {
            status = STATUS_INVALID_PARAMETER;
        } else {
            inputLen = *(ULONG*)((unsigned char*)stack + 12);
            inputBuffer = *(PVOID*)((unsigned char*)irp + 24);
            if (inputBuffer == 0 || inputLen < 4 || inputLen > 1024) {
                status = STATUS_INVALID_PARAMETER;
            } else {
                initUnicodeString(&fileName, inputBuffer, (USHORT)inputLen);
                attr.Length = 48;
                attr.RootDirectory = 0;
                attr.ObjectName = &fileName;
                attr.Attributes = 0;
                attr.SecurityDescriptor = 0;
                attr.SecurityQualityOfService = 0;
                status = ZwDeleteFile(&attr);
            }
        }
    } __except (1) {
        status = STATUS_ACCESS_DENIED;
    }
    p = (unsigned char*)irp;
    *(long*)(p + 48) = status;
    *(ULONGLONG*)(p + 56) = 0;
    IofCompleteRequest(irp, 0);
    return status;
}

NTSTATUS DriverEntry(PVOID driverObject, PVOID registryPath) {
    UNICODE_STRING dev;
    UNICODE_STRING link;
    NTSTATUS status = STATUS_SUCCESS;
    PVOID* slots;

    (void)registryPath;
    __try {
        slots = (PVOID*)driverObject;
        /* DRIVER_OBJECT x64: DriverUnload @0x20, MajorFunction @0x28 */
        slots[4] = (PVOID)unloadDriver;
        slots[5] = (PVOID)dispatchIrp;  /* IRP_MJ_CREATE */
        slots[7] = (PVOID)dispatchIrp;  /* IRP_MJ_CLOSE */
        slots[19] = (PVOID)dispatchIrp; /* IRP_MJ_DEVICE_CONTROL */

        initUnicodeString(&dev, g_devName, 28);
        initUnicodeString(&link, g_linkName, 36);
        status = IoCreateDevice(driverObject, 0, &dev, FILE_DEVICE_UNKNOWN,
                                0, 0, &g_device);
        if (status == STATUS_SUCCESS)
            status = IoCreateSymbolicLink(&link, &dev);
        if (status != STATUS_SUCCESS && g_device != 0) {
            IoDeleteDevice(g_device);
            g_device = 0;
        }
    } __except (1) {
        status = STATUS_ACCESS_DENIED;
        if (g_device != 0) {
            IoDeleteDevice(g_device);
            g_device = 0;
        }
    }
    return status;
}
