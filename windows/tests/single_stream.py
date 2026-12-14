"""Проверяет штатный Windows CLI и переносимый путь pack/extract на одинаковых
входах. Запускается из корня проекта после сборки zyl.exe."""

import bz2
import gzip
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

exe = Path(sys.argv[1] if len(sys.argv) > 1 else "build/Zyl.Native/zyl.exe").resolve()


def cli(*args, success=True):
    """Запускает публичную команду и проверяет ожидаемый исход операции."""
    cmd = [str(exe), *map(str, args)]
    result = subprocess.run(cmd, capture_output=True, check=False)
    assert (result.returncode == 0) == success, (args, result.stderr)
    return result


def verify(folder, ext):
    """Проверяет пустые файлы, несколько кадров, обрывы и отказ от перезаписи."""
    samples = [b"", "Сәлем, мир!".encode() * 198, os.urandom(320000)]
    frames = []
    for index, data in enumerate(samples):
        source = folder / f"исходник {index}"
        source.write_bytes(data)
        packed = folder / f"server-{index}.{ext}"
        cli("compress", source, packed)
        frames.append(packed.read_bytes())
        output = folder / f"result-{index}"
        cli("decompress", packed, output)
        assert output.read_bytes() == data
        cli("decompress", packed, output, success=False)
        assert output.read_bytes() == data
        portable = folder / f"portable-{index}.{ext}"
        cli("pack", "-progress", source, portable)
        extracted = folder / f"folder-{index}"
        cli("extract", "-progress", portable, extracted)
        assert (extracted / portable.stem).read_bytes() == data
    joined = folder / f"joined.{ext}"
    joined.write_bytes(b"".join(frames))
    listing = json.loads(cli("catalog", joined).stdout)
    assert (
        len(listing) == 1
        and listing[0]["Name"] == "joined"
        and listing[0]["Size"] == sum(map(len, samples))
    )
    assert b"joined" in cli("list", joined).stdout
    assert cli("read", joined, "joined").stdout == b"".join(samples)
    cli("read", joined, "different", success=False)
    result = folder / "joined"
    cli("decompress", joined, result)
    assert result.read_bytes() == b"".join(samples)
    cli("extract", joined, folder / "multiple")
    assert (folder / "multiple" / "joined").read_bytes() == b"".join(samples)
    for size in (0, 1, len(frames[-1]) - 2):
        broken = folder / f"broken.{ext}"
        broken.write_bytes(frames[-1][:size])
        cli("decompress", broken, folder / "missing", success=False)
        assert not (folder / "missing").exists()
        cli("extract", broken, folder / "missing-dir", success=False)
        assert not (folder / "missing-dir").exists()
    for level in (5, 9):
        archive = folder / f"level-{level}.{ext.upper()}"
        cli("compress", "-level", str(level), source, archive)
        restored = folder / f"restored-{level}"
        cli("decompress", archive, restored)
        assert restored.read_bytes() == samples[-1]
    corrupt = folder / f"checksum.{ext}"
    damaged = bytearray(frames[-1])
    damaged[len(damaged) // 2] ^= 0x40
    corrupt.write_bytes(damaged)
    cli("decompress", corrupt, folder / "damaged", success=False)
    assert not (folder / "damaged").exists()
    cli("compress", folder, folder.parent / ("directory." + ext), success=False)
    print(ext, "OK", flush=True)


def verify_block_boundaries(folder):
    """Сверяет циклические сдвиги BWT и повторный запуск gzip после частичной записи."""
    for period in (1, 2, 3, 17, 127, 511, 512, 513):
        pattern = bytes((i * 13 + i // 7) % 251 for i in range(period))
        data = (pattern * (310000 // period)) + pattern[: period // 2]
        source = folder / f"repeat-{period}"
        source.write_bytes(data)
        archive = source.with_suffix(".bz2")
        cli("compress", source, archive)
        assert bz2.decompress(archive.read_bytes()) == data

    # Несколько индексированных блоков XZ меняют окна отображения на ходу.
    large = folder / "multi-block"
    payload = os.urandom(620001) * 9
    large.write_bytes(payload)
    xz = large.with_suffix(".xz")
    cli("compress", large, xz)
    restored = folder / "decoded"
    cli("decompress", xz, restored)
    assert restored.read_bytes() == payload
    corrupt = bytearray(xz.read_bytes())
    corrupt[len(corrupt) // 2] ^= 1
    xz.write_bytes(corrupt)
    cli("decompress", xz, folder / "broken-xz", success=False)
    assert not (folder / "broken-xz").exists()

    first = b"prefix" * 50000
    second = b"large external member" * 100000
    packed = gzip.compress(first) + gzip.compress(second)
    archive = folder / "external.gz"
    archive.write_bytes(packed)
    result = folder / "external"
    cli("decompress", archive, result)
    assert result.read_bytes() == first + second
    archive.write_bytes(packed[:-6])
    cli("decompress", archive, folder / "truncated", success=False)
    assert not (folder / "truncated").exists()


with tempfile.TemporaryDirectory() as t:
    verify_block_boundaries(Path(t))
    for extension in ("gz", "xz", "bz2", "zst", "lz4"):
        folder = Path(t) / extension
        folder.mkdir()
        verify(folder, extension)
    # Длинная история пересекает границы представлений. Случайный префикс
    # также переводит LZ4 на прямую запись с неполным последним сектором.
    source = Path(t) / "large"
    chunk = os.urandom(380001)
    data = os.urandom(650017) + b"".join(chunk[i:] for i in range(37))
    source.write_bytes(data)
    for ext in ("zst", "lz4"):
        archive = Path(t) / ("large." + ext)
        cli("compress", source, archive)
        frame = archive.read_bytes()
        for suffix, packed, expected in [
            ("one", frame, data),
            ("two", frame + frame, data + data),
            ("short", frame[:-1], None),
            ("crc", frame[:-1] + bytes([frame[-1] ^ 1]), None),
        ]:
            archive.write_bytes(packed)
            output = Path(t) / (ext + suffix)
            cli("decompress", archive, output, success=expected is not None)
            if expected is None:
                assert not output.exists()
                assert not list(Path(t).glob(".zyl-stream-*"))
            else:
                assert output.read_bytes() == expected
    source = Path(t) / "tree"
    source.mkdir()
    (source / "main.txt").write_bytes(b"tar regression")
    archive = Path(t) / "tree.TAR.GZ"
    cli("pack", source, archive)
    cli("extract", archive, Path(t) / "tree-out")
    assert (Path(t) / "tree-out/main.txt").read_bytes() == b"tar regression"
