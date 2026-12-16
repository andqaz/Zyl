"""Проверка пакетного кодирования независимых файлов 7z на Apple Silicon.

Сравнивает выход Zyl с последовательной упаковкой и проверяет архив
независимым 7-Zip. Тестовые файлы живут только внутри build.
"""

import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile


def _run(core: Path, decoder: Path, work: Path) -> None:
    source = work / "input"
    source.mkdir()
    (source / "пусто").mkdir()
    (source / "empty").touch()
    # Число записей пересекает порог пакета и оставляет неполную последнюю группу.
    sizes = (4095, 4096, 4097, 65535, 65536, 65537)
    for index in range(65549):
        folder = source / f"жоба-{index // 1024}"
        if index % 1024 == 0:
            folder.mkdir()
        length = sizes[index % len(sizes)] if index % 97 == 0 else 16
        (folder / f"{index}.bin").write_bytes(hashlib.shake_256(str(index).encode()).digest(length))

    archives = []
    for threads in (2, 8):
        target = work / f"{threads}.7z"
        subprocess.run(
            [core, "pack", "-level", "5", "-j", str(threads), source, target],
            check=True, timeout=240, stdout=subprocess.DEVNULL,
        )
        archives.append(hashlib.sha256(target.read_bytes()).hexdigest())
    if archives[0] != archives[1]:
        raise AssertionError(f"Different 7z streams: {archives}")
    subprocess.run([decoder, "t", work / "8.7z"], check=True, timeout=180, stdout=subprocess.DEVNULL)
    print("PASS 65549 independent streams", archives[1])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("core", type=Path)
    parser.add_argument("decoder", type=Path)
    args = parser.parse_args()
    build = Path(__file__).resolve().parents[2] / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="mac-7z-", dir=build) as folder:
        _run(args.core.resolve(strict=True), args.decoder.resolve(strict=True), Path(folder))
