"""Межсистемная проверка ссылок. Запускать в отдельном каталоге build.
Перед проверкой скопировать туда архивы со всех проверяемых платформ.
"""
import os
from pathlib import Path
import subprocess
import sys
import stat
import zipfile
import tempfile


def run(engine, action, *paths):
    """Запускает ядро с ограничением времени и сохраняет диагностику."""
    result = subprocess.run([engine, action, *paths], capture_output=True, timeout=30)
    if result.returncode:
        raise RuntimeError(result.stderr.decode(errors="replace"))
    return result.stderr


def create(engine, root):
    """Создаёт файлы, ссылки на каталог и файл, цепочку и жёсткую ссылку."""
    src = root / "input"
    (src / "bin").mkdir(parents=True)
    target = src / "bin" / "тест"
    target.write_bytes(b"data")
    os.link(target, src / "hard")
    (src / "folder").symlink_to("bin", target_is_directory=True)
    (src / "aaa").symlink_to("folder", target_is_directory=True)
    (src / "alias").symlink_to(Path("folder") / "тест")
    (src / "bin" / "chain").symlink_to("../alias")
    for suffix in ("zip", "7z", "zyl"):
        archive = Path.cwd() / (sys.platform + "." + suffix)
        print(archive, run(engine, "pack", src, archive))


def external(engine, root):
    """Проверяет пропуск внешних, циклических и оборванных ссылок ZIP и 7z."""
    src = root / "source"
    src.mkdir()
    outside = root / "outside"
    outside.write_bytes(b"private")
    (src / "safe").write_bytes(b"ok")
    for name, target in (("absolute", outside), ("relative", "../outside"),
                         ("chain", "relative"), ("loop", "loop"), ("broken", "missing")):
        (src / name).symlink_to(target)
    for suffix in ("zip", "7z"):
        archive = root / ("filtered." + suffix)
        warning = run(engine, "pack", src, archive)
        assert b"skipped external or unresolved symbolic links: 5" in warning, warning
        dest = root / suffix
        run(engine, "extract", archive, dest)
        assert list(dest.iterdir()) == [dest / "safe"]
        assert (dest / "safe").read_bytes() == b"ok"
        assert outside.read_bytes() == b"private"
        print(suffix, "external OK")


def verify(engine, root):
    """Распаковывает каждый образ отдельно и проверяет тип и содержимое ссылок."""
    external(engine, root)
    unsafe = root / "outside.zip"
    entry = zipfile.ZipInfo("external")
    entry.create_system = 3
    entry.external_attr = (stat.S_IFLNK | 0o777) << 16
    with zipfile.ZipFile(unsafe, "w") as out:
        out.writestr(entry, "../outside")
    destination = root / "blocked"
    result = subprocess.run([engine, "extract", unsafe, destination], capture_output=True, timeout=30)
    assert result.returncode != 0 and not (destination / "external").is_symlink()
    assert (root / "outside").read_bytes() == b"private"
    print("external ZIP rejected")
    errors = []
    for origin in ("linux", "win32", "darwin"):
        for suffix in ("zip", "7z", "zyl"):
            archive = Path.cwd() / (origin + "." + suffix)
            dest = root / archive.name
            try:
                run(engine, "extract", archive, dest)
                assert (dest / "aaa").is_dir()
                if os.name == "nt":
                    assert (dest / "aaa").lstat().st_file_attributes & stat.FILE_ATTRIBUTE_DIRECTORY
                for name in ("aaa", "folder", "alias", "bin/chain"):
                    assert (dest / name).is_symlink(), name
                for name in ("alias", "bin/chain", "folder/тест", "hard"):
                    assert (dest / name).read_bytes() == b"data", name
                if suffix == "zyl":
                    assert (dest / "hard").samefile(dest / "bin/тест")
                print(archive.name, "OK")
            except (AssertionError, RuntimeError, OSError) as error:
                errors.append((archive.name, str(error)))
    if errors:
        raise RuntimeError(errors)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as workspace:
        {"create": create, "verify": verify}[sys.argv[2]](sys.argv[1], Path(workspace))
