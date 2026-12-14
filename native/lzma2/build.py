"""Сборка контрольного 7zr и кодировщика Zyl из одного зафиксированного коммита ip7z/7zip."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / "build"
REVISION = "d3296e39e1f1f92c7b41c0c3848e65640428d42d"


def compile_engine(bundle):
    """Собирает публичную конфигурацию Alone7z штатным makefile выбранной платформы."""
    if os.name == "nt":
        target = os.environ.get("VSCMD_ARG_TGT_ARCH", "x64")
        options = ["PLATFORM="+target, "CC=cl.exe", "CXX=cl.exe"]
        if target == "arm64" and not shutil.which("clang-cl"):
            options.append("NO_ASM_GNU=1")
        subprocess.run(["nmake", "/nologo", *options], cwd=bundle, check=True)
        return bundle / target / "7zr.exe"
    subprocess.run(["make", "-j8", "-f", "makefile.gcc"], cwd=bundle, check=True)
    return bundle / "_o/7zr"


def main():
    """Загружает исходники, проверяет хеш, собирает обе версии и копирует лицензии в build."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", type=Path, default=OUT)
    output = parser.parse_args().out.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        src = Path(tmp)
        subprocess.run(["git", "init", "-q"], cwd=src, check=True)
        local = OUT / "upstream"
        remote = "https://github.com/ip7z/7zip.git"
        if (local / ".git").exists() and subprocess.run(
            ["git", "cat-file", "-e", REVISION], cwd=local, stderr=subprocess.DEVNULL
        ).returncode == 0:
            remote = str(local)
        subprocess.run(["git", "fetch", "--depth=1", remote, REVISION], cwd=src, check=True)
        subprocess.run(["git", "checkout", "--detach", REVISION], cwd=src, check=True)
        bundle = src / "CPP/7zip/Bundles/Alone7z"
        stock = compile_engine(bundle)
        shutil.copy2(stock, output / ("baseline-7zr" + stock.suffix))
        subprocess.run(["git", "apply", str(HERE / "encoder.patch")], cwd=src, check=True)
        subprocess.run(["git", "apply", str(HERE / "short-stream.patch")], cwd=src, check=True)
        subprocess.run(["git", "apply", str(HERE / "bt-match.patch")], cwd=src, check=True)
        if os.name == "nt":
            subprocess.run(["git", "apply", str(HERE / "windows-input.patch")], cwd=src, check=True)
        modified = compile_engine(bundle)
        shutil.copy2(modified, output / ("zyl-7zr" + modified.suffix))
        for name in ("License.txt", "copying.txt"):
            shutil.copy2(src / "DOC" / name, output / ("7zip-" + name))


if __name__ == "__main__":
    main()
