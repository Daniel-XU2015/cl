// mycl_wdk_shim.h - WDM surface for mycl's C/C++ subset frontend.
// Selected when a driver includes <ntddk.h>, <ntifs.h> or <wdm.h>.
// Constants are enums because the tokenizer skips preprocessor directives.

typedef void VOID;
typedef unsigned char UCHAR;
typedef unsigned char BOOLEAN;
typedef char CHAR;
typedef char CCHAR;
typedef unsigned short USHORT;
typedef unsigned short WCHAR;
typedef unsigned long ULONG;
typedef unsigned long long ULONGLONG;
typedef unsigned long long ULONG64;
typedef unsigned long long ULONG_PTR;
typedef unsigned long long SIZE_T;
typedef unsigned char KIRQL;
typedef unsigned long long KAFFINITY;
typedef unsigned long ACCESS_MASK;
typedef long NTSTATUS;
typedef void* PVOID;
typedef void* HANDLE;
typedef void** PHANDLE;

enum {
    FALSE = 0,
    TRUE = 1,
    NULL = 0,

    STATUS_SUCCESS = 0x00000000,
    STATUS_UNSUCCESSFUL = 0xC0000001,
    STATUS_INVALID_PARAMETER = 0xC000000D,
    STATUS_ACCESS_DENIED = 0xC0000022,
    STATUS_INSUFFICIENT_RESOURCES = 0xC000009A,
    STATUS_BUFFER_TOO_SMALL = 0xC0000023,
    STATUS_OBJECT_NAME_NOT_FOUND = 0xC0000034,
    STATUS_DEVICE_DOES_NOT_EXIST = 0xC0000034,
    STATUS_SHARING_VIOLATION = 0xC0000043,
    STATUS_DELETE_PENDING = 0xC0000056,
    STATUS_FILE_IS_A_DIRECTORY = 0xC00000BA,
    STATUS_NOT_SUPPORTED = 0xC00000BB,

    IRP_MJ_CREATE = 0,
    IRP_MJ_CREATE_NAMED_PIPE = 1,
    IRP_MJ_CLOSE = 2,
    IRP_MJ_READ = 3,
    IRP_MJ_WRITE = 4,
    IRP_MJ_QUERY_INFORMATION = 5,
    IRP_MJ_SET_INFORMATION = 6,
    IRP_MJ_QUERY_EA = 7,
    IRP_MJ_SET_EA = 8,
    IRP_MJ_FLUSH_BUFFERS = 9,
    IRP_MJ_QUERY_VOLUME_INFORMATION = 10,
    IRP_MJ_SET_VOLUME_INFORMATION = 11,
    IRP_MJ_DIRECTORY_CONTROL = 12,
    IRP_MJ_FILE_SYSTEM_CONTROL = 13,
    IRP_MJ_DEVICE_CONTROL = 14,
    IRP_MJ_INTERNAL_DEVICE_CONTROL = 15,
    IRP_MJ_SHUTDOWN = 16,
    IRP_MJ_LOCK_CONTROL = 17,
    IRP_MJ_CLEANUP = 18,
    IRP_MJ_CREATE_MAILSLOT = 19,
    IRP_MJ_QUERY_SECURITY = 20,
    IRP_MJ_SET_SECURITY = 21,
    IRP_MJ_POWER = 22,
    IRP_MJ_SYSTEM_CONTROL = 23,
    IRP_MJ_DEVICE_CHANGE = 24,
    IRP_MJ_QUERY_QUOTA = 25,
    IRP_MJ_SET_QUOTA = 26,
    IRP_MJ_PNP = 27,
    IRP_MJ_MAXIMUM_FUNCTION = 27,

    FILE_DEVICE_UNKNOWN = 0x22,
    FILE_DEVICE_DISK = 0x07,
    FILE_DEVICE_KEYBOARD = 0x0B,
    FILE_DEVICE_NETWORK = 0x12,
    FILE_DEVICE_SERIAL_PORT = 0x1A,

