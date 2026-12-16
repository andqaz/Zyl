"""Рабочая область Zyl. Маршрут папок и архивов, история и асинхронная смена каталога."""

import os
import threading
from pathlib import Path

from actions import Actions
from catalog import disk_entries, sorted_entries
from common import (
    Adw,
    Gio,
    GLib,
    Gtk,
    archive_extension,
    ask,
    box,
    button,
    item_count,
    label,
    message,
    options,
    save,
    tr,
)
from inspector import Inspector
from jobs import Job, background
from places import Places
from query import Query
from table import Table


class Workspace(Adw.ApplicationWindow, Actions):
    """Окно с нативной панелью инструментов, списком и инспектором."""

    def __init__(self, app):
        super().__init__(
            application=app, title="Zyl", default_width=1180, default_height=720
        )
        self.set_size_request(680, 440)
        self.app = app
        self.directory = Path.home()
        self.archive = None
        self.prefix = ""
        self.rows = []
        self.secret = ""
        self.pending = []
        self.saving = False
        self.clip = None
        self.history = []
        self.cursor = -1
        self.generation = 0
        self.monitor = None
        self.watch_delay = None
        self.loading = None
        self.sort = "Name"
        self.reverse = False
        self.inspector = Inspector(self)
        self.table = Table(self)
        self.places = Places(self)
        self.left = Gtk.Paned(
            wide_handle=False, shrink_start_child=False, resize_start_child=False
        )
        self.right = Gtk.Paned(
            wide_handle=False, shrink_end_child=False, resize_end_child=False
        )
        self.left.set_start_child(self.places.area)
        self.left.set_end_child(self.right)
        self.right.set_end_child(self.inspector.area)
        self.places.area.set_size_request(165, -1)
        self.inspector.area.set_size_request(236, -1)
        self.left.set_position(int(options.get("SidebarWidth", "216")))
        self.right.set_position(
            max(
                280,
                1180
                - self.left.get_position()
                - int(options.get("InspectorWidth", "278")),
            )
        )
        self.header = Adw.HeaderBar()
        self.header.pack_start(
            button(
                "sidebar-show-symbolic",
                "Sidebar",
                lambda: self.toggle(self.places.area),
            )
        )
        self.back = button("go-previous-symbolic", "Back", lambda: self.travel(-1))
        self.forward = button("go-next-symbolic", "Forward", lambda: self.travel(1))
        for w in (
            self.back,
            self.forward,
            button("go-up-symbolic", "Up", self.up),
            button("view-refresh-symbolic", "ReloadLocation", self.reload),
        ):
            self.header.pack_start(w)
        self.crumbs = box(gap=0)
        self.address = Gtk.Entry(width_chars=30)
        self.address.connect("activate", self.submit_path)
        self.search = Gtk.SearchEntry(
            placeholder_text=tr("SearchShort"), width_chars=24
        )
        self.filter_stop = threading.Event()
        self.search.set_tooltip_text(tr("SearchHint"))
        self.whole = Gtk.CheckButton(
            label=tr("SearchAll"),
            active=options.get("WholeArchive", "Enabled") == "Enabled",
        )
        self.whole.connect("toggled", self.scope_changed)
        self.search_panel = box()
        self.search_panel.append(self.search)
        self.search_panel.append(self.whole)
        self.rendered_query = ""
        self.search.connect("search-changed", self.search_changed)
        self.search.connect("stop-search", lambda *_: self.reset_title())
        self.titlebar = Gtk.Stack()
        for child in (self.crumbs, self.address, self.search_panel):
            self.titlebar.add_child(child)
        self.header.set_title_widget(self.titlebar)
        self.menu = Gtk.MenuButton(
            icon_name="open-menu-symbolic", tooltip_text=tr("MoreTools")
        )
        self.menu.set_popover(self.menu_for(self.main_actions()))
        self.header.pack_end(self.menu)
        self.header.pack_end(
            button(
                "sidebar-show-right-symbolic",
                "HintInspector",
                lambda: self.toggle(self.inspector.area),
            )
        )
        self.header.pack_end(app.center.trigger())
        self.header.pack_end(button("system-search-symbolic", "Search", self.find))
        self.tools = box(gap=4, margin=7)
        self.buttons = {}
        for key, icon, action in [
            ("Open", "document-open-symbolic", self.open_file),
            ("Create", "list-add-symbolic", self.create),
            ("Extract", "folder-download-symbolic", self.extract),
            ("TestArchive", "object-select-symbolic", self.verify),
            ("AddFiles", "folder-new-symbolic", self.add),
            ("RemoveEntries", "user-trash-symbolic", self.remove),
            ("UndoEdit", "edit-undo-symbolic", self.undo),
            ("Save", "document-save-symbolic", self.commit),
        ]:
            b = button(icon, key, action)
            if key in ("Open", "Create", "Extract"):
                line = box()
                line.append(Gtk.Image(icon_name=icon))
                line.append(
                    label(
                        tr(
                            {
                                "Open": "ToolOpen",
                                "Create": "ToolCreate",
                                "Extract": "ToolExtract",
                            }[key]
                        )
                    )
                )
                b.set_child(line)
            self.buttons[key] = b
            self.tools.append(b)
        self.edit_menu = Gtk.MenuButton(
            icon_name="document-edit-symbolic",
            tooltip_text=tr("EditMenu"),
            popover=self.menu_for(self.edit_actions()),
        )
        self.tools.append(self.edit_menu)
        self.tools.append(Gtk.Box(hexpand=True))
        self.tools.append(
            Gtk.MenuButton(
                icon_name="view-sort-ascending-symbolic",
                tooltip_text=tr("HintSort"),
                popover=self.menu_for(
                    [
                        (key, lambda k=key: self.order(k))
                        for key in ("Name", "Modified", "EntryType", "Size")
                    ]
                ),
            )
        )
        self.status = box(gap=12, margin=9)
        self.status.add_css_class("toolbar")
        self.count = label("", "caption", hexpand=True)
        self.status.append(self.count)
        self.spin = Gtk.Spinner()
        self.status.append(self.spin)
        self.batch = Gtk.CheckButton(label=tr("BatchMode"))
        self.batch.set_active(options.get("BatchMode") == "Enabled")
        self.batch.connect("toggled", self.batch_changed)
        self.status.append(self.batch)
        self.encoding = self.encoding_box()
        self.status.append(self.encoding)
        self.empty = Adw.StatusPage(
            icon_name="folder-open-symbolic", title=tr("EmptyFolder")
        )
        self.stack = Gtk.Stack(vexpand=True)
        self.stack.add_child(self.table.area)
        self.stack.add_child(self.empty)
        mid = box(True, 0)
        for w in (
            self.tools,
            Gtk.Separator(),
            self.stack,
            Gtk.Separator(),
            self.status,
        ):
            mid.append(w)
        self.right.set_start_child(mid)
        view = Adw.ToolbarView()
        view.add_top_bar(self.header)
        view.set_content(self.left)
        self.set_content(view)
        self.bind_actions()
        self.connect("close-request", self.closing)
        self._layout_mode = None
        self.connect("realize", self.track_layout)
        self.connect("map", self.resize_panels)

    def track_layout(self, *_):
        """Учитывает реальный размер поверхности при привязке к краю экрана."""
        self.get_surface().connect_after("layout", self.resize_panels)

    def resize_panels(self, *_):
        width = self.get_surface().get_width() or self.get_default_size()[0]
        mode = (width >= 870, width >= 1050)
        if self._layout_mode == mode:
            return
        self._layout_mode = mode
        self.places.area.set_visible(mode[0] and options.get("Sidebar", "1") == "1")
        self.inspector.area.set_visible(
            mode[1] and options.get("Inspector", "1") == "1"
        )
        self.table.fit()

    def toggle(self, area):
        area.set_visible(not area.get_visible())
        options["Sidebar" if area == self.places.area else "Inspector"] = str(
            int(area.get_visible())
        )

    def closing(self, *_):
        if self.saving:
            self.app.center.show()
            return True
        if self.pending:
            self.discard(self.close)
            return True
        if self.loading:
            self.loading.cancel()
        self.filter_stop.set()
        self.generation += 1
        self.inspector.reset()
        self.clip = None
        if self.monitor:
            self.monitor.cancel()
        for key, area in [
            ("SidebarWidth", self.places.area),
            ("InspectorWidth", self.inspector.area),
        ]:
            if area.get_visible() and area.get_width() > 100:
                options[key] = str(area.get_width())
        save()
        for token in self.places.connections:
            self.places.monitor.disconnect(token)
        self.app.workspace = None
        if self.app.center.active():
            self.app.center.show()
        return False

    def find(self):
        self.whole.set_visible(bool(self.archive))
        self.titlebar.set_visible_child(self.search_panel)
        self.search.grab_focus()

    def location(self):
        self.address.set_text(str(self.display_path()))
        self.titlebar.set_visible_child(self.address)
        self.address.grab_focus()
        self.address.select_region(0, -1)

    def submit_path(self, entry):
        """Повторное подтверждение виртуального пути сохраняет открытый документ."""
        text = entry.get_text()
        if text == str(self.display_path()) or not text:
            self.reset_title()
            return
        try:
            path = Path(text).expanduser()
        except RuntimeError as error:
            message(self, "Error", str(error))
            return
        self.navigate(self.directory / path)

    def reset_title(self):
        self.titlebar.set_visible_child(self.crumbs)
        self.search.set_text("")

    def display_path(self):
        """Показывает логическое расположение, не раскрывая каталог временных копий."""
        if not self.archive:
            return self.directory
        outer, *nested = self.app.archive_chain(self.archive)
        return outer.joinpath(*(self.app.parents[p][2] for p in nested))

    def trail(self):
        from common import clear

        clear(self.crumbs)
        path = self.archive or self.directory
        self.crumbs.append(button("folder-open-symbolic", "GoToFolder", self.location))
        parts = [(path, path.name or "/", "")]
        if self.prefix:
            for bit in self.prefix.rstrip("/").split("/"):
                parts.append((path, bit, parts[-1][2] + bit + "/"))
        elif path in self.app.parents:
            parent, prefix, _ = self.app.parents[path]
            parts.insert(0, (parent, parent.name, prefix))
        elif path.parent != path:
            parts.insert(0, (path.parent, path.parent.name or "/", ""))
        for p, name, prefix in parts[-2:]:
            self.crumbs.append(Gtk.Image(icon_name="go-next-symbolic", pixel_size=12))
            b = Gtk.Button(
                child=label(name, "heading", max_width_chars=17),
                tooltip_text=name if p in self.app.parents else str(p),
            )
            b.add_css_class("flat")
            b.connect("clicked", lambda _, a=p, b=prefix: self.navigate(a, b))
            self.crumbs.append(b)

    def travel(self, direction):
        i = self.cursor + direction
        if 0 <= i < len(self.history):
            self.navigate(*self.history[i], index=i)

    def up(self):
        if self.prefix:
            parent = self.prefix.rstrip("/").rpartition("/")[0]
            self.navigate(self.archive, parent + "/" if parent else "")
        elif self.archive in self.app.parents:
            parent, prefix, _ = self.app.parents[self.archive]
            self.navigate(parent, prefix)
        else:
            self.navigate((self.archive or self.directory).parent)

    def reload(self):
        self.navigate(self.archive or self.directory, self.prefix, refresh=True)

    def locate_result(self):
        """Открывает родительскую папку результата и выделяет найденную запись."""
        selected = self.table.selected()
        if self.archive and len(selected) == 1:
            path = selected[0].path
            self.navigate(self.archive, path[: path.rfind("/") + 1], locate=path)

    def navigate(
        self, path, prefix="", index=None, refresh=False, secret=None, locate=None
    ):
        """Меняет историю только после успешной загрузки актуального запроса."""
        path = Path(os.path.abspath(path))
        if self.saving:
            return
        if self.pending and (path != self.archive or refresh):
            self.discard(
                lambda: self.navigate(path, prefix, index, refresh, secret, locate)
            )
            return
        self.filter_stop.set()
        self.generation += 1
        token = self.generation
        if self.loading:
            self.loading.cancel()
        password = self.secret if path == self.archive else ""
        if secret is not None:
            password = secret
        job = self.loading = Job("catalog", path, secret=password)
        self.spin.start()

        def load():
            if path.is_dir():
                return False, disk_entries(path), None
            st = path.stat()
            stamp = (st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns)
            if path == self.archive and not refresh:
                if stamp == self.stamp:
                    return True, self.rows, stamp
                if self.pending:
                    raise ValueError(tr("UpdateLocked"))
            if not path.is_file():
                raise ValueError(tr("Invalid"))
            return True, job.run() or [], stamp

        def ready(data, error):
            if token != self.generation:
                return
            self.spin.stop()
            self.loading = None
            if error:
                self.places.select(self.directory)
                if any(
                    s in str(error).lower() for s in ("password", "encrypted", "парол")
                ):
                    self.password(
                        lambda p: self.navigate(path, prefix, index, True, p, locate)
                    )
                else:
                    if (
                        path == self.archive
                        and not self.pending
                        and (refresh or not path.exists())
                    ):
                        self.navigate(
                            path.parent if path.parent.exists() else Path.home()
                        )
                    elif not self.table.entries:
                        self.render()
                    if (
                        path.suffix.lower() == ".zip"
                        and path not in self.app.parents
                        and "zip: not a valid zip file" in str(error)
                    ):
                        ask(
                            self,
                            "RepairZip",
                            path.name + "\n" + tr("OfferRepair"),
                            ["Cancel", "RepairZip"],
                            lambda key: (
                                self.repair_zip(path) if key == "RepairZip" else None
                            ),
                        )
                    else:
                        message(self, "Error", str(error))
                return
            is_archive, self.rows, self.stamp = data
            if self.monitor:
                self.monitor.cancel()
                self.monitor = None
            self.archive = path if is_archive else None
            if is_archive:
                try:
                    self.monitor = Gio.File.new_for_path(str(path)).monitor_file(
                        Gio.FileMonitorFlags.NONE, None
                    )
                    self.monitor.connect("changed", self.archive_changed)
                except GLib.Error as ex:
                    print(ex.message)
            self.directory = (
                self.app.archive_chain(path)[0].parent if is_archive else path
            )
            self.prefix = (
                prefix
                if is_archive and any(e["Name"].startswith(prefix) for e in self.rows)
                else ""
            )
            self.secret = password if is_archive else ""
            self.set_title(path.name or "Zyl")
            if index is not None:
                self.cursor = index
            elif not self.history or self.history[self.cursor] != (path, self.prefix):
                self.history = self.history[: self.cursor + 1] + [(path, self.prefix)]
                self.cursor += 1
            self.back.set_sensitive(self.cursor > 0)
            self.forward.set_sensitive(self.cursor + 1 < len(self.history))
            self.places.select(self.directory)
            self.reset_title()
            self.trail()
            self.render(locate)

        background(load, ready)

    def archive_changed(self, monitor, *_):
        """Закрывает устаревший каталог при удалении или замене архива."""

        def check():
            self.watch_delay = None
            if (
                self.monitor != monitor
                or not self.archive
                or self.saving
                or self.loading
            ):
                return False
            try:
                st = self.archive.stat()
            except OSError as error:
                if not self.pending:
                    self.navigate(
                        self.directory if self.directory.exists() else Path.home()
                    )
                message(self, "Error", str(error))
                return False
            if self.stamp != (st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns):
                if self.pending:
                    message(self, "Error", tr("UpdateLocked"))
                else:
                    self.reload()
            return False

        if self.watch_delay:
            GLib.source_remove(self.watch_delay)
        self.watch_delay = GLib.timeout_add(400, check)

    def order(self, key):
        self.reverse = not self.reverse if self.sort == key else False
        self.sort = key
        self.render()

    def scope_changed(self, button):
        """Пересчитывает результаты без изменения адреса и истории."""
        options["WholeArchive"] = "Enabled" if button.get_active() else "Disabled"
        save()
        self.render()

    def search_changed(self, field):
        """Игнорирует отложенный сигнал после сброса запроса при навигации."""
        if field.get_text().strip() != self.rendered_query:
            self.render()

    def render(self, locate=None):
        """Отменяет устаревшую выборку и не блокирует GTK на больших архивах."""
        if self.loading:
            return
        self.filter_stop.set()
        cancelled = self.filter_stop = threading.Event()
        text = self.rendered_query = self.search.get_text().strip()
        prefix = "" if text and self.whole.get_active() else self.prefix
        rows, archive, sort, reverse = self.rows, self.archive, self.sort, self.reverse

        def collect():
            return sorted_entries(
                rows,
                archive,
                prefix,
                Query(text) if text else None,
                sort,
                reverse,
                cancelled,
            )

        def show(entries, error):
            if cancelled.is_set():
                return
            self.spin.stop()
            if error:
                message(self, "Error", str(error))
                return
            self.empty.set_title(tr("NoMatches" if text else "EmptyFolder"))
            self.stack.set_visible_child(self.table.area if entries else self.empty)
            self.table.show(entries)
            if locate:
                self.table.reveal(locate)

        if len(rows) < 4096:
            show(collect(), None)
        else:
            self.table.show([])
            self.spin.start()
            background(collect, show)

    def inspect(self):
        if not hasattr(self, "count"):
            return
        selected = self.table.selected()
        count = item_count(len(self.table.entries))
        if selected:
            count += f"  ·  {tr('SelectionCount')}: {len(selected)}"
        self.batch.set_visible(self.editable())
        self.batch.set_sensitive(not self.saving)
        total = sum(map(len, self.pending))
        self.batch.set_label(tr("BatchMode") + (f" ({total})" if total else ""))
        self.count.set_text(count)
        self.edit_menu.set_visible(self.editable())
        self.encoding.set_visible(
            bool(self.archive and archive_extension(self.archive.name) == "zip")
        )
        for key in ("Extract", "TestArchive"):
            self.buttons[key].set_sensitive(
                bool(
                    self.archive
                    or (
                        selected
                        and all(
                            not e.folder and archive_extension(e.name) for e in selected
                        )
                    )
                )
            )
        for key in ("AddFiles", "RemoveEntries", "UndoEdit", "Save"):
            self.buttons[key].set_visible(self.editable())
        self.buttons["RemoveEntries"].set_sensitive(bool(selected))
        for key in ("Save", "UndoEdit"):
            self.buttons[key].set_sensitive(bool(self.pending) and not self.saving)
        self.inspector.show(selected)
        self.table.fit()

    def open_entry(self, e):
        if e.folder:
            if self.archive:
                self.navigate(self.archive, e.path + "/")
            else:
                self.navigate(e.path)
        elif archive_extension(e.name):
            if self.archive:
                self.nested(e)
            else:
                self.navigate(e.path)
        else:
            self.inspector.preview(e)
