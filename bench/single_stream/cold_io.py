"""Холодная копия: оба дескриптора обходят системный файловый кэш; буфер и операции выровнены."""

import ctypes as c
import os
from contextlib import ExitStack
from ctypes import wintypes as w

K = c.WinDLL("kernel32", use_last_error=True)


def bind(name, result, *args):
    f = getattr(K, name)
    f.restype = result
    f.argtypes = args
    return f


ptr = c.c_void_p
create = bind(
    "CreateFileW", ptr, w.LPCWSTR, w.DWORD, w.DWORD, ptr, w.DWORD, w.DWORD, ptr
)
close = bind("CloseHandle", w.BOOL, ptr)
alloc = bind("VirtualAlloc", ptr, ptr, c.c_size_t, w.DWORD, w.DWORD)
free = bind("VirtualFree", w.BOOL, ptr, c.c_size_t, w.DWORD)
read = bind("ReadFile", w.BOOL, ptr, ptr, w.DWORD, c.POINTER(w.DWORD), ptr)
write = bind("WriteFile", w.BOOL, ptr, ptr, w.DWORD, c.POINTER(w.DWORD), ptr)
flush = bind("FlushFileBuffers", w.BOOL, ptr)


def check(ok):
    if not ok:
        raise c.WinError(c.get_last_error())


def cold_copy(source, destination):
    block = 4 << 20
    with ExitStack() as stack:

        def handle(path, access, mode):
            h = create(str(path), access, 7, None, mode, 0x20000000 | 0x08000000, None)
            check(h != ptr(-1).value)
            stack.callback(close, h)
            return h

        src = handle(source, 0x80000000, 3)
        dst = handle(destination, 0x40000000, 1)
        buf = alloc(None, block, 0x3000, 4)
        check(buf)
        stack.callback(free, buf, 0, 0x8000)
        size = source.stat().st_size
        total = 0
        while total < size:
            n = w.DWORD()
            m = w.DWORD()
            check(read(src, buf, block, c.byref(n), None))
            check(n.value)
            padded = (n.value + 4095) // 4096 * 4096
            check(write(dst, buf, padded, c.byref(m), None))
            check(m.value == padded)
            total += n.value
        check(flush(dst))
    if destination.stat().st_size != size:
        os.truncate(destination, size)
    os.utime(destination, ns=(source.stat().st_atime_ns, source.stat().st_mtime_ns))
