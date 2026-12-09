"""Сравнивает создание несжатых DMG на выделенном Mac. Таймер охватывает
команду создания, а проверка смонтированного тома выполняется отдельно.
"""

import argparse
import hashlib
import json
import os
import platform
import random
import shutil
import subprocess
import tempfile
import time
from pathlib import Path

import psutil


def fixture(source, manifest):
    """Восстанавливает смешанный набор и проверяет его по исходному манифесту."""
    rng = random.Random(197)
    for i in range(2000):
        size = (
            rng.randrange(32768, 1024 * 1024)
            if i % 10 == 0
            else rng.randrange(32, 16384)
        )
        data = (rng.randbytes(size // 2 + 1) * 2)[:size]
        name = f"project/dir{i // 50}/file{i}.bin"
        if hashlib.sha256(data).hexdigest() != manifest[name]:
            raise ValueError(name)
        path = source / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def measure(command):
    """Возвращает время до выхода и выборочный пик RSS дерева процессов."""
    start = time.monotonic()
    peak = 0
    with subprocess.Popen(command, stdout=subprocess.DEVNULL) as child:
        root = psutil.Process(child.pid)
        while child.poll() is None:
            try:
                family = [root, *root.children(recursive=True)]
            except psutil.NoSuchProcess:
                continue
            rss = 0
            for proc in family:
                try:
                    rss += proc.memory_info().rss
                except psutil.NoSuchProcess:
                    pass
            peak = max(peak, rss)
            time.sleep(0.01)
        if child.returncode:
            raise subprocess.CalledProcessError(child.returncode, command)
    if not peak:
        raise RuntimeError("No RSS samples")
    return time.monotonic() - start, peak


def verify(image, mount, expected):
    """Сверяет пути и все файлы исходного дерева через штатное подключение UDIF."""
    subprocess.run(
        ["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", mount, image],
        check=True,
    )
    try:
        actual = {
            path.relative_to(mount).as_posix(): hashlib.sha256(
                path.read_bytes()
            ).hexdigest()
            for path in (mount / "project").rglob("*")
            if path.is_file()
        }
        if actual != expected:
            raise ValueError(f"{image}: content differs ({len(actual)} files)")
        return len(actual)
    finally:
        subprocess.run(["hdiutil", "detach", mount], check=True)


def verify_previous(image, expected):
    """Прежние образы не подключались на macOS, их читает независимый 7-Zip."""
    with tempfile.TemporaryDirectory() as path:
        tool = shutil.which("7zz") or shutil.which("7z")
        subprocess.run(
            [tool, "x", "-y", "-o" + path, image], check=True, stdout=subprocess.DEVNULL
        )
        root = Path(path)
        result = {
            p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob("*")
            if p.is_file()
        }
        if result != expected:
            raise ValueError("Previous DMG content differs")
        return len(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zyl", type=Path)
    parser.add_argument("previous", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    expected = json.loads(
        Path(__file__).with_name("iso-create-manifest.json").read_text()
    )
    if platform.system() != "Darwin" or len(expected) != 2000:
        raise RuntimeError("Expected macOS and the 2000-file reference manifest")
    with tempfile.TemporaryDirectory() as tmp, args.output.open("x") as log:
        parent = Path(tmp)
        source, mount = parent / "input", parent / "mount"
        fixture(source, expected)
        mount.mkdir()
        for series, count, competitor in [
            ("hdiutil", 8, "hdiutil"),
            ("baseline", 4, "previous"),
        ]:
            for pair in range(1, count + 1):
                for tool in ["Zyl", competitor] if pair % 2 else [competitor, "Zyl"]:
                    image = parent / f"{series}-{pair}-{tool}.dmg"
                    command = (
                        [
                            "hdiutil",
                            "create",
                            "-srcfolder",
                            source,
                            "-volname",
                            "ZYL",
                            "-fs",
                            "HFS+",
                            "-format",
                            "UDRO",
                            image,
                        ]
                        if tool == "hdiutil"
                        else [
                            args.zyl.resolve()
                            if tool == "Zyl"
                            else args.previous.resolve(),
                            "pack",
                            source,
                            image,
                        ]
                    )
                    os.sync()
                    subprocess.run(["sudo", "-n", "/usr/sbin/purge"], check=True)
                    seconds, rss = measure(command)
                    row = {
                        "series": series,
                        "pair": pair,
                        "tool": tool,
                        "seconds": seconds,
                        "peak_sampled_tree_rss": rss,
                        "bytes": image.stat().st_size,
                        "verified": verify_previous(image, expected)
                        if tool == "previous"
                        else verify(image, mount, expected),
                        "os": platform.platform(),
                    }
                    print(json.dumps(row), file=log, flush=True)
                    print(json.dumps(row), flush=True)
                    image.unlink()


if __name__ == "__main__":
    main()
