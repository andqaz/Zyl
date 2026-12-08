"""Общие функции Win32 для проверки списка файлов и диалогов просмотрщика Zyl."""

import ctypes as c
import time
from ctypes import wintypes as t

u = c.windll.user32
u.SetProcessDPIAware()
cb = c.WINFUNCTYPE(t.BOOL, t.HWND, t.LPARAM)
u.GetDlgItem.argtypes = [t.HWND, c.c_int]
u.GetDlgItem.restype = t.HWND
u.SendMessageW.argtypes = [t.HWND, t.UINT, t.WPARAM, t.LPARAM]
send = u.SendMessageW


def enum(pid, parent=None):
    result = []

    @cb
    def visit(w, arg):
        n = t.DWORD()
        u.GetWindowThreadProcessId(w, c.byref(n))
        if n.value == pid:
            result.append(w)
        return True

    if parent:
        u.EnumChildWindows(parent, visit, 0)
    else:
        u.EnumWindows(visit, 0)
    return result


def label(w):
    b = c.create_unicode_buffer(1024)
    u.GetWindowTextW(w, b, len(b))
    return b.value


def cls(w):
    b = c.create_unicode_buffer(128)
    u.GetClassNameW(w, b, len(b))
    return b.value


def wait(f, tag):
    until = time.monotonic() + 40
    while time.monotonic() < until:
        v = f()
        if v:
            return v
        time.sleep(0.03)
    raise RuntimeError(tag)


def text(w, s):
    b = c.create_unicode_buffer(s)
    send(w, 12, 0, c.addressof(b))
