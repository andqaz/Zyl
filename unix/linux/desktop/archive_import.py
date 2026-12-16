"""Планирование импорта в ZIP и 7z из GTK, Nautilus и буфера обмена.

Проверяет исходники вне потока GTK, учитывает неявные папки и ещё не записанные
изменения. Передаёт окну одну группу правок только после всех ответов.
"""

import stat
from pathlib import Path, PurePosixPath

from common import Gtk, ask, message, tr
from jobs import background


def member_names(rows, pending):
    """Возвращает занятые пути и типы записей, включая родителей без записи в ZIP."""
    names = {}
    for row in rows:
        name = row["Name"].rstrip("/")
        names[name] = row["Directory"]
        parent = name.rpartition("/")[0]
        while parent and parent not in names:
            names[parent] = True
            parent = parent.rpartition("/")[0]
    for group in pending:
        for edit in group:
            names[edit["name"]] = None
            if edit["op"] in ("copy", "rename"):
                names[edit["target"]] = None
    return names


def vacant_name(name, taken):
    """Подбирает свободное имя с номером перед расширением по правилу WinUI."""
    path = PurePosixPath(name)
    index = 2
    while name in taken:
        name = str(path.with_name(f"{path.stem} ({index}){path.suffix}"))
        index += 1
    return name


class ArchiveImport:
    """Собирает одну группу правок, не удерживая очередь операций во время диалога."""

    def __init__(self, owner):
        self.owner = owner
        self.generation = owner.generation
        self.pending = owner.pending.copy()
        self.edits = []
        self.policy = None

    def start(self, paths: list[Path]) -> None:
        """Проверяет источники в фоне и возвращается к исходному окну через GLib."""
        archive, rows = self.owner.archive, self.owner.rows
        if not archive or not paths or self.owner.loading or self.owner.saving:
            return

        def prepare():
            source = archive.resolve(strict=True)
            files = []
            for path in paths:
                resolved = path.resolve(strict=True)
                if resolved.samefile(source) or resolved in source.parents:
                    raise ValueError(tr("ArchiveDestinationConflict"))
                files.append((path, stat.S_ISDIR(resolved.stat().st_mode)))
            return files, member_names(rows, self.pending)

        background(prepare, self._ready)

    def _ready(self, result, error):
        if self.generation != self.owner.generation:
            return
        if error:
            message(self.owner, "Error", str(error))
            return
        files, self.taken = result
        self.remaining = iter(files)
        self._advance()

    def _advance(self):
        if self.generation != self.owner.generation:
            return
        if self.owner.pending != self.pending or self.owner.saving:
            message(self.owner, "Error", tr("UpdateLocked"))
            return
        for path, folder in self.remaining:
            name = self.owner.prefix + path.name
            if name not in self.taken:
                self._append("add", name, path)
                continue
            # Нельзя заменить папку файлом или перезаписать другую правку очереди.
            replace = self.taken[name] == folder
            if self.policy is None or (
                self.policy == "ConflictReplace" and not replace
            ):
                self._ask(path, folder, name, replace)
                return
            self._resolve(self.policy, path, folder, name)
        if self.edits:
            self.owner.stage(self.edits)

    def _ask(self, path, folder, name, replace):
        choices = ["Cancel", "ConflictSkip", "ConflictBoth"]
        if replace:
            choices.append("ConflictReplace")
        apply = Gtk.CheckButton(label=tr("ConflictAll"))

        def answer(key):
            if key == "Cancel":
                return
            self.policy = key if apply.get_active() else None
            self._resolve(key, path, folder, name)
            self._advance()

        ask(
            self.owner,
            "ConflictCaption",
            name,
            choices,
            answer,
            apply,
            "ConflictReplace" if replace else None,
        )

    def _resolve(self, key, path, folder, name):
        if key == "ConflictBoth":
            self._append("add", vacant_name(name, self.taken), path)
        elif key == "ConflictReplace":
            self._append("merge" if folder else "replace", name, path)

    def _append(self, op, name, path):
        self.edits.append({"op": op, "name": name, "target": str(path)})
        self.taken[name] = None