    FILE_ANY_ACCESS = 0,
    FILE_READ_DATA = 1,
    FILE_WRITE_DATA = 2,
    FILE_READ_ACCESS = 1,
    FILE_WRITE_ACCESS = 2,
    METHOD_BUFFERED = 0,
    METHOD_IN_DIRECT = 1,
    METHOD_OUT_DIRECT = 2,
    METHOD_NEITHER = 3,

    FILE_SHARE_READ = 1,
    FILE_SHARE_WRITE = 2,
    FILE_SHARE_DELETE = 4,
    FILE_ATTRIBUTE_NORMAL = 0x80,
    FILE_CREATE = 2,
    FILE_OPEN = 1,
    FILE_OPEN_IF = 3,
    FILE_OVERWRITE = 4,
    FILE_OVERWRITE_IF = 5,
    FILE_SUPERSEDE = 0,
    FILE_SYNCHRONOUS_IO_NONALERT = 0x20,
    FILE_NON_DIRECTORY_FILE = 0x40,
    FILE_DELETE_ON_CLOSE = 0x1000,
    FILE_OPEN_FOR_BACKUP_INTENT = 0x4000,
    FILE_DISPOSITION_DELETE = 1,

    OBJ_CASE_INSENSITIVE = 0x40,
    OBJ_KERNEL_HANDLE = 0x200,
    OBJ_FORCE_ACCESS_CHECK = 0x400,

    DO_BUFFERED_IO = 0x04,
    DO_DIRECT_IO = 0x08,
    DO_DEVICE_HAS_NAME = 0x40,
    DO_DEVICE_INITIALIZING = 0x80,
    DO_POWER_PAGABLE = 0x2000,
    IO_NO_INCREMENT = 0,

    NonPagedPool = 0,
    PagedPool = 1,
    KernelMode = 0,
    UserMode = 1,
    PASSIVE_LEVEL = 0,
    APC_LEVEL = 1,
    DISPATCH_LEVEL = 2
};

struct alignas(1) _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PVOID Buffer;
};
typedef struct _UNICODE_STRING UNICODE_STRING;
typedef struct _UNICODE_STRING* PUNICODE_STRING;

struct alignas(1) _OBJECT_ATTRIBUTES {
    ULONG Length;
    PVOID RootDirectory;
    UNICODE_STRING* ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
};
typedef struct _OBJECT_ATTRIBUTES OBJECT_ATTRIBUTES;
typedef struct _OBJECT_ATTRIBUTES* POBJECT_ATTRIBUTES;

struct alignas(1) _IO_STATUS_BLOCK {
    NTSTATUS Status;
    ULONG_PTR Information;
};
typedef struct _IO_STATUS_BLOCK IO_STATUS_BLOCK;
typedef struct _IO_STATUS_BLOCK* PIO_STATUS_BLOCK;

struct alignas(1) _FILE_DISPOSITION_INFORMATION {
    BOOLEAN DeleteFile;
};
typedef struct _FILE_DISPOSITION_INFORMATION FILE_DISPOSITION_INFORMATION;
typedef struct _FILE_DISPOSITION_INFORMATION* PFILE_DISPOSITION_INFORMATION;

struct alignas(1) _LARGE_INTEGER {
    ULONG LowPart;
    long HighPart;
    ULONG64 QuadPart;
};
typedef struct _LARGE_INTEGER LARGE_INTEGER;
typedef struct _LARGE_INTEGER* PLARGE_INTEGER;

struct alignas(1) _IRP {
    PVOID Header[6];
    IO_STATUS_BLOCK IoStatus;
    PVOID UserBuffer;
    UCHAR RequestorMode;
};
typedef struct _IRP IRP;
typedef struct _IRP* PIRP;
typedef struct _IRP* PIRP_TYPED;

