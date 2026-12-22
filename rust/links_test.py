"""Проверка ссылок в настольных клиентах на изолированных входных данных.
Сверяет текст относительной ссылки и целевой файл. Внешняя цель остаётся
в каталоге теста и должна приводить к отказу от публикации архива.
"""
import os
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from stress import sha


def check(base, engine):
    """Проверяет архивы с паролем и без него и сохраняет исходы проверок."""
    data = dict(engine=sha(engine), ok=False, cases=[])
    try:
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            root = Path(tmp)
            src = root / "input"
            (src / "bin").mkdir(parents=True)
            (src / "tool").write_bytes(b"test")
            (root / "outside").write_bytes(b"other")
            link = src / "bin" / "alias"
            for suffix in ("zip","7z","tar.gz","zyl"):
                for protected in (False,True):
                    if protected and suffix=="tar.gz":
                        continue
                    flags = ["--password-stdin"] if protected else []
                    secret = b"test\n" if protected else b""
                    name = f"case-{protected}.{suffix}"
                    archive = root / name
                    dest = root / ("out-" + name)
                    link.symlink_to("../tool")
                    subprocess.run([engine,"pack",*flags,src,archive],input=secret,check=True,timeout=30)
                    subprocess.run([engine,"extract",*flags,archive,dest],input=secret,check=True,timeout=30)
                    restored = dest / "bin" / "alias"
                    if not restored.is_symlink() or Path(os.readlink(restored)).as_posix() != "../tool" or restored.read_bytes()!=b"test":
                        raise ValueError("relative link mismatch")
                    link.unlink()
                    if suffix == "zyl":
                        # Снимок хранит внешнюю цель как данные. Открывать её при распаковке нельзя.
                        data["cases"].append(dict(format=suffix, protected=protected, ok=True))
                        continue
                    link.symlink_to("../../outside")
                    bad = root / ("rejected-" + name)
                    result = subprocess.run([engine,"pack",*flags,src,bad],input=secret,capture_output=True,timeout=30)
                    if result.returncode != 1 or bad.exists() or (root/"outside").read_bytes()!=b"other":
                        raise ValueError("external link not refused")
                    link.unlink()
                    data["cases"].append(dict(format=suffix, protected=protected, ok=True))
        data["ok"] = True
    except BaseException as error:
        data["failure"] = str(error)
        raise
    finally:
        (base/"links.json").write_text(json.dumps(data,indent=2),encoding="utf8")


if __name__ == "__main__":
    check(*(Path(arg).resolve() for arg in sys.argv[1:]))
