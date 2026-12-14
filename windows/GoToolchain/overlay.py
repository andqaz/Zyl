"""Готовит overlay сборки Windows с исправлением выделения памяти из Go upstream.

Используется только для стандартного модуля Go с известным исходным файлом.
Выбранные отдельно модули GOFIPS140 собираются штатным инструментарием.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


ORIGINAL_SHA256 = "bd3c834a29e31c93e56d81da54d4a874561814a86550de1456c8d6d40a9c5fda"
DRBG = Path("crypto/internal/fips140/drbg/entropy_fips140.go")
SCRATCH = Path("crypto/internal/entropy/scratch")


def main():
    """Записывает карту локальных файлов для go build без изменения установленного Go."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--go", required=True)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    env = json.loads(subprocess.check_output(
        [args.go, "env", "-json", "GOOS", "GOROOT", "GOFIPS140"]))
    src = Path(env["GOROOT"]) / "src"
    original = src / DRBG
    replacements = {}
    if env["GOOS"] == "windows" and env["GOFIPS140"] in ("off", "") and original.exists():
        digest = hashlib.sha256(original.read_bytes().replace(b"\r\n", b"\n")).hexdigest()
        if digest == ORIGINAL_SHA256:
            upstream = Path(__file__).resolve().parent / "upstream"
            files = [DRBG, *(SCRATCH / name for name in
                             ("scratch.go", "scratch_other.go", "scratch_test.go"))]
            replacements = {str(src / path): str(upstream / (path.name + ".src"))
                            for path in files}
    args.output.write_text(json.dumps({"Replace": replacements}, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