struct alignas(1) _IO_STACK_LOCATION {
    UCHAR MajorFunction;
    UCHAR MinorFunction;
    UCHAR Flags;
    UCHAR Control;
    PVOID Parameters[5];
};
typedef struct _IO_STACK_LOCATION IO_STACK_LOCATION;
typedef struct _IO_STACK_LOCATION* PIO_STACK_LOCATION;

struct alignas(1) _DEVICE_OBJECT {
    PVOID Header[3];
    PVOID DeviceExtension;
    ULONG DeviceType;
    PVOID DriverObject;
    PVOID NextDevice;
    ULONG Flags;
};
typedef struct _DEVICE_OBJECT DEVICE_OBJECT;
typedef struct _DEVICE_OBJECT* PDEVICE_OBJECT;
typedef struct _DEVICE_OBJECT* PDEVICE_OBJECT_TYPED;

struct alignas(1) _DRIVER_OBJECT {
    USHORT Type;
    USHORT Size;
    PVOID DeviceObject;
    ULONG Flags;
    PVOID DriverUnload;
    PVOID MajorFunction[28];
};
typedef struct _DRIVER_OBJECT DRIVER_OBJECT;
typedef struct _DRIVER_OBJECT* PDRIVER_OBJECT;
typedef struct _DRIVER_OBJECT* PDRIVER_OBJECT_TYPED;

extern void DbgPrint(const char* Format, ...);
extern NTSTATUS RtlInitUnicodeString(PUNICODE_STRING DestinationString,
                                     const WCHAR* SourceString);
extern void RtlCopyMemory(void* Destination, void* Source, SIZE_T Length);
extern void RtlZeroMemory(void* Destination, SIZE_T Length);

extern NTSTATUS IoCreateDevice(PDRIVER_OBJECT DriverObject, ULONG ExtensionSize,
                               PUNICODE_STRING DeviceName, ULONG DeviceType,
                               ULONG DeviceCharacteristics, UCHAR Exclusive,
                               PDEVICE_OBJECT* DeviceObject);
extern NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING SymbolicLinkName,
                                     PUNICODE_STRING DeviceName);
extern NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING SymbolicLinkName);
extern void IoDeleteDevice(PDEVICE_OBJECT DeviceObject);
extern PVOID IoGetCurrentIrpStackLocation(PIRP Irp);
extern void IoCompleteRequest(PIRP Irp, UCHAR PriorityBoost);
extern void IofCompleteRequest(PIRP Irp, UCHAR PriorityBoost);

extern NTSTATUS ZwDeleteFile(POBJECT_ATTRIBUTES ObjectAttributes);
extern NTSTATUS ZwCreateFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
                             POBJECT_ATTRIBUTES ObjectAttributes,
                             PIO_STATUS_BLOCK IoStatusBlock,
                             PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
                             ULONG ShareAccess, ULONG CreateDisposition,
                             ULONG CreateOptions, PVOID EaBuffer, ULONG EaLength);
extern NTSTATUS ZwClose(HANDLE Handle);
extern NTSTATUS ZwSetInformationFile(HANDLE FileHandle,
                                     PIO_STATUS_BLOCK IoStatusBlock,
                                     PVOID FileInformation, ULONG Length,
                                     ULONG FileInformationClass);
extern NTSTATUS ZwQueryInformationFile(HANDLE FileHandle,
                                       PIO_STATUS_BLOCK IoStatusBlock,
                                       PVOID FileInformation, ULONG Length,
                                       ULONG FileInformationClass);

extern void* ExAllocatePoolWithTag(ULONG PoolType, SIZE_T NumberOfBytes,
                                   ULONG Tag);
extern void ExFreePoolWithTag(void* P, ULONG Tag);
extern void ProbeForRead(void* Address, SIZE_T Length, ULONG Alignment);
extern void ProbeForWrite(void* Address, SIZE_T Length, ULONG Alignment);
extern KIRQL KeGetCurrentIrql(void);
