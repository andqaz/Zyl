"""Сверяет поток XZ двух сборок кодека и распаковывает его через liblzma.

Передайте пути к контрольному и изменённому 7zr. Корпус покрывает границы
словаря, короткие хвосты, длинные совпадения и неповторяющиеся данные.
"""

import argparse
import lzma
import random
import subprocess
from pathlib import Path


def _compare(reference: Path, candidate: Path, data: bytes, options: list[str]) -> None:
    args = ["a", "-txz", "-si", "-so", "-an", "-mcrc=8", *options]
    original, updated = (
        subprocess.run([exe, *args], input=data, stdout=subprocess.PIPE,
                       timeout=60, check=True).stdout
        for exe in (reference, candidate)
    )
    if original != updated or lzma.decompress(updated) != data:
        raise ValueError(f"Расхождение при длине {len(data)} и параметрах {options}")


def check(reference: Path, candidate: Path) -> None:
    """Сверяет HC4, HC5 и BT4 с контрольной сборкой, при расхождении выдаёт ValueError."""
    random_block = random.Random(3719).randbytes(768 << 10)
    mixed = random_block + bytes(512 << 10) + random_block + random_block[-127:]
    for data in (b"", b"abc", bytes(4095), mixed):
        for depth in (1, 4):
            _compare(reference, candidate, data, [
                "-mx=1", "-ms=8m", "-mmt=4", f"-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0:mc={depth}",
            ])

    # Граница опережающего чтения HC5, совпадающие начала и разный хвост.
    for n in (4, 5, 12, 13, 14, 32, 64, 273):
        block = random_block[:n]
        data = (block + b"a" + block + b"b") * 128 + mixed + block
        _compare(reference, candidate, data, [
            "-mx=1", "-mmt=2", "-m0=LZMA2:d=2m:fb=64:mf=hc5:a=0",
        ])

    # Несовпадение в каждом байте слова, короткие хвосты и предел длины LZMA.
    prefixes = b"".join(random_block[:n] + bytes([random_block[n] ^ 255])
                        for n in range(1, 274))
    for threads in (1, 2, 8):
        for length in (32, 64, 273):
            data = prefixes * 3 + mixed + prefixes[:length]
            _compare(reference, candidate, data, [
                "-mx=9", "-ms=1m", f"-mmt={threads}", f"-m0=LZMA2:d=1m:fb={length}:mf=bt4",
            ])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    check(args.reference.resolve(), args.candidate.resolve())
