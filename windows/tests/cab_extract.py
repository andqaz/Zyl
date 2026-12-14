"""Проверяет нативный CAB и загрузку общего ядра в собранном консольном Zyl.

Использует отдельный временный каталог для проверки прогресса, публикации,
конфликтов назначения и удаления частичного вывода при повреждении CAB.
"""
import hashlib
import json
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def check_cli(exe: Path, base: Path) -> None:
    """Проверяет файловое дерево на диске и протокол stdout реального CLI."""
    def call(*args, success=True):
        result = subprocess.run([exe, *args], capture_output=True, timeout=30)
        if success != (result.returncode == 0):
            raise AssertionError((args, result.returncode, result.stderr))
        return result.stdout.decode("utf-8")

    src = base / "source"
    folder = src / "Құжаттар"
    folder.mkdir(parents=True)
    data = random.Random(312).randbytes(72000) * 8
    (folder / "пример.bin").write_bytes(data)
    (folder / "空.txt").touch()
    cab = base / "sample.cab"
    call("pack", src, cab)
    assert len(json.loads(call("catalog", cab))) == 2
    for threads in (1, 8):
        dest = base / f"restore-{threads}"
        log = call("extract", f"-j={threads}", "-cp", "0", "--progress", "--", cab, dest)
        progress = [int(s.split()[1]) for s in log.splitlines() if s.startswith("PROGRESS ")]
        assert progress == sorted(progress) and progress[-1] == 100
        restored = dest / folder.name
        assert hashlib.sha256((restored / "пример.bin").read_bytes()).digest() == hashlib.sha256(data).digest()
        assert (restored / "空.txt").read_bytes() == b""
        call("extract", cab, dest, success=False)

    for suffix in ("", " (2)"):
        smart = base / (folder.name + suffix)
        assert f"OUTPUT {smart}" in call("extract", "-smart", cab, base / "target")
        assert (smart / "пример.bin").read_bytes() == data

    # Повреждаем только контрольную сумму первого блока, сохраняя индекс читаемым.
    payload = bytearray(cab.read_bytes())
    first_block = struct.unpack_from("<I", payload, 36)[0]
    payload[first_block] ^= 0x40
    broken = base / "broken.cab"
    broken.write_bytes(payload)
    call("extract", broken, base / "broken-output", success=False)
    assert not (base / "broken-output").exists()
    assert not list(base.glob(".zyl-extract-*"))

    other = base / "sample.zip"
    call("pack", src, other)
    call("extract", other, base / "zip-output")
    assert (base / "zip-output" / folder.name / "пример.bin").read_bytes() == data


if __name__ == "__main__":
    binary = Path(sys.argv[1] if len(sys.argv) > 1 else "build/Zyl.Native/zyl.exe").resolve()
    with tempfile.TemporaryDirectory() as temp:
        check_cli(binary, Path(temp))
    print("CAB and ZIP CLI checks passed")
