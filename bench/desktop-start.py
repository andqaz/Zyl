"""Измеряет запуск главного окна без архива, рабочий набор и загрузку CLR для двух Windows-сборок."""
import ctypes
from ctypes import wintypes as w
import json
from pathlib import Path
import subprocess
import time
import psutil

root = Path(__file__).resolve().parents[1]
user = ctypes.windll.user32
callback = ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)


def measure(executable):
    """Возвращает задержку до видимого окна и память его процесса через 300 мс."""
    start = time.perf_counter()
    process = subprocess.Popen([executable])
    handles = []

    @callback

    def visit(hwnd, unused):
        pid = w.DWORD()
        user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value == process.pid and user.IsWindowVisible(hwnd) and user.GetWindowTextLengthW(hwnd):
            cloaked = w.DWORD()
            if ctypes.windll.dwmapi.DwmGetWindowAttribute(hwnd, 14, ctypes.byref(cloaked), 4) == 0 and not cloaked.value:
                handles.append(hwnd)
        return True

    try:
        while not handles and time.perf_counter()-start < 8:
            user.EnumWindows(visit, 0)
            if not handles:
                time.sleep(.001)
        if not handles:
            raise RuntimeError(str(executable))
        ms = round((time.perf_counter()-start)*1000, 1)
        time.sleep(.3)
        proc = psutil.Process(process.pid)
        memory = proc.memory_info()
        managed = any(Path(m.path).name.lower() == 'coreclr.dll' for m in proc.memory_maps())
        return dict(ms=ms, workingSet=memory.rss, privateBytes=memory.private, coreclr=managed)
    finally:
        if handles:
            user.PostMessageW(handles[0], 16, 0, 0)
        try:
            process.wait(timeout=4)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


if __name__ == "__main__":
    results = {key: [] for key in ("Zyl.Desktop", "Zyl.Native")}
    for run in range(7):
        for key in (list(results) if run % 2 == 0 else reversed(results)):
            results[key].append(measure(root / "build" / key / "Zyl.Desktop.exe"))
    (root/"bench/desktop-start.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
