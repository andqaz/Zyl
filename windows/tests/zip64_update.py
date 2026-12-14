"""Проверяет изменение потокового ZIP64 тем же обработчиком, который вызывает
окно Zyl. Разреженный файл позволяет проверить границу 4 ГиБ на NTFS.
"""
import ctypes
from ctypes import wintypes
import hashlib
import msvcrt
from pathlib import Path
import struct
import subprocess
import tempfile
import zipfile


def exercise(root, binaries, checker):
    """Проверяет удаление соседней записи и отказ при повреждённом дескрипторе."""
    source = root / "input"
    source.mkdir()
    large = source / "large.bin"
    with large.open("wb") as stream:
        returned = wintypes.DWORD()
        handle = wintypes.HANDLE(msvcrt.get_osfhandle(stream.fileno()))
        if not ctypes.windll.kernel32.DeviceIoControl(
                handle, 0x900C4, None, 0, None, 0, ctypes.byref(returned), None):
            raise ctypes.WinError()
        stream.truncate((1 << 32) + 4096)
    (source / "drop").mkdir()
    (source / "drop/member.txt").write_bytes(b"remove")
    archive = root / "fixture.zip"
    subprocess.run([binaries / "zyl.exe", "pack", source, archive], check=True)
    with zipfile.ZipFile(archive) as reader:
        entry = reader.getinfo("large.bin")
        assert entry.flag_bits & 8 and entry.file_size == large.stat().st_size
    with archive.open("rb") as stream:
        stream.seek(entry.header_offset + 26)
        name_len, extra_len = struct.unpack("<HH", stream.read(4))
        stream.seek(name_len + extra_len + entry.compress_size, 1)
        descriptor = stream.tell()
        assert struct.unpack("<IIQQ", stream.read(24)) == (
            0x08074B50, entry.CRC, entry.compress_size, entry.file_size)

    damaged = root / "damaged.zip"
    data = bytearray(archive.read_bytes())
    data[descriptor + 4] ^= 1
    damaged.write_bytes(data)
    before = hashlib.sha256(data).digest()
    for target, success in [(damaged, False), (archive, True)]:
        result = subprocess.run([checker, binaries, "delete", target, "/", "drop"], input=b"\n")
        assert (result.returncode == 0) == success
    assert hashlib.sha256(damaged.read_bytes()).digest() == before
    with zipfile.ZipFile(archive) as reader:
        assert reader.namelist() == ["large.bin"]
        assert reader.testzip() is None


if __name__ == "__main__":
    build = Path(__file__).resolve().parents[2] / "build"
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(tmp), build / "Zyl.Native", build / "desktop-win32/change-check.exe")
