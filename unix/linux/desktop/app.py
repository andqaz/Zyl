#!/usr/bin/python3 -IB
"""Запуск GTK 4 и маршрутизация команд Nautilus в один процесс пользовательского сеанса."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import subprocess
import tempfile
import time

from center import Center
from common import CORE, Adw, Gio, GLib, Gtk, extraction_targets, options, theme, tr
from workspace import Workspace


class Application(Adw.Application):
    """Один центр операций для окна, файлового менеджера и повторных запусков."""

    def __init__(self):
        super().__init__(
            application_id="io.github.andqaz.Zyl",
            flags=Gio.ApplicationFlags.HANDLES_COMMAND_LINE,
        )
        self.workspace = None
        self.center = Center(self)
        self.storage = tempfile.TemporaryDirectory(prefix="zyl-session-")
        self.temp = Path(self.storage.name)
        self.parents = {}

    def archive_chain(self, archive):
        """Возвращает путь от внешнего архива до текущей вложенной копии."""
        chain = [archive]
        while chain[-1] in self.parents:
            chain.append(self.parents[chain[-1]][0])
        return chain[::-1]

    def do_startup(self):
        Adw.Application.do_startup(self)
        Gtk.Window.set_default_icon_name("zyl")
        theme()
        self.schedule_update()

    def schedule_update(self, manual=False, row=None):
        """Сохраняет предпочтение обновлений для фонового агента Go."""
        cache = Path(GLib.get_user_cache_dir()) / "zyl-updates"
        cache.mkdir(parents=True, mode=0o700, exist_ok=True)
        disabled = cache / "disabled"
        if options.get("ZYL_AUTO_UPDATE", "Enabled") == "Enabled":
            disabled.unlink(missing_ok=True)
        else:
            disabled.touch(mode=0o600)
        last = cache / "last-check"
        if not manual and (
            disabled.exists()
            or (last.exists() and time.time() - last.stat().st_mtime < 86400)
        ):
            return
        cmd = [CORE, "desktop-job", "background-update", cache, "-"]
        if manual:
            cmd.append("manual")
        proc = subprocess.Popen(cmd)

        def check():
            status = cache / "status"
            if row:
                row.set_subtitle(
                    tr(
                        "UpdateState_"
                        + (
                            status.read_text().strip()
                            if status.exists()
                            else "checking"
                        )
                    )
                )
            return proc.poll() is None

        GLib.timeout_add(900, check)

    def start_folder(self):
        path = Path(
            options.get("Startup")
            or GLib.get_user_special_dir(GLib.UserDirectory.DIRECTORY_DOCUMENTS)
            or Path.home()
        )
        return path if path.is_dir() else Path.home()

    def free_name(self, path):
        reserved = {
            j.args[1]
            for j in self.center.active()
            if len(j.args) > 1 and isinstance(j.args[1], Path)
        }
        result = path
        i = 2
        while result.exists() or result in reserved:
            result = path.with_name(f"{path.stem} ({i}){path.suffix}")
            i += 1
        return result

    def pack(self, paths, target, password="", settings=None):
        single = len(paths) == 1
        source = (
            paths[0]
            if single
            else [{"op": "add", "name": p.name, "target": str(p)} for p in paths]
        )

        def reload(_):
            if (
                self.workspace
                and not self.workspace.archive
                and self.workspace.directory == target.parent
            ):
                self.workspace.reload()

        self.center.start(
            "Compression",
            "pack" if single else "pack-list",
            source,
            target,
            secret=password,
            settings=settings,
            done=reload,
        )

    def do_command_line(self, command):
        args = command.get_arguments()[1:]
        action = (
            args.pop(0)
            if args and args[0] in ("--view", "--extract", "--pack", "--open")
            else "--view"
        )
        paths = [Path(command.get_cwd() or ".") / p for p in args]
        if action == "--open":
            action = (
                "--view" if options.get("OpenInstead") == "Enabled" else "--extract"
            )
        if paths and action == "--pack":
            first = paths[0]
            name = first.name if len(paths) == 1 else first.parent.name
            self.pack(
                paths,
                self.free_name(
                    first.parent / (name + "." + options.get("ZYL_FORMAT", "zip"))
                ),
            )
        elif paths and action == "--extract":
            for path, name in extraction_targets(paths):
                self.center.start("Extracting", "extract", path, path.parent / name)
        else:
            if not self.workspace:
                self.workspace = Workspace(self)
            self.workspace.present()
            if paths or not self.workspace.history:
                self.workspace.navigate(paths[0] if paths else self.start_folder())
        return 0


if __name__ == "__main__":
    sys.exit(Application().run(sys.argv))
