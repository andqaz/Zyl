"""Передача файлов Nautilus. Извлекает выбранные записи только при запросе URI получателем."""

import ctypes
import shutil
import tempfile
import threading
import time
from pathlib import Path

from common import ROOT, Gdk, Gio, GLib, Gtk, message, tr
from gi.repository import GObject
from jobs import Job, background


def export_folder():
    """Оставляет файлы на время чтения получателем, очищает прошлые экспорты через сутки."""
    cache = Path(GLib.get_user_cache_dir()) / "zyl/drag"
    cache.mkdir(mode=0o700, parents=True, exist_ok=True)
    for path in cache.glob("drag-*"):
        if path.is_symlink() or not path.is_dir() or path.is_mount():
            continue
        if time.time() - path.stat().st_mtime > 86400:
            shutil.rmtree(path)
    return Path(tempfile.mkdtemp(prefix="drag-", dir=cache)) / "files"


_bridge = ctypes.CDLL(str(ROOT / "file-provider.so"))
_bridge.zyl_file_provider_get_type.restype = ctypes.c_size_t
_bridge.zyl_file_provider_get_type()


def file_provider(owner, entries, *, drag=False):
    """Создаёт источник GDK с отложенной выдачей записей текущего архива."""
    provider = GObject.new(GObject.type_from_name("ZylFileProvider"))
    provider.connect("write-files", Export(owner, entries, drag).write)
    return provider


class Export:
    """Отложенная выдача списка локальных URI по протоколу GDK."""

    def __init__(self, owner, entries, drag):
        super().__init__()
        self.owner = owner
        self.entries = entries
        self.archive = owner.archive
        self.stamp = owner.stamp
        self.secret = owner.secret
        self.drag = drag
        self._prepared = None
        self._guard = threading.Lock()

    def _extract(self, job):
        # Nautilus читает URI при наведении и повторно при отпускании. Только
        # запросы одного жеста могут делить копию. Вставки из буфера независимы.
        with self._guard:
            if job.cancelled:
                raise InterruptedError()
            if self._prepared is not None:
                return self._prepared
            stat = self.archive.stat()
            if self.stamp != (stat.st_dev, stat.st_ino, stat.st_size, stat.st_mtime_ns):
                raise ValueError(tr("UpdateLocked"))
            target = export_folder()
            job.args = (self.archive, target, job.args[2])
            job.run()
            paths = [target / Path(e.path).name for e in self.entries]
            if self.drag and not job.cancelled:
                self._prepared = paths
            return paths

    def write(self, provider, stream, task):
        """Записывает URI в поток получателя и завершает нативный GTask."""
        cancellable = task.get_cancellable()
        job = Job(
            "export",
            self.archive,
            "",
            [{"name": e.path, "op": "extract"} for e in self.entries],
            secret=self.secret,
        )
        token = cancellable.connect(job.cancel) if cancellable else None

        def export():
            if self.archive:
                paths = self._extract(job)
            else:
                paths = [Path(e.path) for e in self.entries]
            data = "".join(p.as_uri() + "\r\n" for p in paths)
            stream.write_all(data.encode(), cancellable)

        def done(_, error):
            if token:
                cancellable.disconnect(token)
            if error and not job.cancelled and self.owner.app.workspace is self.owner:
                message(self.owner, "Error", str(error))
            task.return_boolean(error is None)
            self.owner.app.release()

        self.owner.app.hold()
        background(export, done)


def copy_files(owner, entries, cut):
    """Хранит в Zyl имена записей. Содержимое извлекается по запросу внешнего получателя."""
    if owner.archive:
        provider = file_provider(owner, entries)
    else:
        files = Gdk.FileList.new_from_array(
            [Gio.File.new_for_path(e.path) for e in entries]
        )
        provider = Gdk.ContentProvider.new_for_value(files)
    if owner.get_clipboard().set_content(provider):
        owner.clip = (
            (provider, owner.archive, cut, [e.path for e in entries])
            if owner.archive
            else None
        )


def paste_local(owner):
    """Импортирует локальные URI только в папку, где началась вставка."""
    destination = owner.archive, owner.prefix, owner.generation

    def received(clipboard, result):
        if destination != (owner.archive, owner.prefix, owner.generation):
            return
        try:
            files = clipboard.read_value_finish(result).get_files()
        except GLib.Error as error:
            message(owner, "Error", error.message)
            return
        paths = [f.get_path() for f in files]
        if not paths or not all(paths) or str(owner.archive) in paths:
            message(owner, "Error", tr("Invalid"))
            return
        owner.add_paths([Path(p) for p in paths])

    owner.get_clipboard().read_value_async(
        Gdk.FileList, GLib.PRIORITY_DEFAULT, None, received
    )


def bind_drag(table, item, cell):
    """Начинает перенос с конкретной ячейки до обработки выделения списком GTK."""
    source = Gtk.DragSource(actions=Gdk.DragAction.COPY)
    source.set_propagation_phase(Gtk.PropagationPhase.CAPTURE)

    def prepare(_, x, y):
        position = item.get_position()
        if position >= len(table.entries):
            return None
        target = cell.pick(x, y, Gtk.PickFlags.DEFAULT)
        slot = target.get_ancestor(Gtk.Stack) if target else None
        if slot and isinstance(slot.get_visible_child(), Gtk.CheckButton):
            return None
        if not item.get_selected():
            table.selection.select_item(position, True)
        return file_provider(table.owner, table.selected(), drag=True)

    source.connect("prepare", prepare)
    cell.add_controller(source)
