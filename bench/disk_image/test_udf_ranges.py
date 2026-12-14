"""Проверяет большие записи UDF через Win32 CLI и независимый генератор IMAPI2.
Сверяет полные файлы и прогресс с комплектным и со штатным обработчиком 7-Zip.
"""

import argparse
import binascii
import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

from verify_samples import tree


def fragment_member(image, size):
    """Меняет местами первые два сектора файла и описывает их тремя экстентами UDF 1.02."""
    sector = 2048
    with image.open("r+b") as file:
        partition = None
        for offset in range(0, image.stat().st_size, sector):
            file.seek(offset)
            record = bytearray(file.read(sector))
            tag = struct.unpack_from("<H", record)[0]
            if tag == 5:
                partition = struct.unpack_from("<I", record, 188)[0]
            if tag != 261 or struct.unpack_from("<Q", record, 56)[0] != size:
                continue
            # IMAPI2 записывает простой файл с единственным short_ad.
            attrs, descriptors = struct.unpack_from("<II", record, 168)
            length, block = struct.unpack_from("<II", record, 176)
            if partition is None or (attrs, descriptors, length) != (0, 8, size):
                raise ValueError("Unexpected IMAPI2 layout")
            payload = (partition + block) * sector
            file.seek(payload)
            first, second = file.read(sector), file.read(sector)
            file.seek(payload)
            file.write(second + first)
            struct.pack_into("<I", record, 172, 24)
            struct.pack_into(
                "<IIIIII",
                record,
                176,
                sector,
                block + 1,
                sector,
                block,
                size - 2 * sector,
                block + 2,
            )
            crc_length = 176 + 24 - 16
            struct.pack_into(
                "<HH",
                record,
                8,
                binascii.crc_hqx(record[16 : 16 + crc_length], 0),
                crc_length,
            )
            record[4] = 0
            record[4] = sum(record[:16]) & 255
            file.seek(offset)
            file.write(record)
            return
        raise ValueError("UDF file entry not found")


def check(zyl, imapi, stock_dll):
    """Проверяет пороги 8 МиБ, конец сектора и остаток следующего пакета."""
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source = root / "input"
        source.mkdir()
        for name, size in [
            ("aligned.bin", 8 << 20),
            ("odd.bin", (8 << 20) + 1),
            ("tail.bin", (16 << 20) + 8191),
            ("small.bin", 123),
        ]:
            with (source / name).open("wb") as file:
                remaining = size
                while remaining:
                    part = min(1 << 20, remaining)
                    file.write(os.urandom(part))
                    remaining -= part
        expected = tree(source)
        image = root / "fixture.iso"
        subprocess.run([imapi, source, image, "--udf"], check=True)
        fragment_member(image, (16 << 20) + 8191)
        stock = root / "stock"
        stock.mkdir()
        shutil.copy2(zyl, stock / "zyl.exe")
        shutil.copy2(stock_dll, stock / "7z.dll")
        for index, executable in enumerate([zyl, stock / "zyl.exe"]):
            out = root / f"out-{index}"
            log = subprocess.check_output(
                [executable, "extract", "-progress", image, out], text=True
            )
            values = [
                int(line.split()[1])
                for line in log.splitlines()
                if line.startswith("PROGRESS ")
            ]
            if not values or values != sorted(values) or values[-1] != 100:
                raise ValueError(("progress", executable, values))
            if tree(out) != expected:
                raise ValueError(("SHA-256", executable))
            print(executable.name, "stock" if index else "bundled", "OK")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("zyl", type=Path)
    cli.add_argument("imapi", type=Path)
    cli.add_argument(
        "--stock", type=Path, default=Path(os.environ["ProgramFiles"]) / "7-Zip/7z.dll"
    )
    args = cli.parse_args()
    check(args.zyl.resolve(), args.imapi.resolve(), args.stock.resolve())
