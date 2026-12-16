"""Модель каталогов и архива. Создаёт объекты GObject только для видимых строк GTK."""

import datetime
import os
from dataclasses import dataclass
from pathlib import Path

from common import Gio, GLib, archive_asset, archive_extension, tr
from gi.repository import GObject


@dataclass(slots=True)
class Entry:
    """Имя для показа отделено от пути, который используется архивным ядром."""

    name: str
    path: str
    folder: bool
    size: int = 0
    day: int = 0

    @property
    def kind(self):
        return (
            tr("Folder")
            if self.folder
            else (archive_extension(self.name) or Path(self.name).suffix[1:]).upper()
            or tr("File")
        )

    @property
    def size_text(self):
        return "" if self.folder else GLib.format_size(self.size)

    def paint(self, image):
        """Предпочитает ресурсы Zyl для архивов и системные значки для остальных типов."""
        icon = None if self.folder else archive_asset(self.name)
        if icon and icon.is_file():
            image.set_from_file(str(icon))
            return
        if self.folder:
            image.set_from_icon_name("folder")
        else:
            mime = Gio.content_type_guess(self.name, None)[0]
            image.set_from_gicon(Gio.content_type_get_icon(mime))


def disk_entries(folder):
    """Читает содержимое, пропуская исчезнувшие во время обхода элементы."""
    result = []
    with os.scandir(folder) as it:
        for f in it:
            if f.name.startswith("."):
                continue
            try:
                st = f.stat()
                result.append(
                    Entry(
                        f.name,
                        f.path,
                        f.is_dir(),
                        st.st_size,
                        int(
                            datetime.date.fromtimestamp(st.st_mtime).strftime("%Y%m%d")
                        ),
                    )
                )
            except (OSError, OverflowError, ValueError):
                continue
    return result


def archive_entries(rows, prefix="", query=None, cancelled=None):
    """Объединяет неявные каталоги, поддерживает поиск по всему поддереву."""
    result = {}
    for index, row in enumerate(rows):
        if index % 512 == 0 and cancelled and cancelled.is_set():
            return []
        path = row["Name"].rstrip("/")
        if not path.startswith(prefix) or path == prefix:
            continue
        name = path[len(prefix) :]
        if query:
            if not query.matches(
                name, row["Size"], row.get("ModifiedDay", 0), row["Directory"]
            ):
                continue
        else:
            name = name.partition("/")[0]
        key = prefix + name
        if key not in result:
            result[key] = Entry(
                name,
                key,
                path != key or row["Directory"],
                row["Size"],
                row.get("ModifiedDay", 0),
            )
    return list(result.values())


def sorted_entries(rows, archive, prefix, query, sort, reverse, cancelled):
    """Строит снимок таблицы, не обращаясь к виджетам из рабочего потока."""
    if archive:
        entries = archive_entries(rows, prefix, query, cancelled)
    elif not query:
        entries = list(rows)
    else:
        entries = []
        for i, e in enumerate(rows):
            if i % 512 == 0 and cancelled.is_set():
                return []
            if query.matches(e.name, e.size, e.day, e.folder):
                entries.append(e)
    if cancelled.is_set():
        return []
    attr = {"Name": "name", "Size": "size", "Modified": "day", "EntryType": "kind"}[
        sort
    ]
    entries.sort(
        key=lambda e: (
            getattr(e, attr).casefold()
            if attr in ("name", "kind")
            else getattr(e, attr)
        ),
        reverse=reverse,
    )
    entries.sort(key=lambda e: not e.folder)
    return entries


class Record(GObject.Object):
    """Ссылка GTK на запись текущего каталога."""

    def __init__(self, entry):
        super().__init__()
        self.entry = entry


class Catalog(GObject.Object, Gio.ListModel):
    """Виртуальный список без выделения виджета на каждый файл."""

    def __init__(self, entries):
        super().__init__()
        self.entries = entries
        self.cache = {}

    def do_get_item_type(self):
        return Record

    def do_get_n_items(self):
        return len(self.entries)

    def do_get_item(self, index):
        if index >= len(self.entries):
            return None
        if index not in self.cache:
            self.cache[index] = Record(self.entries[index])
        return self.cache[index]
