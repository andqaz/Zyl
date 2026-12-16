"""Черновик архива GTK. Собирает локальные файлы из разных папок до выбора параметров упаковки."""

from pathlib import Path

from catalog import Entry
from common import (
    Adw,
    Gdk,
    Gtk,
    box,
    button,
    choose,
    item_count,
    label,
    message,
    scroll,
    tr,
)
from dialogs import create_dialog


class Draft(Adw.Window):
    """Хранит состав нового архива отдельно от каталога открытого документа."""

    def __init__(self, owner, paths):
        super().__init__(
            transient_for=owner,
            modal=True,
            title=tr("NewArchive"),
            default_width=580,
            default_height=430,
        )
        self.owner = owner
        self.paths = {}
        frame = Adw.ToolbarView()
        self.set_content(frame)
        header = Adw.HeaderBar(
            show_start_title_buttons=False, show_end_title_buttons=False
        )
        frame.add_top_bar(header)
        self.heading = Adw.WindowTitle(title=tr("NewArchive"))
        header.set_title_widget(self.heading)
        cancel = Gtk.Button(label=tr("Cancel"))
        cancel.connect("clicked", lambda *_: self.close())
        header.pack_start(cancel)
        self.next = Gtk.Button(label=tr("ToolSave"))
        self.next.add_css_class("suggested-action")
        self.next.connect("clicked", self.advance)
        header.pack_end(self.next)
        self.set_default_widget(self.next)
        pane = box(True, 12, 18)
        frame.set_content(pane)
        actions = box()
        pane.append(actions)
        for title, icon, mode in (
            ("AddFiles", "list-add-symbolic", "open"),
            ("PickFolder", "folder-open-symbolic", "select_folder"),
        ):
            b = Gtk.Button()
            b.set_child(Adw.ButtonContent(icon_name=icon, label=tr(title)))
            b.connect(
                "clicked",
                lambda _, m=mode: choose(self, m, self.add, True, owner.directory),
            )
            actions.append(b)
        self.stack = Gtk.Stack(vexpand=True)
        pane.append(self.stack)
        self.empty = Adw.StatusPage(
            icon_name="folder-new-symbolic",
            title=tr("AddFiles"),
            description=tr("DraftHint"),
        )
        self.stack.add_child(self.empty)
        self.model = Gtk.StringList()
        factory = Gtk.SignalListItemFactory()
        factory.connect("setup", self.setup)
        factory.connect("bind", self.bind)
        view = Gtk.ListView(model=Gtk.NoSelection(model=self.model), factory=factory)
        view.set_show_separators(True)
        self.area = scroll(view)
        self.area.add_css_class("card")
        self.stack.add_child(self.area)
        drop = Gtk.DropTarget.new(Gdk.FileList, Gdk.DragAction.COPY)
        drop.connect("drop", self.drop)
        self.add_controller(drop)
        self.refresh()
        self.add(paths)

    def setup(self, _, item):
        """Переиспользует видимые строки, сохраняя полный путь в подсказке."""
        row = box(False, 12, 9)
        item.icon = Gtk.Image(pixel_size=24)
        row.append(item.icon)
        names = box(True, 2)
        names.set_hexpand(True)
        item.name, item.folder = label(""), label("", "caption")
        item.folder.add_css_class("dim-label")
        names.append(item.name)
        names.append(item.folder)
        row.append(names)
        row.append(
            button(
                "list-remove-symbolic",
                "ToolDelete",
                lambda: self.remove(item.get_position()),
            )
        )
        item.set_child(row)

    def bind(self, _, item):
        """Связывает строку списка с источником без чтения его содержимого."""
        name = item.get_item().get_string()
        path = self.paths[name]
        item.name.set_text(name)
        item.folder.set_text(str(path.parent))
        item.get_child().set_tooltip_text(str(path))
        Entry(name, str(path), path.is_dir()).paint(item.icon)

    def drop(self, _, files, x, y):
        paths = [f.get_path() for f in files.get_files()]
        if not paths or not all(paths):
            return False
        return self.add([Path(p) for p in paths])

    def add(self, paths):
        """Отклоняет целиком конфликтующую группу, не теряя предыдущий выбор."""
        added = {}
        for path in paths:
            if not path.name:
                message(self, "Error", tr("Invalid"))
                return False
            existing = self.paths.get(path.name) or added.get(path.name)
            if existing and existing != path:
                message(self, "Exists", path.name)
                return False
            if not existing:
                added[path.name] = path
        self.paths.update(added)
        self.model.splice(self.model.get_n_items(), 0, list(added))
        self.refresh()
        return True

    def remove(self, index):
        """Убирает строку только из черновика, исходный файл остаётся на диске."""
        if index < self.model.get_n_items():
            del self.paths[self.model.get_string(index)]
            self.model.remove(index)
            self.refresh()

    def refresh(self):
        self.stack.set_visible_child(self.area if self.paths else self.empty)
        self.next.set_sensitive(bool(self.paths))
        self.heading.set_subtitle(item_count(len(self.paths)))

    def advance(self, *_):
        """Передаёт состав существующему диалогу параметров упаковки."""
        if self.paths:
            create_dialog(self.owner, list(self.paths.values()))
            self.close()
