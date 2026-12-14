"""Дифференциальная проверка LZMA2 на границах блоков, при смене заполнителя и при ложном совпадении краёв."""
from pathlib import Path
import os
import random
import subprocess
import tempfile

from lzma2 import BUILD, PROFILE, digest


def main():
    """Сверяет байты двух кодировщиков и распакованные данные для каждого профиля."""
    engines = [BUILD / "baseline-7zr.exe", BUILD / "zyl-7zr.exe"]
    decoder = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    mib = 1 << 20
    with tempfile.TemporaryDirectory(dir=BUILD) as td:
        root = Path(td)
        entries = root / "input"
        entries.mkdir()
        # Смена распределения байтов проверяет обе ветви адаптации вероятностей литерала.
        generator = random.Random(1957)
        with (entries / "literal-model.bin").open("wb") as stream:
            for bits in (8, 3, 7, 2, 6, 4):
                stream.write(bytes(generator.getrandbits(bits) for _ in range(65536)))
        # Несжимаемое начало предшествует первой модели LZMA. После сжимаемого
        # участка такой же переход уже требует восстановления прежней модели.
        with (entries / "stored-compressed.bin").open("wb") as stream:
            for marker in (b"A", b"B"):
                stream.write(generator.randbytes(256 * 1024))
                stream.write(marker * (256 * 1024))
        for length in (0, 1, 7, 8, 9, 31, 32, 33, 272, 273, 274):
            (entries / f"tail-{length}").write_bytes(b"A" * length)
        with (entries / "crc-pages.bin").open("wb") as f:
            for i in range(8):
                f.write(bytes([1 << i]) * mib)
                f.write(bytes(range(256)) * (mib // 256))
        for tail in (-1, 0, 1):
            with (entries / f"blocks-{tail}.bin").open("wb") as f:
                for i in range(24):
                    chunk = bytearray([0 if i < 16 else 255]) * mib
                    if i == 13:
                        chunk[mib - 17] = 17
                    f.write(chunk)
                f.write(b"\xff" * (mib + tail))
        for threads, dictionary in ((1, "1m"), (2, "64k"), (8, "1m")):
            settings = [flag.replace("-mmt=8", f"-mmt={threads}").replace("d=1m", "d="+dictionary)
                        for flag in PROFILE]
            reference = None
            for engine in engines:
                archive = root / "test.7z"
                subprocess.run([engine, *settings, "--", archive, "."], cwd=entries,
                               check=True, stdout=subprocess.DEVNULL)
                sha = digest(archive)
                if reference is not None and reference != sha:
                    raise ValueError(f"Потоки LZMA2 различаются для {settings}")
                reference = sha
                subprocess.run([decoder, "t", archive], check=True, stdout=subprocess.DEVNULL)
                archive.unlink()
    print("LZMA2 differential checks passed")


if __name__ == "__main__":
    main()
