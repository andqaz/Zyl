"""Проверяет одну публикацию смешанной очереди через рабочий обработчик Zyl.
Отдельные архивы покрывают ZIP64, шифрование заголовка 7z, отмену и неверный пароль.
"""
import ctypes
from ctypes import wintypes
import hashlib
import msvcrt
from pathlib import Path
import subprocess
import tempfile
import zipfile

BUILD = Path(__file__).resolve().parents[2] / "build"
BIN = BUILD / "Zyl.Native"
CHECK = BUILD / "desktop-win32/change-check.exe"


def exercise(root, fmt, large, secret):
    """Сверяет сохранённую, добавленную и заменённую записи и рекурсивное удаление."""
    src = root / "input"
    (src / "nested/drop").mkdir(parents=True)
    (src / "keep.txt").write_bytes(b"keep")
    (src / "nested/drop/gone").write_bytes(b"gone")
    (src / "nested/edit.txt").write_bytes(b"old")
    (src / "nested/drop-neighbor").write_bytes(b"neighbor")
    (src / "folder").mkdir()
    (src / "folder/item.txt").write_bytes(b"folder content")
    if large:
        with (src / "large.bin").open("wb") as stream:
            count = wintypes.DWORD()
            handle = wintypes.HANDLE(msvcrt.get_osfhandle(stream.fileno()))
            if not ctypes.windll.kernel32.DeviceIoControl(handle, 0x900C4, None, 0, None, 0, ctypes.byref(count), None):
                raise ctypes.WinError()
            stream.truncate((1 << 32) + 17)
    archive = root / ("original." + fmt)
    key = ["-p"+secret] if secret else []
    crypto = (["-mhe=on"] if fmt=="7z" else ["-mem=AES256"]) if secret else []
    engine = BIN / "7z.exe"
    subprocess.run([engine,"a","-mx=1",*key,*crypto,archive,"."],cwd=src,stdout=subprocess.DEVNULL,check=True)
    if large:
        with zipfile.ZipFile(archive) as reader:
            assert reader.getinfo("large.bin").file_size > (1 << 32)
    added = root / "added"; added.mkdir()
    (added / "zero").touch()
    (added / "empty").mkdir()
    incoming = root / "new-content.txt"
    incoming.write_bytes(b"modified")
    args = ["delete","nested/drop","-","replace","nested/edit.txt",incoming,"add","nested/added",added,
            "rename","keep.txt","Құжат.txt","rename","folder","Папка"]
    def batch(password, mode="batch", extra=()):
        return subprocess.run([CHECK,BIN,mode,archive,"/",*args,*extra],
                              input=(password+"\n").encode(),capture_output=True)
    original = hashlib.sha256(archive.read_bytes()).digest()
    if secret:
        assert batch("wrong").returncode
        assert hashlib.sha256(archive.read_bytes()).digest() == original
    if not large:
        import os
        slow = root / "slow"
        slow.write_bytes(os.urandom(20<<20))
        assert batch(secret,"batch-cancel",["add","slow",slow]).returncode
        assert hashlib.sha256(archive.read_bytes()).digest() == original
    assert batch(secret,extra=["rename","nested/edit.txt","nested/drop-neighbor"]).returncode
    assert hashlib.sha256(archive.read_bytes()).digest()==original
    result = batch(secret)
    assert result.returncode == 0, result.stderr
    subprocess.run([engine,"t",*key,archive],stdout=subprocess.DEVNULL,check=True)
    listing = subprocess.check_output([engine,"l","-slt","-ba","-sccUTF-8",*key,archive]).decode("utf-8")
    records = {line[7:].replace("\\","/"): block for block in listing.replace("\r","").split("\n\n")
               for line in block.splitlines() if line.startswith("Path = ")}
    assert "nested/drop" not in records and "nested/drop/gone" not in records
    assert "nested/added/empty" in records
    for name,data in [("Құжат.txt",b"keep"),("Папка/item.txt",b"folder content"),("nested/drop-neighbor",b"neighbor"),
                      ("nested/edit.txt",b"modified"),("nested/added/zero",b"")]:
        assert subprocess.check_output([engine,"x","-so","-bso0",*key,archive,name]) == data
    if secret:
        assert "Encrypted = +" in records["nested/edit.txt"]
        assert subprocess.run([engine,"x","-pwrong","-so","-bso0",archive,"nested/edit.txt"],
                              capture_output=True).returncode
    assert not list(root.glob(".zyl-change-*")) and not list(root.glob("*.zyl-save.lock"))
    print("OK", "ZIP64" if large else fmt, "encrypted" if secret else "plain", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        for fmt, large in [("zip",False),("7z",False),("zip",True)]:
            for password in ("","batch-test-password"):
                exercise(Path(folder)/(fmt+str(large)+str(bool(password))),fmt,large,password)
