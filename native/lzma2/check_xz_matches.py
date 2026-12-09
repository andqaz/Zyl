"""Сверяет поток XZ двух сборок кодека и распаковывает его через liblzma.

Передайте пути к контрольному и изменённому 7zr. Корпус покрывает границы
словаря, короткие хвосты, длинные совпадения и неповторяющиеся данные.
"""

import argparse
import lzma
import random
import subprocess
from pathlib import Path


def check(reference: Path, candidate: Path) -> None:
    """Проверяет равенство архивов и содержимого при двух глубинах поиска HC4."""
    random_block = random.Random(3719).randbytes(768 << 10)
    mixed = random_block + bytes(512 << 10) + random_block + random_block[-127:]
    for data in (b"", b"abc", bytes(4095), mixed):
        for depth in (1, 4):
            args = ["a", "-txz", "-si", "-so", "-an", "-mx=1", "-mcrc=8",
                    "-ms=8m", "-mmt=4", f"-m0=LZMA2:d=1m:fb=32:mf=hc4:a=0:mc={depth}"]
            original, updated = (
                subprocess.run([exe, *args], input=data, stdout=subprocess.PIPE, check=True).stdout
                for exe in (reference, candidate)
            )
            if original != updated or lzma.decompress(updated) != data:
                raise ValueError(f"Расхождение при длине {len(data)} и глубине {depth}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    check(args.reference.resolve(), args.candidate.resolve())
