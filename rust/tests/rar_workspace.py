"""Проверяет публикацию малого RAR через CLI без внешних архивов.

Принимает путь к zyl-rs и временный каталог прогона внутри build.
Формирует RAR4 без сжатия и меняет данные после расчёта CRC.
"""
import argparse
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path


def header(kind: int, flags: int, fields: bytes) -> bytes:
    """Собрать заголовок блока RAR4 с младшими 16 битами CRC32."""
    data = struct.pack("<BHH", kind, flags, 7 + len(fields)) + fields
    return struct.pack("<H", zlib.crc32(data) & 0xffff) + data


def archive(name: bytes, content: bytes, damaged: bool) -> bytes:
    """Возвращает архив с валидным заголовком даже при повреждении данных."""
    fields = struct.pack(
        "<IIBIIBBHI", len(content), len(content), 3, zlib.crc32(content),
        0x50210000, 20, 0x30, len(name), 0o100644,
    )
    payload = bytes([content[0] ^ 1]) + content[1:] if damaged else content
    return (b"Rar!\x1a\x07\x00" + header(0x73, 0, bytes(6))
            + header(0x74, 0x8000, fields + name) + payload + header(0x7b, 0, b""))


def check(cli: Path, root: Path, name: str, damaged: bool) -> None:
    """Проверить результат, отсутствие промежуточных деревьев и сохранность соседей."""
    with tempfile.TemporaryDirectory(dir=root) as folder:
        base = Path(folder)
        source, dest = base / "small.rar", base / "out"
        payload = b"workspace check" * 4096
        source.write_bytes(archive(name.encode(), payload, damaged))
        neighbor = base / ".zyl-work-neighbor"
        neighbor.mkdir()
        marker = neighbor / "marker"
        marker.write_bytes(b"keep")
        result = subprocess.run([cli, "extract", source, dest], capture_output=True, timeout=15)
        assert (result.returncode != 0) == damaged, result.stderr
        assert dest.exists() != damaged
        if not damaged:
            assert (dest / name).read_bytes() == payload
        assert marker.read_bytes() == b"keep"
        assert set(base.iterdir()) == {source, neighbor} | ({dest} if not damaged else set())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    for member in ("data.bin", "nested/data.bin"):
        for corrupt in (False, True):
            check(args.cli.resolve(), args.root, member, corrupt)
    print("4 RAR workspace checks OK")
