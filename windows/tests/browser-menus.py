"""Проверяет настройки интеграции в реестре и AppX, поиск и нативные меню на установленной сборке Windows."""
import ctypes as c
from ctypes import wintypes as w
import itertools
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
import winreg
import zipfile

ui = c.WinDLL("user32", use_last_error=True)
ui.GetDlgItem.restype = ui.FindWindowW.restype = w.HWND
ui.SendMessageW.argtypes = (w.HWND, w.UINT, w.WPARAM, w.LPARAM)
ui.SendMessageW.restype = w.LPARAM
ui.PostMessageW.argtypes = ui.SendMessageW.argtypes
home = Path(os.environ["LOCALAPPDATA"]) / "Programs/Zyl"
exe = home / "Zyl.Desktop.exe"
profile = home.parents[1] / "Zyl/preferences.json"
send = ui.SendMessageW
post = ui.PostMessageW
child = ui.GetDlgItem


def wait(fn):
    for _ in range(120):
        value = fn()
        if value:
            return value
        time.sleep(.1)
    raise AssertionError(fn)


def window(process, control):
    result = []
    @c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def visit(handle, _):
        pid = w.DWORD()
        ui.GetWindowThreadProcessId(handle, c.byref(pid))
        if pid.value == process.pid and child(handle, control):
            result.append(handle)
        return True
    ui.EnumWindows(visit, 0)
    return next(iter(result), None)


def settings(browse, create, extract):
    with subprocess.Popen([exe, "--settings"]) as process:
        dialog = wait(lambda: window(process, 339))
        for control, wanted in ((339, browse), (340, create), (341, extract)):
            send(child(dialog, control), 0xf1, int(wanted), 0)
        post(dialog, 0x111, 1, 0)
        try:
            assert process.wait(25) == 0
        finally:
            if process.poll() is None:
                process.terminate()


def registered(key):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Software\\Classes\\" + key):
            return True
    except FileNotFoundError:
        return False


def check_integration():
    original = profile.read_bytes() if profile.exists() else None
    prefs = json.loads(original) if original else {}
    try:
        for browse, create, extract in itertools.product((False, True), repeat=3):
            settings(browse, create, extract)
            for ext in ("zip", "7z"):
                assert registered(fr"SystemFileAssociations\.{ext}\shell\Zyl.Browse") == browse
                assert registered(fr"SystemFileAssociations\.{ext}\shell\Zyl.Extract") == extract
                assert registered(fr"SystemFileAssociations\.{ext}\shell\Zyl.Sfx") == (create and ext == "zip")
            assert registered(r"AllFilesystemObjects\shell\Zyl.Create") == create
            output = subprocess.check_output(["powershell", "-NoProfile", "-Command",
                "(Get-AppxPackage -Name Zyl.Explorer).PackageFullName"])
            assert bool(output.strip()) == (browse or create or extract), (browse, create, output)
            print("OK Explorer registration", browse, create, extract, flush=True)
    finally:
        settings(prefs.get("BrowseMenu", True), prefs.get("CreateMenu", True), prefs.get("ExtractMenu", prefs.get("BrowseMenu", True)))
        if original is None:
            profile.unlink(missing_ok=True)
        else:
            profile.write_bytes(original)


def check_layout(dialog, listing):
    """Сверяет границы списка и трёхсекционной строки, высоту кнопок при двух ширинах окна."""
    bar = child(dialog, 334)
    assert send(bar, 0x406, 0, 0) == 3
    for width in (660, 1000):
        ui.SetWindowPos(dialog, 0, 0, 0, width, 560, 0x16)
        client = w.RECT()
        ui.GetClientRect(dialog, c.byref(client))
        origin = w.POINT()
        ui.ClientToScreen(dialog, c.byref(origin))
        table, status = w.RECT(), w.RECT()
        ui.GetWindowRect(listing, c.byref(table))
        ui.GetWindowRect(bar, c.byref(status))
        assert table.left == status.left == origin.x
        assert table.right == status.right == origin.x + client.right
        assert table.bottom == status.top and status.bottom == origin.y + client.bottom
        tops = set()
        for control in (301,302,336,337,303,333,309,310,335,304,342):
            handle = child(dialog, control)
            if ui.IsWindowVisible(handle):
                rect = w.RECT()
                ui.GetWindowRect(handle, c.byref(rect))
                tops.add(rect.top)
        assert len(tops) == 1
    print("OK full-width list, status bar and single-row toolbar", flush=True)


def test_browser(path):
    with subprocess.Popen([exe, "browse", path]) as process:
        dialog = wait(lambda: window(process, 305))
        try:
            listing = child(dialog, 305)
            count = lambda: send(listing, 0x1004, 0, 0)
            wait(lambda: count() == 2)
            check_layout(dialog, listing)
            edit = child(dialog, 306)
            for query, expected in (("match", 2), ("nothing-here", 0), ("", 2)):
                value = c.create_unicode_buffer(query)
                send(edit, 12, 0, c.addressof(value))
                assert count() == expected, (query, count())
            post(dialog, 0x7b, listing, -1)
            popup = wait(lambda: ui.FindWindowW("#32768", None))
            menu = send(popup, 0x1e1, 0, 0)
            assert 336 in [ui.GetMenuItemID(menu, i) for i in range(ui.GetMenuItemCount(menu))]
            ui.PostMessageW(dialog, 0x1f, 0, 0)
            wait(lambda: not ui.FindWindowW("#32768", None))
            rect = w.RECT()
            ui.GetWindowRect(send(listing, 0x101f, 0, 0), c.byref(rect))
            ui.SetForegroundWindow(dialog)
            ui.SetCursorPos(rect.left + 45, rect.bottom + 8)
            ui.mouse_event(8, 0, 0, 0, 0)
            ui.mouse_event(16, 0, 0, 0, 0)
            popup = wait(lambda: ui.FindWindowW("#32768", None))
            menu = send(popup, 0x1e1, 0, 0)
            commands = [ui.GetMenuItemID(menu, i) for i in range(ui.GetMenuItemCount(menu))]
            assert 309 in commands and 337 in commands, commands
            ui.PostMessageW(dialog, 0x1f, 0, 0)
            print("OK recursive search, empty result, reset, keyboard menu and right-click on a row", flush=True)
        finally:
            post(dialog, 0x10, 0, 0)
            try:
                process.wait(4)
            except subprocess.TimeoutExpired:
                process.terminate()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        archive = Path(temp) / "browser.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for name in ("first/match.txt", "second/deeper/match.txt"):
                z.writestr(name, "ok")
        test_browser(archive)
    check_integration()

