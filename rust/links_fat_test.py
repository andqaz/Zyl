"""Проверка копий ссылок в изолированной папке на смонтированном FAT-томе.
Архивы создаются links_cross_test.py на каждой из трёх платформ.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


def edge(path):
    """Создаёт ZIP с безопасной ссылкой, циклом и недоступными целями."""
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("data", b"data")
        for name, target in (("alias", "data"), ("loop", "loop"), ("lost", "missing"),
                             ("external", "../outside"), ("absolute", "/etc/passwd")):
            entry = zipfile.ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = 0o120777 << 16
            archive.writestr(entry, target)


def check(engine, mount):
    """Проверяет содержимое и сообщения ядра, затем удаляет результаты."""
    assert mount.is_mount()
    with tempfile.TemporaryDirectory(dir=mount) as tmp:
        root = Path(tmp)
        (root / "outside").write_bytes(b"private")
        edge(root / "edge.zip")
        samples = [Path(os + "." + fmt) for os in ("darwin", "linux", "win32")
                   for fmt in ("zip", "7z", "zyl")]
        for src in samples + [root / "edge.zip"]:
            dest = root / (src.name + "-out")
            result = subprocess.run([engine, "extract", "-progress", src, dest],
                                    capture_output=True, timeout=30)
            print(mount.name, src.name, result.returncode, flush=True)
            assert result.returncode == 0, result.stderr
            assert b"ZYL_FAT + alias" in result.stdout, result.stdout
            files = ["alias", "data"] if src.is_absolute() else ["alias", "bin/chain", "bin/тест", "hard"]
            skipped = ["loop", "lost", "external", "absolute"] if src.is_absolute() else ["aaa", "folder"]
            for name in files:
                path = dest / name
                assert not path.is_symlink() and path.read_bytes() == b"data", path
            for name in skipped:
                assert not (dest / name).exists() and not (dest / name).is_symlink()
                assert b"ZYL_FAT - " + name.encode() in result.stdout, result.stdout
            assert (root / "outside").read_bytes() == b"private"


if __name__ == "__main__":
    check(sys.argv[1], Path(sys.argv[2]).absolute())
