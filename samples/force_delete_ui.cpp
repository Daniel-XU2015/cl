// force_delete_ui.cpp - console UI for the MCLDEL kernel driver.
// Build: mycl.exe samples/force_delete_ui.cpp -o force_delete_ui.exe
typedef unsigned long DWORD;
typedef unsigned short WCHAR;
typedef int BOOL;
typedef void* HANDLE;

extern int printf(const char* fmt, ...);
extern char* fgets(char* buf, int count, void* stream);
extern HANDLE CreateFileA(const char* name, DWORD access, DWORD share,
                          void* security, DWORD create, DWORD flags,
                          HANDLE templateFile);
extern BOOL DeviceIoControl(HANDLE device, DWORD code, void* inBuf,
                            DWORD inLen, void* outBuf, DWORD outLen,
                            DWORD* returned, void* overlapped);
extern BOOL CloseHandle(HANDLE object);
extern int MultiByteToWideChar(unsigned int page, DWORD flags,
                               const char* src, int srcLen, WCHAR* dst,
                               int dstLen);

#define IOCTL_MCLDEL_DELETE 0x222000
#define GENERIC_WRITE 0x40000000
#define FILE_SHARE_ALL 7
#define OPEN_EXISTING 3
#define CP_UTF8 65001

int main() {
    char path[260];
    WCHAR wide[260];
    char answer[16];
    DWORD status = 0;
    DWORD bytes = 0;
    DWORD wideLen;
    HANDLE h;
    unsigned long long invalidHandle = -1;
    int i;

    printf("MCLDEL - kernel file delete helper (admin required)\n");
    printf("WARNING: deletion is immediate and unrecoverable.\n");
    for (;;) {
        printf("Enter full file path (empty line to quit): ");
        if (fgets(path, 260, stdin) == 0) return 1;
        for (i = 0; path[i] != 0 && path[i] != '\n' && path[i] != '\r'; ++i) {}
        path[i] = 0;
        if (i == 0) return 0;

        printf("Delete '%s'? [y/N]: ", path);
        if (fgets(answer, 16, stdin) == 0) return 1;
        if (answer[0] != 'y' && answer[0] != 'Y') {
            printf("Cancelled.\n");
            continue;
        }

        wideLen = (DWORD)MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 260);
        if (wideLen == 0) {
            printf("Path conversion failed.\n");
            continue;
        }

        h = CreateFileA("\\\\.\\MCLDEL", GENERIC_WRITE, FILE_SHARE_ALL, 0,
                        OPEN_EXISTING, 0, 0);
        if ((unsigned long long)h == invalidHandle) {
            printf("Cannot open driver. Load it first and run as admin.\n");
            continue;
        }

        status = 0;
        bytes = 0;
        if (!DeviceIoControl(h, IOCTL_MCLDEL_DELETE, wide, wideLen * 2,
                             &status, 4, &bytes, 0)) {
            printf("DeviceIoControl failed.\n");
        } else {
            printf("Kernel NTSTATUS = %d (0 = deleted).\n", (int)status);
        }
        CloseHandle(h);
    }
}
