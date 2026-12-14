"""Общие функции Win32 для проверки списка файлов и диалогов просмотрщика Zyl."""

import ctypes as c
import time
from ctypes import wintypes as t
from pathlib import Path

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


def choose_folder(pid: int, window: int, destination: Path) -> None:
    """Подтверждает путь только после сверки текста в системном окне выбора папки."""
    dialog = wait(
        lambda: next(
            (
                h
                for h in enum(pid)
                if h != window
                and u.IsWindowVisible(h)
                and cls(h) == "#32770"
                and u.GetDlgItem(h, 1)
                and not u.GetDlgItem(h, 305)
            ),
            None,
        ),
        "folder picker",
    )
    field = wait(
        lambda: next(
            (
                h
                for h in enum(pid, dialog)
                if cls(h) == "Edit" and u.GetDlgCtrlID(h) in (1152, 1001)
            ),
            None,
        ),
        "destination",
    )
    # Проводник асинхронно восстанавливает последнюю папку при показе диалога.
    time.sleep(0.6)
    assert u.IsWindowVisible(field)
    text(field, str(destination))
    time.sleep(0.2)
    target = c.create_unicode_buffer(1024)
    send(field, 0xD, len(target), c.addressof(target))
    assert target.value == str(destination), target.value
    send(u.GetDlgItem(dialog, 1), 0xF5, 0, 0)
