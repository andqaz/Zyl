"""Exercises the installed Nautilus menu provider, its switch and real file-manager commands."""

import os
import sys
import tempfile
import time
import zipfile
from pathlib import Path

import gi

try:
    gi.require_version("Nautilus", "4.1")
except ValueError:
    gi.require_version("Nautilus", "4.0")
from gi.repository import Gio

sys.path.insert(0, os.environ.get("ZYL_TEST_EXTENSIONS", "/usr/share/nautilus-python/extensions"))
from zyl_nautilus import ZylActions


class Selection:
    """A local FileInfo selection backed by a real GFile."""

    def __init__(self, path):
        self.path = path

    def get_location(self):
        return Gio.File.new_for_path(str(self.path))

    def is_directory(self):
        return self.path.is_dir()


def wait_for(check):
    for _ in range(150):
        if check():
            return
        time.sleep(0.1)
    raise AssertionError("file-manager operation did not finish")


with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    os.environ["XDG_CONFIG_HOME"] = str(root / "config")
    settings = root / "config/zyl/desktop.ini"
    settings.parent.mkdir(parents=True)
    settings.write_text("[Desktop]\nZYL_MENU=Disabled\n")
    src = root / "document.txt"
    src.write_text("Zyl")
    provider = ZylActions()
    assert not provider.get_file_items([Selection(src)])
    settings.write_text("[Desktop]\nZYL_MENU=Enabled\n")
    for ext in ("zip", "7z"):
        parts = [Selection(root / f"Report.{ext}.{i:03d}") for i in (1, 2, 3)]
        assert len(provider.get_file_items(parts[1:2])) == 3
        assert len(provider.get_file_items(parts)) == 2
        assert len(provider.get_file_items([Selection(root / f"Report.{ext}.000")])) == 1
    actions = provider.get_file_items([Selection(src)])
    assert len(actions) == 1
    actions[0].emit("activate")
    archive = root / "document.txt.zip"
    wait_for(archive.is_file)
    with zipfile.ZipFile(archive) as z:
        assert z.read("document.txt") == b"Zyl"
    folder = root / "Вложенная папка"
    folder.mkdir()
    (folder / "ещё.txt").write_bytes(b"two")
    provider.get_file_items([Selection(src), Selection(folder)])[0].emit("activate")
    combined = root / (root.name + ".zip")
    wait_for(combined.is_file)
    with zipfile.ZipFile(combined) as z:
        assert z.read("document.txt") == b"Zyl"
        assert z.read("Вложенная папка/ещё.txt") == b"two"
        assert archive.name not in z.namelist()
    archive = archive.rename(root / "packed.zip")
    src.unlink()
    actions = provider.get_file_items([Selection(archive)])
    settings.write_text("[Desktop]\nZYL_MENU_PACK=Disabled\nZYL_MENU_VIEW=Disabled\n")
    assert len(provider.get_file_items([Selection(archive)])) == 1
    assert not provider.get_file_items([Selection(root)])
    assert len(actions) == 3
    actions[1].emit("activate")
    out = root / "document.txt"
    wait_for(out.is_file)
    assert out.read_bytes() == b"Zyl" and not (root / "packed").exists()
