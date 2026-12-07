"""Проверяет команду проверки архива из окна просмотра на целых и повреждённых ZIP и 7z."""
import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import subprocess
import tempfile
import time
import zipfile

import psutil

user = ctypes.windll.user32
visit_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
install = Path(os.environ["LOCALAPPDATA"]) / "Programs/Zyl"


def window_for(condition):
    """Ждёт появления видимого окна, подходящего под условие проверки."""
    for _ in range(160):
        windows = []

        @visit_type

        def visit(hwnd, _):
            pid = wintypes.DWORD()
            user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if user.IsWindowVisible(hwnd) and condition(hwnd, pid.value):
                windows.append(hwnd)
            return True

        user.EnumWindows(visit, 0)
        if windows:
            return windows[0]
        time.sleep(.04)
    raise RuntimeError("Диалог не появился")


def text(hwnd):
    """Читает подпись стандартного оконного элемента."""
    value = ctypes.create_unicode_buffer(4096)
    user.SendMessageW(hwnd, 13, len(value), ctypes.byref(value))
    return value.value


def verify(path, good):
    """Запускает проверку кнопкой просмотрщика и сверяет код завершения с состоянием данных."""
    browser = subprocess.Popen([install / "Zyl.Desktop.exe", "browse", path])
    child = None
    try:
        main = window_for(lambda h, pid: pid == browser.pid and path.name in text(h))
        button = user.GetDlgItem(main, 333)
        assert button and user.IsWindowVisible(button)
        if good and path.suffix == ".zip" and os.environ.get("ZYL_BROWSER_PREVIEW"):
            from PIL import ImageGrab
            ImageGrab.grab(window=main).save(os.environ["ZYL_BROWSER_PREVIEW"])
        user.PostMessageW(button, 0xf5, 0, 0)

        def result(h, pid):
            return (user.GetWindow(h, 4) and not user.GetDlgItem(h, 113)
                    and not user.GetDlgItem(h, 116) and psutil.pid_exists(pid)
                    and psutil.Process(pid).ppid() == browser.pid)
        dialog = window_for(result)
        pid = wintypes.DWORD()
        user.GetWindowThreadProcessId(dialog, ctypes.byref(pid))
        child = psutil.Process(pid.value)
        user.PostMessageW(dialog, 0x10, 0, 0)
        assert child.wait(5) == (0 if good else 1)
    finally:
        if child and child.is_running():
            child.kill()
        for process in psutil.Process(browser.pid).children(recursive=True):
            process.kill()
        browser.terminate()
        browser.wait()


def main():
    """Повреждает байт потока данных с сохранением каталога, доступного для просмотра."""
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source = root / "source"
        source.mkdir()
        (source / "Описание.txt").write_bytes(b"native archive test"*500)
        (source / "Документы").mkdir()
        (source / "Документы/notes.txt").write_text("sample")
        for ext in ("zip", "7z"):
            archive = root / ("Проект." + ext)
            subprocess.run([install/"zyl.exe", "pack", source, archive], check=True, stdout=subprocess.DEVNULL)
            verify(archive, True)
            data = bytearray(archive.read_bytes())
            offset = 32
            if ext == "zip":
                with zipfile.ZipFile(archive) as z:
                    h = z.getinfo("Описание.txt").header_offset
                offset = h+30+int.from_bytes(data[h+26:h+28],"little")+int.from_bytes(data[h+28:h+30],"little")
            data[offset+3] ^= 0x80
            archive.write_bytes(data)
            verify(archive, False)
            print(f"OK {ext}: valid and damaged", flush=True)


if __name__ == "__main__":
    main()
