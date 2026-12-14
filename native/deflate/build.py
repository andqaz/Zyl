"""Собирает x64 DLL Deflate из зафиксированной ревизии с патчем потоковых блоков Zyl для Windows."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
OUTPUT = HERE.parents[1] / "build"
REVISION = "c8c56a20f8f621e6a966b716b31f1dedab6a41e3"


def main():
    """Находит генератор MSVC, проверяет применимость патча и публикует библиотеку вместе с лицензией."""
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    installations = json.loads(subprocess.check_output([
        vswhere, "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
        "-format", "json", "-utf8"], encoding="utf-8-sig"))
    major = installations[0]["installationVersion"].split(".")[0]
    generator = {"17": "Visual Studio 17 2022", "18": "Visual Studio 18 2026"}[major]
    OUTPUT.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUTPUT) as work:
        source, obj = Path(work) / "source", Path(work) / "obj"
        subprocess.run(["git", "init", "-q", source], check=True)
        subprocess.run(["git", "fetch", "-q", "--depth=1", "https://github.com/ebiggers/libdeflate.git", REVISION], cwd=source, check=True)
        subprocess.run(["git", "checkout", "-q", "--detach", REVISION], cwd=source, check=True)
        subprocess.run(["git", "apply", HERE / "segment.patch"], cwd=source, check=True)
        subprocess.run(["cmake", "-S", source, "-B", obj, "-G", generator, "-A", os.environ.get("VSCMD_ARG_TGT_ARCH", "x64"),
                        "-DLIBDEFLATE_BUILD_GZIP=OFF", "-DLIBDEFLATE_BUILD_STATIC_LIB=OFF"], check=True)
        subprocess.run(["cmake", "--build", obj, "--config", "Release", "--parallel"], check=True)
        shutil.copy2(obj / "Release/deflate.dll", OUTPUT / "zyl-deflate.dll")
        shutil.copy2(source / "COPYING", OUTPUT / "libdeflate-COPYING.txt")


if __name__ == "__main__":
    main()
