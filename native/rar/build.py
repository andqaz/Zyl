"""Собирает статический декодер RAR для ядра Zyl из закреплённого модуля Go.

Исходники меняются только в каталоге сборки. Ядро использует тот же
модифицированный пакет через отдельный modfile и тег zyl_rar.
"""

import argparse
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
MODULE = "github.com/nwaples/rardecode/v2"
VERSION = "v2.4.6"


def build(go: str, output: Path) -> None:
    """Проверяет версию, применяет патч и собирает пакет для текущих GOOS/GOARCH."""
    output.mkdir(parents=True, exist_ok=True)
    info = json.loads(subprocess.check_output(
        [go, "mod", "download", "-json", MODULE], cwd=ROOT
    ))
    if info["Version"] != VERSION:
        raise ValueError("Проверьте патч RAR перед сменой версии rardecode")
    # Публикуем готовые файлы после успешного применения патча.
    source = output / "rardecode"
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        stage = Path(tmp)
        for file in Path(info["Dir"]).iterdir():
            if file.suffix == ".go" or file.name in ("go.mod", "LICENSE"):
                shutil.copyfile(file, stage / file.name)
        # Отдельный корень Git нужен, иначе apply из подпапки репозитория
        # Zyl может пропустить пути, заданные относительно модуля.
        subprocess.run(["git", "init", "-q"], cwd=stage, check=True)
        subprocess.run(["git", "apply", "--no-index", HERE / "decode.patch", HERE / "window.patch"],
                       cwd=stage, check=True)
        shutil.copyfile(HERE / "size.go.src", stage / "zyl_size.go")
        shutil.copyfile(HERE / "decoder_test.go.src", stage / "zyl_decoder_test.go")
        source.mkdir(exist_ok=True)
        for file in stage.iterdir():
            if file.is_file():
                file.replace(source / file.name)
    modfile = output / "zyl-rar.mod"
    for ext in ("mod", "sum"):
        shutil.copyfile(ROOT / f"go.{ext}", modfile.with_suffix(f".{ext}"))
    subprocess.run([go, "mod", "edit", f"-modfile={modfile}",
                    f"-replace={MODULE}={source.as_posix()}"], cwd=ROOT, check=True)
    subprocess.run([go, "build", "-trimpath", f"-modfile={modfile}", "-buildmode=archive",
                    "-o", output / "zyl-rar.a", MODULE], cwd=ROOT, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--go", default="go")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    build(args.go, args.out.resolve())
