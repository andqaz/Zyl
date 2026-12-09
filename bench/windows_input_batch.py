"""Проверка порядка файлов и обработки ошибок Windows при групповом открытии входов 7z.

Сопоставляет архивы штатного и изменённого 7zr, затем проверяет пароли, блокировки
и освобождение дескрипторов в изолированном временном каталоге.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from lzma2 import BUILD, PROFILE, digest


def pack(engine, source, output, extra=(), *, check=True):
    """Запускает кодировщик и возвращает результат, сохраняя сообщения при ошибке."""
    overrides = {option.partition("=")[0] for option in extra}
    settings = [option for option in PROFILE if option.partition("=")[0] not in overrides]
    return subprocess.run([engine, *settings, *extra, "--", output, "."], cwd=source,
                          capture_output=True, check=check)


def main():
    """Проверяет обычный и solid-режимы на границах окна предварительного открытия."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--engine", type=Path, default=BUILD / "zyl-7zr.exe")
    engine = parser.parse_args().engine.resolve()
    stock = BUILD / "baseline-7zr.exe"
    decoder = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        root = Path(tmp)
        source = root / "input"
        source.mkdir()
        for index in range(37):
            (source / f"Файл-{index:02}.txt").write_bytes(bytes([index]) * (1 + index))
        (source / "Файл-14.txt").write_bytes(bytes((4 << 20) + 1))
        for mode, threads in (("off", 1), ("off", 3), ("on", 8)):
            flags = [f"-ms={mode}", f"-mmt={threads}"]
            reference, actual = root / "ref.7z", root / "out.7z"
            pack(stock, source, reference, flags)
            pack(engine, source, actual, flags)
            assert digest(reference) == digest(actual)
            reference.unlink()
            actual.unlink()

        encrypted = root / "protected.7z"
        pack(engine, source, encrypted, ["-ms=on", "-pfixture", "-mhe=on"])
        decoded = root / "decoded"
        subprocess.run([decoder, "x", "-pfixture", "-o" + str(decoded), encrypted],
                       check=True, stdout=subprocess.DEVNULL)
        assert {p.name: digest(p) for p in decoded.iterdir()} == {
            p.name: digest(p) for p in source.iterdir()}

        # Открытый на запись источник требует штатной обработки sharing violation.
        with (source / "Файл-03.txt").open("r+b"):
            for exe in (stock, engine):
                output = root / "locked.7z"
                assert pack(exe, source, output, check=False).returncode != 0
                output.unlink(missing_ok=True)
            pack(engine, source, root / "shared.7z", ["-ssw"])
    print("Windows input batch checks passed")


if __name__ == "__main__":
    main()
