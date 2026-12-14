"""Проверяет Win32-распаковку ZIP и 7z с паролем, отмену и удаление рабочих данных на Windows."""
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import tempfile
import time
import zipfile

user = c.windll.user32
install = Path(os.environ["LOCALAPPDATA"]) / "Programs/Zyl"
callback = c.WINFUNCTYPE(w.BOOL,w.HWND,w.LPARAM)


def wait_window(process, password=False):
    """Находит видимый диалог данного процесса по его дочернему элементу."""
    for _ in range(200):
        found = []
        @callback
        def visit(hwnd, unused):
            pid = w.DWORD()
            user.GetWindowThreadProcessId(hwnd,c.byref(pid))
            if pid.value == process.pid and user.IsWindowVisible(hwnd) and user.GetDlgItem(hwnd,116 if password else 113):
                found.append(hwnd)
            return True
        user.EnumWindows(visit,0)
        if found:
            return found[0]
        if process.poll() is not None:
            break
        time.sleep(.025)
    raise RuntimeError("Не найден диалог пароля" if password else "Не найдено окно прогресса")


def main():
    """Сверяет восстановленные байты и проверяет закрытие запущенной операции."""
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source=root/"inputs"/"исходник.txt"
        source.parent.mkdir()
        source.write_bytes(b"Zyl Win32 progress\n"*120)
        for ext in ("zip","7z"):
            dest=root/ext
            dest.mkdir()
            archive=dest/("archive-"+ext+"."+ext)
            subprocess.run([install/"zyl.exe","pack","-password",source,archive],
                           input=b"Zyl-check-17\n",stdout=subprocess.DEVNULL,check=True)
            with subprocess.Popen([install/"Zyl.Progress.exe","extract",archive]) as process:
                dialog=wait_window(process,True)
                print("password dialog",ext,flush=True)
                edit=user.GetDlgItem(dialog,116)
                for letter in "Zyl-check-17":
                    user.SendMessageW(edit,0x102,ord(letter),0)
                user.PostMessageW(dialog,0x111,1,0)
                try:
                    code=process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    raise
                if code!=0:
                    raise RuntimeError(f"{ext} exit {code}")
            assert (dest/source.name).read_bytes()==source.read_bytes()
            print("OK encrypted",ext,flush=True)
        archive=root/"cancel.zip"
        block=b"0123456789abcdef"*65536
        with zipfile.ZipFile(archive,"w",zipfile.ZIP_DEFLATED,compresslevel=1) as output:
            with output.open("large.bin","w",force_zip64=True) as stream:
                for _ in range(512):
                    stream.write(block)
        with subprocess.Popen([install/"Zyl.Progress.exe","extract",archive]) as process:
            hwnd=wait_window(process)
            time.sleep(.05)
            user.PostMessageW(hwnd,0x100,0x1b,0)
            assert process.wait(timeout=10)==2
        assert not (root/"cancel").exists() and not list(root.glob(".zyl-work-*"))
        print("OK extract cancel and cleanup")


if __name__=="__main__":
    main()
