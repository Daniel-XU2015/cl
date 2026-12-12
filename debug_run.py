import ctypes
import struct
import sys
from ctypes import wintypes

kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)

class EXCEPTION_RECORD64(ctypes.Structure):
    _fields_ = [
        ('ExceptionCode', wintypes.DWORD),
        ('ExceptionFlags', wintypes.DWORD),
        ('ExceptionRecord', ctypes.c_void_p),
        ('ExceptionAddress', ctypes.c_void_p),
        ('NumberParameters', wintypes.DWORD),
        ('ExceptionInformation', ctypes.c_uint64 * 15),
    ]

class EXCEPTION_DEBUG_INFO(ctypes.Structure):
    _fields_ = [
        ('ExceptionRecord', EXCEPTION_RECORD64),
        ('dwFirstChance', wintypes.DWORD),
    ]

class DEBUG_UNION(ctypes.Union):
    _fields_ = [
        ('Exception', EXCEPTION_DEBUG_INFO),
        ('raw', ctypes.c_byte * 256),
    ]

class DEBUG_EVENT(ctypes.Structure):
    _fields_ = [
        ('dwDebugEventCode', wintypes.DWORD),
        ('dwProcessId', wintypes.DWORD),
        ('dwThreadId', wintypes.DWORD),
        ('u', DEBUG_UNION),
    ]

class STARTUPINFOA(ctypes.Structure):
    _fields_ = [
        ('cb', wintypes.DWORD),
        ('lpReserved', ctypes.c_char_p),
        ('lpDesktop', ctypes.c_char_p),
        ('lpTitle', ctypes.c_char_p),
        ('dwX', wintypes.DWORD),
        ('dwY', wintypes.DWORD),
        ('dwXSize', wintypes.DWORD),
        ('dwYSize', wintypes.DWORD),
        ('dwXCountChars', wintypes.DWORD),
        ('dwYCountChars', wintypes.DWORD),
        ('dwFillAttribute', wintypes.DWORD),
        ('dwFlags', wintypes.DWORD),
        ('wShowWindow', wintypes.WORD),
        ('cbReserved2', wintypes.WORD),
        ('lpReserved2', ctypes.c_void_p),
        ('hStdInput', wintypes.HANDLE),
        ('hStdOutput', wintypes.HANDLE),
        ('hStdError', wintypes.HANDLE),
    ]

class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [
        ('hProcess', wintypes.HANDLE),
        ('hThread', wintypes.HANDLE),
        ('dwProcessId', wintypes.DWORD),
        ('dwThreadId', wintypes.DWORD),
    ]

class CONTEXT(ctypes.Structure):
    _fields_ = [
        ('P1Home', ctypes.c_uint64), ('P2Home', ctypes.c_uint64), ('P3Home', ctypes.c_uint64),
        ('P4Home', ctypes.c_uint64), ('P5Home', ctypes.c_uint64), ('P6Home', ctypes.c_uint64),
        ('ContextFlags', wintypes.DWORD), ('MxCsr', wintypes.DWORD),
        ('SegCs', wintypes.WORD), ('SegDs', wintypes.WORD), ('SegEs', wintypes.WORD),
        ('SegFs', wintypes.WORD), ('SegGs', wintypes.WORD), ('SegSs', wintypes.WORD),
        ('EFlags', wintypes.DWORD),
        ('Dr0', ctypes.c_uint64), ('Dr1', ctypes.c_uint64), ('Dr2', ctypes.c_uint64),
        ('Dr3', ctypes.c_uint64), ('Dr6', ctypes.c_uint64), ('Dr7', ctypes.c_uint64),
        ('Rax', ctypes.c_uint64), ('Rcx', ctypes.c_uint64), ('Rdx', ctypes.c_uint64),
        ('Rbx', ctypes.c_uint64), ('Rsp', ctypes.c_uint64), ('Rbp', ctypes.c_uint64),
        ('Rsi', ctypes.c_uint64), ('Rdi', ctypes.c_uint64),
        ('R8', ctypes.c_uint64), ('R9', ctypes.c_uint64), ('R10', ctypes.c_uint64),
        ('R11', ctypes.c_uint64), ('R12', ctypes.c_uint64), ('R13', ctypes.c_uint64),
        ('R14', ctypes.c_uint64), ('R15', ctypes.c_uint64), ('Rip', ctypes.c_uint64),
    ]

