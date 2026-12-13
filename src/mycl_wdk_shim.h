// mycl_wdk_shim.h - minimal WDK surface for mycl's C/C++ subset frontend.
// Selected when a driver includes <ntddk.h>, <ntifs.h> or <wdm.h>.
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
typedef struct _UNICODE_STRING* PUNICODE_STRING;

struct _OBJECT_ATTRIBUTES {
    ULONG Length;
    PVOID RootDirectory;
    UNICODE_STRING* ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
};
typedef struct _OBJECT_ATTRIBUTES OBJECT_ATTRIBUTES;
typedef struct _OBJECT_ATTRIBUTES* POBJECT_ATTRIBUTES;

typedef void* PDEVICE_OBJECT;
typedef void* PDRIVER_OBJECT;
typedef void* PIRP;

extern NTSTATUS IoCreateDevice(PDRIVER_OBJECT DriverObject, ULONG ExtensionSize,
                               PUNICODE_STRING DeviceName, ULONG DeviceType,
                               ULONG DeviceCharacteristics, UCHAR Exclusive,
                               PDEVICE_OBJECT* DeviceObject);
extern NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING SymbolicLinkName,
                                     PUNICODE_STRING DeviceName);
extern NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING SymbolicLinkName);
extern void IoDeleteDevice(PDEVICE_OBJECT DeviceObject);
extern PVOID IoGetCurrentIrpStackLocation(PIRP Irp);
extern void IofCompleteRequest(PIRP Irp, UCHAR PriorityBoost);
extern NTSTATUS ZwDeleteFile(POBJECT_ATTRIBUTES ObjectAttributes);
