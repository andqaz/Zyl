"""Собирает кодеки из тех же ревизий и патчей, что использует сборка Windows."""

import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFLATE = "c8c56a20f8f621e6a966b716b31f1dedab6a41e3"
SEVENZIP = "d3296e39e1f1f92c7b41c0c3848e65640428d42d"


def checkout(root, repo, revision):
    """Получает точную ревизию upstream в пустой временный каталог."""
    subprocess.run(["git", "init", "-q", root], check=True)
    subprocess.run(
        ["git", "fetch", "-q", "--depth=1", f"https://github.com/{repo}.git", revision],
        cwd=root,
        check=True,
    )
    subprocess.run(
        ["git", "checkout", "--detach", "-q", revision], cwd=root, check=True
    )


def build_codecs(output, mac_cpu=None):
    """Возвращает каталог заголовка, статической библиотеки и полного 7zz."""
    output.mkdir(parents=True, exist_ok=True)
    stamp = output / "ready"
    digest = hashlib.sha256(Path(__file__).read_bytes())
    apple_silicon = sys.platform == "darwin" and (mac_cpu or os.uname().machine) == "arm64"
    batch_header = ROOT / "native/lzma2/ZylSmallFiles.h"
    if apple_silicon:
        digest.update(batch_header.read_bytes())
    for patch in sorted((ROOT / "native").glob("*/*.patch")):
        digest.update(patch.read_bytes())
    identity = digest.hexdigest()
    if stamp.is_file() and stamp.read_text() == identity:
        return
    with tempfile.TemporaryDirectory(dir=output) as temp:
        source = Path(temp)
        lib = source / "lib"
        checkout(lib, "ebiggers/libdeflate", DEFLATE)
        subprocess.run(
            ["git", "apply", ROOT / "native/deflate/segment.patch"], cwd=lib, check=True
        )
        obj = source / "obj"
        subprocess.run(
            [
                "cmake",
                "-S",
                lib,
                "-B",
                obj,
                "-DCMAKE_BUILD_TYPE=Release",
                *([f"-DCMAKE_OSX_ARCHITECTURES={mac_cpu}"] if mac_cpu else []),
                "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
                "-DLIBDEFLATE_BUILD_SHARED_LIB=OFF",
                "-DLIBDEFLATE_BUILD_GZIP=OFF",
            ],
            check=True,
        )
        subprocess.run(["cmake", "--build", obj, "--parallel"], check=True)
        shutil.copy2(next(obj.rglob("libdeflate.a")), output)
        shutil.copy2(lib / "libdeflate.h", output)
        shutil.copy2(lib / "COPYING", output / "libdeflate-COPYING.txt")
        seven = source / "seven"
        checkout(seven, "ip7z/7zip", SEVENZIP)
        subprocess.run(
            ["git", "apply", ROOT / "native/lzma2/encoder.patch",
             ROOT / "native/lzma2/short-stream.patch",
             ROOT / "native/lzma2/bt-match.patch"], cwd=seven, check=True
        )
        subprocess.run(
            [
                "git",
                "apply",
                "--unidiff-zero",
                ROOT / "native/zip/stream-descriptor.patch",
            ],
            cwd=seven,
            check=True,
        )
        subprocess.run(
            ["git", "apply", ROOT / "native/zip/posix-codepages.patch"],
            cwd=seven,
            check=True,
        )
        bundle = seven / "CPP/7zip/Bundles/Alone2"
        if apple_silicon:
            subprocess.run(
                ["git", "apply", ROOT / "native/lzma2/mac-files.patch"],
                cwd=seven,
                check=True,
            )
            shutil.copy2(batch_header, seven / "CPP/7zip/Archive/7z")
        subprocess.run(
            [
                "make",
                "-f",
                "makefile.gcc",
                f"-j{min(os.cpu_count() or 2, 8)}",
                *(["MY_LIBS=-liconv"] if sys.platform == "darwin" else []),
                *([f"CC=clang -arch {mac_cpu}", f"CXX=clang++ -arch {mac_cpu}"] if mac_cpu else []),
            ],
            cwd=bundle,
            check=True,
        )
        shutil.copy2(next(bundle.rglob("7zz")), output)
        for name in ("License.txt", "copying.txt"):
            shutil.copy2(seven / "DOC" / name, output / ("7zip-" + name))
    stamp.write_text(identity)
