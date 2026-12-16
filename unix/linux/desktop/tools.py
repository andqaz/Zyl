"""Диалоги сравнения, конвертации, вложенных архивов и контрольных сумм."""

import json
import tempfile
from pathlib import Path

from common import (
    ROOT,
    Gio,
    Gtk,
    archive_extension,
    ask,
    box,
    button,
    choose,
    item_count,
    language,
    message,
    tr,
)
from jobs import background
from review import Review


def write_report(path, report):
    """Публикует полный JSON одним переносом без перезаписи существующего файла."""
    with tempfile.TemporaryDirectory(dir=path.parent, prefix=".zyl-report-") as folder:
        stage = Path(folder) / "report.json"
        stage.write_text(
            json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8"
        )
        Gio.File.new_for_path(str(stage)).move(
            Gio.File.new_for_path(str(path)), Gio.FileCopyFlags.NO_FALLBACK_FOR_MOVE
        )


class Tools:
    """Передаёт команды общему ядру с отдельными выходными путями."""

    def help(self):
        path = ROOT / "Help" / (language + ".html")
        if not path.is_file():
            path = ROOT / "Help/en.html"
        Gio.AppInfo.launch_default_for_uri(path.as_uri(), None)

    def external(self):
        """Открывает отдельную копию и предлагает вернуть сохранённые изменения в архив."""
        e = self.table.selected()[0]
        if not self.archive:
            Gio.AppInfo.launch_default_for_uri(Path(e.path).as_uri(), None)
            return
        archive = self.archive
        path = Path(tempfile.mkdtemp(dir=self.app.temp)) / Path(e.name).name

        def open_copy(_):
            if self.app.workspace != self:
                return
            before = path.stat().st_mtime_ns
            Gio.AppInfo.launch_default_for_uri(path.as_uri(), None)
            if not self.editable():
                return

            def check():
                if self.app.workspace != self or self.archive != archive:
                    return False
                if (
                    path.is_file()
                    and not path.is_symlink()
                    and path.stat().st_mtime_ns != before
                ):
                    ask(
                        self,
                        "ReplaceEntry",
                        e.name,
                        ["Cancel", "ToolSave"],
                        lambda key: (
                            self.stage(
                                [{"op": "replace", "name": e.path, "target": str(path)}]
                            )
                            if key == "ToolSave" and self.archive == archive
                            else None
                        ),
                    )
                    return False
                return True

            from common import GLib

            GLib.timeout_add_seconds(2, check)

        self.app.center.start(
            "ExternalOpen",
            "save-entry",
            archive,
            path,
            e.path,
            secret=self.secret,
            done=open_copy,
        )

    def nested(self, entry):
        depth = len(self.app.archive_chain(self.archive))
        if depth > 3 or entry.size > 256 * 1024**2:
            message(self, "Error", tr("NestedDepth"))
            return
        dest = Path(tempfile.mkdtemp(dir=self.app.temp)) / Path(entry.name).name
        parent, prefix, token = self.archive, self.prefix, self.generation

        def opened(_):
            if self.generation != token or self.app.workspace is not self:
                return
            self.app.parents[dest] = (parent, prefix, entry.path)
            self.navigate(dest)

        self.app.center.start(
            "Open",
            "nested",
            self.archive,
            dest,
            entry.path,
            secret=self.secret,
            done=opened,
        )

    def digest(self, path, algorithm):
        """Считает сумму в фоне и сравнивает её со вставленным шестнадцатеричным значением."""

        def show(text):
            if self.app.workspace != self:
                return
            value = text.strip()
            panel = box(True, 12)
            row = box()
            digest = Gtk.Label(
                label="\n".join(value[i : i + 32] for i in range(0, len(value), 32)),
                hexpand=True,
                xalign=0,
            )
            digest.add_css_class("monospace")
            row.append(digest)
            row.append(
                button(
                    "edit-copy-symbolic",
                    "Copy",
                    lambda: self.get_clipboard().set(value),
                )
            )
            panel.append(row)
            expected = Gtk.Entry(placeholder_text=tr("CompareHash"))
            panel.append(expected)
            result = Gtk.Label()
            panel.append(result)

            def compare(field):
                sample = "".join(field.get_text().split()).casefold()
                matches = sample == value.casefold()
                result.set_text(
                    tr("Match" if matches else "Mismatch") if sample else ""
                )
                result.set_css_classes(["success" if matches else "error"])

            expected.connect("changed", compare)
            ask(self, algorithm, path.name, ["Close"], lambda _: None, panel)

        self.app.center.start(
            "Digest", "hash", path, algorithm.lower().replace("-", ""), done=show
        )

    def repair_zip(self, path):
        """Восстанавливает читаемые записи ZIP в отдельный файл."""
        choose(
            self,
            "save",
            lambda paths: self.app.center.start("RepairZip", "repair", path, paths[0]),
            folder=path.parent,
            name=path.stem + "-repaired.zip",
        )

    def tools_menu(self):
        sources = [self.archive] if self.archive else self.sources()
        folder = (
            sources[0] if len(sources) == 1 and sources[0].is_dir() else self.directory
        )
        group = box(True)

        def task(key, fn):
            btn = Gtk.Button(label=tr(key))
            btn.connect("clicked", lambda *_: (group.get_root().close(), fn()))
            group.append(btn)

        if sources and all(p.is_file() for p in sources):
            if self.archive not in self.app.parents and all(
                archive_extension(p.name) for p in sources
            ):
                task("convert", lambda: self.convert(sources))
            if len(sources) == 1:
                path = sources[0]
                algorithms = ("SHA-256", "SHA-512", "MD5", "CRC32")
                picker = Gtk.DropDown.new_from_strings(algorithms)
                picker.set_tooltip_text(tr("Digest"))
                group.append(picker)
                task(
                    "Digest",
                    lambda: self.digest(path, algorithms[picker.get_selected()]),
                )
                task(
                    "compare",
                    lambda: choose(
                        self, "select_folder", lambda ps: self.compare(path, ps[0])
                    ),
                )
                if path.suffix.lower() == ".zip":
                    task("RepairZip", lambda: self.repair_zip(path))
        task(
            "manifest",
            lambda: choose(
                self,
                "save",
                lambda p: self.app.center.start("manifest", "manifest", folder, p[0]),
                folder=folder.parent,
                name=folder.name + "-SHA256.json",
            ),
        )
        task(
            "audit",
            lambda: choose(
                self,
                "open",
                lambda p: self.app.center.start(
                    "audit",
                    "audit",
                    folder,
                    p[0],
                    done=lambda data: self.report(data, None, None, None),
                ),
            ),
        )
        ask(self, "Tools", folder.name, ["Close"], lambda _: None, group)

    def convert(self, paths):
        def run(key):
            if key == "Cancel":
                return
            for path in paths:
                dest = self.app.free_name(path.with_suffix("." + key.lower()))
                self.app.center.start(
                    "convert", "convert", path, dest, secret=self.secret
                )

        ask(
            self,
            "convert",
            item_count(len(paths)),
            ["Cancel", "ZIP", "7z"],
            run,
        )

    def compare(self, path, folder):
        work = Path(tempfile.mkdtemp(dir=self.app.temp))
        self.app.center.start(
            "compare",
            "compare",
            path,
            folder,
            work,
            secret=self.secret,
            done=lambda data: self.report(data, path, folder, work),
        )

    def report(self, data, path, folder, work):
        """Показывает различия и сохраняет только явно отмеченные правки в новый ZIP."""
        report = json.loads(data)
        changes = [
            (action, name)
            for group, action in (
                ("Extra", "Add"),
                ("Changed", "Replace"),
                ("Missing", "Delete"),
            )
            for name in report.get(group) or []
        ]

        def export(owner):
            def finished(_, error):
                if error:
                    message(owner if owner.get_visible() else self, "Error", str(error))

            choose(
                owner,
                "save",
                lambda paths: background(
                    lambda: write_report(paths[0], report), finished
                ),
                folder=self.directory,
                name=(path or self.directory).name + ".compare.json",
            )

        if not changes:
            ask(
                self,
                "Done",
                tr("Match"),
                ["Close", "SaveReport"],
                lambda key: export(self) if key == "SaveReport" else None,
            )
            return
        edit = bool(work and (work / "plan").is_file())

        def save(bits):
            selection = {"Add": [], "Delete": [], "Replace": []}
            for i in range(bits.get_size()):
                a, n = changes[bits.get_nth(i)]
                selection[a].append(n)
            (work / "selection").write_text(json.dumps(selection))
            (work / "folder").write_text(str(folder))
            choose(
                self,
                "save",
                lambda p: self.app.center.start("sync", "sync", path, p[0], work),
                folder=self.directory,
                name=path.stem + "-updated.zip",
            )

        Review(
            self,
            "compare" if path else "audit",
            path.name if path else self.directory.name,
            [(a + "Group", n) for a, n in changes],
            save if edit else None,
            edit,
            export=export,
        ).present()