exe = sys.argv[1]
cmdline = ' '.join('"' + a.replace('"', '\\"') + '"' for a in sys.argv[1:])
img = open(exe, 'rb').read()
pe = struct.unpack_from('<I', img, 0x3c)[0]
imagebase = struct.unpack_from('<Q', img, pe + 24 + 24)[0]
imagesize = struct.unpack_from('<I', img, pe + 24 + 56)[0]

si = STARTUPINFOA()
si.cb = ctypes.sizeof(si)
pi = PROCESS_INFORMATION()
ok = kernel32.CreateProcessA(
    None, cmdline.encode(), None, None, False, 1 | 2,
    None, None, ctypes.byref(si), ctypes.byref(pi)
)
if not ok:
    print('CreateProcess failed', ctypes.get_last_error())
    sys.exit(1)

ev = DEBUG_EVENT()
while True:
    if not kernel32.WaitForDebugEvent(ctypes.byref(ev), 0xFFFFFFFF):
        print('WaitForDebugEvent failed', ctypes.get_last_error())
        break
    code = ev.dwDebugEventCode
    if code == 1:
        er = ev.u.Exception.ExceptionRecord
        addr = er.ExceptionAddress or 0
        print('EXCEPTION code=0x%08X addr=0x%X rva=0x%X first=%d info0=%d info1=0x%X' % (
            er.ExceptionCode, addr, addr - imagebase, ev.u.Exception.dwFirstChance,
            er.ExceptionInformation[0], er.ExceptionInformation[1]))
        if er.ExceptionCode == 0xC0000005 and ev.u.Exception.dwFirstChance:
            th = kernel32.OpenThread(0x1F0FFF, False, ev.dwThreadId)
            ctx = CONTEXT()
            ctx.ContextFlags = 0x10000F
            if th and kernel32.GetThreadContext(th, ctypes.byref(ctx)):
                print('  regs rax=0x%X rcx=0x%X rdx=0x%X rsp=0x%X rbp=0x%X r8=0x%X r9=0x%X' % (
                    ctx.Rax, ctx.Rcx, ctx.Rdx, ctx.Rsp, ctx.Rbp, ctx.R8, ctx.R9))
            if th:
                buf = ctypes.c_uint64()
                if kernel32.ReadProcessMemory(pi.hProcess, ctypes.c_void_p(ctx.Rsp),
                                              ctypes.byref(buf), 8, None):
                    print('  return rva=0x%X' % (buf.value - imagebase))
                print('  stack image-range addresses:')
                for off in range(0, 0x200, 8):
                    word = ctypes.c_uint64()
                    if not kernel32.ReadProcessMemory(
                            pi.hProcess, ctypes.c_void_p(ctx.Rsp + off),
                            ctypes.byref(word), 8, None):
                        break
                    v = word.value
                    if imagebase <= v < imagebase + imagesize:
                        print('    +0x%03X -> rva=0x%X' % (off, v - imagebase))
                for name, addr in [('rcx', ctx.Rcx), ('rdx', ctx.Rdx),
                                   ('r8', ctx.R8), ('r9', ctx.R9)]:
                    if addr and addr > 0x10000:
                        sb = ctypes.create_string_buffer(80)
                        nread = ctypes.c_size_t()
                        if kernel32.ReadProcessMemory(pi.hProcess, ctypes.c_void_p(addr),
                                                      sb, 80, ctypes.byref(nread)):
                            print('  %s str=%r' % (name, sb.value))
                kernel32.CloseHandle(th)
        kernel32.ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, 0x80010001)
    elif code == 5:
        print('EXIT_PROCESS')
        break
    else:
        kernel32.ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, 0x10001)
