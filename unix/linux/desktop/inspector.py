"""Инспектор файлов и ограниченный предпросмотр из архива без запуска приложений."""

import tempfile
from pathlib import Path

from catalog import Entry
from common import Gio, GLib, Gtk, box, clear, label, scroll, tr
from jobs import Job, background


class Inspector:
    """Подробности, текст с выбором кодировки и изображения."""

    def __init__(self, owner):
        self.owner = owner
        self.token = 0
        self.job = None
        self.area = box(True, 14, 14)
        self.area.add_css_class("background")
        self.tabs = box(gap=0)
        self.tabs.add_css_class("linked")
        self.info = Gtk.ToggleButton(label=tr("Details"), hexpand=True, active=True)
        self.peek = Gtk.ToggleButton(label=tr("Preview"), hexpand=True, group=self.info)
        self.tabs.append(self.info)
        self.tabs.append(self.peek)
        self.area.append(self.tabs)
        self.content = box(True, 12)
        self.area.append(self.content)
        self.peek.connect("toggled", lambda *_: self.show(owner.table.selected()))

    def reset(self):
        self.token += 1
        if self.job:
            self.job.cancel()
            self.job = None
        clear(self.content)

    def preview(self, entry):
        self.owner.inspector.area.set_visible(True)
        if self.peek.get_active():
            self.show([entry])
        else:
            self.peek.set_active(True)

    def show(self, selected):
        self.reset()
        owner = self.owner
        source = owner.archive or owner.directory
        entry = selected[0] if len(selected) == 1 else None
        available = bool(entry and not entry.folder)
        self.peek.set_sensitive(available)
        if self.peek.get_active() and available:
            self.load(entry)
            return
        if len(selected) > 1:
            self.content.append(
                Gtk.Image(
                    icon_name="edit-select-all-symbolic", pixel_size=72, margin_top=30
                )
            )
            self.content.append(
                label(f"{tr('SelectionCount')}: {len(selected)}", "title-3")
            )
            self.content.append(label(GLib.format_size(sum(e.size for e in selected))))
            return
        if not entry:
            entry = Entry(
                source.name or "/",
                str(source),
                not owner.archive,
                owner.stamp[2] if owner.archive else 0,
            )
        icon = Gtk.Image(pixel_size=104, margin_top=30, margin_bottom=10)
        entry.paint(icon)
        self.content.append(icon)
        title = label(entry.name, "title-3", tooltip_text=entry.name)
        title.set_xalign(0.5)
        self.content.append(title)
        for key, text in [
            ("EntryType", entry.kind),
            ("Size", entry.size_text),
            ("Items", str(len(owner.rows)) if not selected else ""),
            ("Folder", self.folder_label(owner.directory)),
        ]:
            if not text:
                continue
            line = box(True, 3)
            line.append(label(tr(key).replace("{0}", "").strip(": "), "caption"))
            line.append(label(text, "dim-label", selectable=True, tooltip_text=text))
            self.content.append(line)
        b = Gtk.Button(label=tr("HintReveal"))
        target = (
            owner.app.archive_chain(owner.archive)[0]
            if owner.archive
            else Path(entry.path)
        )
        b.connect("clicked", lambda *_: self.reveal(target))
        self.content.append(b)

    @staticmethod
    def folder_label(path):
        """Сокращает домашнюю папку без изменения адреса на диске."""
        if path.is_relative_to(Path.home()):
            return str(Path("~") / path.relative_to(Path.home()))
        return str(path)

    def reveal(self, path):
        """Просит файловый менеджер выделить файл, при отсутствии поддержки открывает каталог."""
        launcher = Gtk.FileLauncher.new(Gio.File.new_for_path(str(path)))

        def finished(source, result):
            try:
                source.open_containing_folder_finish(result)
            except GLib.Error as error:
                if error.matches(Gtk.dialog_error_quark(), Gtk.DialogError.DISMISSED):
                    return
                from common import message

                try:
                    Gio.AppInfo.launch_default_for_uri(path.parent.as_uri(), None)
                except GLib.Error as fallback:
                    message(self.owner, "Error", fallback.message)

        launcher.open_containing_folder(self.owner, None, finished)

    def load(self, e):
        self.content.append(label(e.name, "heading"))
        if e.size > 16 * 1024 * 1024:
            self.content.append(label(tr("PreviewLimit")))
            return
        token = self.token
        owner = self.owner
        job = None
        if owner.archive:
            job = self.job = Job(
                "nested", owner.archive, "", e.path, secret=owner.secret
            )

        def read():
            with tempfile.TemporaryDirectory(prefix="zyl-preview-") as folder:
                path = Path(e.path)
                if job:
                    path = Path(folder) / "data"
                    job.args = (job.args[0], path, e.path)
                    job.run()
                if not path.is_file():
                    raise ValueError(tr("PreviewUnavailable"))
                with path.open("rb") as f:
                    return f.read(16 * 1024 * 1024 + 1)

        def ready(data, error):
            if token != self.token:
                return
            self.job = None
            if error:
                self.content.append(
                    label(tr("PreviewUnavailable"), tooltip_text=str(error))
                )
                return
            if e.kind in ("PNG", "JPEG", "JPG", "GIF", "BMP", "WEBP", "TIFF"):
                from gi.repository import GdkPixbuf

                try:
                    pix = GdkPixbuf.Pixbuf.new_from_stream_at_scale(
                        Gio.MemoryInputStream.new_from_bytes(GLib.Bytes.new(data)),
                        1200,
                        1200,
                        True,
                        None,
                    )
                    self.content.append(Gtk.Picture.new_for_pixbuf(pix))
                    return
                except GLib.Error:
                    self.content.append(label(tr("PreviewUnavailable")))
                    return
            if len(data) > 2097152 or (
                b"\0" in data and not data.startswith((b"\xff\xfe", b"\xfe\xff"))
            ):
                self.content.append(label(tr("PreviewUnavailable")))
                return
            view = Gtk.TextView(
                editable=False,
                monospace=True,
                wrap_mode=Gtk.WrapMode.WORD_CHAR,
                top_margin=10,
                left_margin=8,
                right_margin=8,
            )
            codecs = [
                "utf-8-sig",
                "utf-16",
                "cp1251",
                "cp866",
                "cp1252",
                "koi8-r",
                "shift_jis",
                "gb18030",
            ]
            detected = (
                "utf-16" if data.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
            )
            try:
                data.decode(detected)
            except UnicodeError:
                detected = (
                    "cp1251"
                    if GLib.get_language_names()[0][:2] in ("ru", "kk")
                    else "cp1252"
                )
            pick = Gtk.DropDown.new_from_strings(
                [tr("AutoEncoding") + " · " + detected.upper().replace("-SIG", "")]
                + codecs
            )

            def decode(*_):
                idx = pick.get_selected()
                codec = codecs[idx - 1] if idx else detected
                view.get_buffer().set_text(
                    data.decode(codec, errors="replace").replace("\0", "�")
                )

            pick.connect("notify::selected", decode)
            decode()
            self.content.append(pick)
            self.content.append(scroll(view))

        background(read, ready)
