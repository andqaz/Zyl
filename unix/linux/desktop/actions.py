"""Команды выбора, правки и извлечения архива и их привязки к GTK."""

from pathlib import Path

from archive_import import ArchiveImport, member_names, vacant_name
from common import (
    ENCODINGS,
    Gdk,
    Gtk,
    archive_extension,
    ask,
    box,
    choose,
    extraction_targets,
    message,
    options,
    save,
    tr,
)
from dialogs import about, preferences
from draft import Draft
from review import Review
from tools import Tools
from transfer import copy_files, paste_local


class Actions(Tools):
    """Одинаковые действия для контекстного меню, клавиатуры и панели."""

    def editable(self):
        return bool(
            self.archive
            and self.archive.suffix.lower() in (".zip", ".7z")
            and not self.archive.is_relative_to(self.app.temp)
        )

    def encoding_box(self):
        pick = Gtk.DropDown.new_from_strings([tr("AutoEncoding")] + ENCODINGS[1:])
        encoding = options.get("ZYL_ENCODING", "0")
        pick.set_selected(ENCODINGS.index(encoding) if encoding in ENCODINGS else 0)

        def changed(*_):
            options["ZYL_ENCODING"] = ENCODINGS[pick.get_selected()]
            save()
            self.reload()

        pick.connect("notify::selected", changed)
        pick.set_tooltip_text(tr("HintEncoding"))
        return pick

    def open_file(self):
        choose(
            self, "open", lambda paths: self.navigate(paths[0]), folder=self.directory
        )

    def sources(self):
        return [Path(e.path) for e in self.table.selected()] if not self.archive else []

    def create(self):
        Draft(self, self.sources()).present()

    def extract(self, *, entire=False):
        """Сохраняет состав извлечения до открытия системного диалога выбора папки."""
        selection = (
            []
            if entire
            else [{"op": "extract", "name": e.path} for e in self.table.selected()]
        )
        archive = self.archive
        paths = [archive] if archive else self.sources()
        secret = self.secret

        def run(dest):
            for path, name in extraction_targets(paths):
                if selection and archive:
                    self.app.center.start(
                        "Extracting",
                        "selection",
                        path,
                        dest[0],
                        selection,
                        secret=secret,
                    )
                else:
                    self.app.center.start(
                        "Extracting",
                        "extract",
                        path,
                        dest[0] / name,
                        secret=secret,
                    )

        if paths:
            choose(self, "select_folder", run, folder=self.directory)

    def verify(self):
        paths = [self.archive] if self.archive else self.sources()
        for path, _ in extraction_targets(paths):
            self.app.center.start("TestArchive", "test", path, secret=self.secret)

    def password(self, callback):
        field = Gtk.PasswordEntry(show_peek_icon=True)
        ask(
            self,
            "Pass",
            "",
            ["Cancel", "Unlock"],
            lambda k: callback(field.get_text()) if k == "Unlock" else None,
            field,
        )

    def discard(self, callback):
        def response(key):
            if key == "Save":
                self.commit(after_save=callback)
            if key == "DiscardEdits":
                self.pending.clear()
                self.inspect()
                callback()

        ask(
            self,
            "BatchMode",
            tr("SaveOnClose"),
            ["Cancel", "DiscardEdits", "Save"],
            response,
            danger="DiscardEdits",
        )

    def undo(self):
        if self.pending and not self.saving:
            self.pending.pop()
            self.inspect()

    def batch_changed(self, control):
        """Не позволяет случайно записать или сбросить накопленные правки при смене режима."""
        if self.pending and not control.get_active():
            control.set_active(True)
            message(self, "BatchMode", tr("SaveBeforeEncoding"))
            return
        options["BatchMode"] = "Enabled" if control.get_active() else "Disabled"
        save()

    def stage(self, edits):
        if not self.editable() or not edits:
            return
        if any(
            not e["name"] or any(p in ("", ".", "..") for p in e["name"].split("/"))
            for e in edits
        ):
            message(self, "Error", tr("Invalid"))
            return
        if self.saving:
            return
        self.pending.append(edits)
        self.inspect()
        if not self.batch.get_active() and len(self.pending) == 1:
            self.commit(immediate=True)

    def commit(self, after_save=None, immediate=False):
        """Сохраняет проверенную очередь, продолжая переход только после успеха."""
        if not self.pending or not self.editable() or self.saving:
            return
        archive = self.archive
        queue = list(self.pending)
        edits = [e for group in queue for e in group]

        def apply(_):
            if archive != self.archive or self.pending != queue or self.saving:
                return
            try:
                st = archive.stat()
                if self.stamp != (st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns):
                    raise ValueError(tr("UpdateLocked"))
            except (OSError, ValueError) as e:
                message(self, "Error", str(e))
                return
            self.saving = True
            self.inspect()

            def finished():
                self.saving = False
                self.inspect()

            def saved(_):
                if self.app.workspace == self and self.archive == archive:
                    if self.pending[: len(queue)] == queue:
                        del self.pending[: len(queue)]
                    self.clip = None
                    if not self.pending:
                        if after_save:
                            after_save()
                        else:
                            self.reload()

            self.app.center.start(
                "SavingChanges",
                "batch",
                archive,
                edits,
                secret=self.secret,
                done=saved,
                finished=finished,
            )

        if immediate:
            apply(None)
            return
        labels = {
            "add": "AddGroup",
            "merge": "AddGroup",
            "delete": "DeleteGroup",
            "replace": "ReplaceGroup",
            "rename": "RenameEntry",
            "folder": "NewFolder",
            "file": "NewFile",
            "copy": "Duplicate",
        }
        rows = [
            (
                labels[e["op"]],
                e["name"]
                + (" → " + e["target"] if e["op"] in ("rename", "copy") else ""),
            )
            for e in edits
        ]
        Review(self, "ReviewChanges", archive.name, rows, apply).present()

    def replace_selected(self):
        """Сохраняет исходное имя записи при замене содержимого выбранным файлом."""
        entries = self.table.selected()
        if len(entries) != 1 or entries[0].folder or not self.editable():
            return
        archive = self.archive

        def replace(paths):
            if self.archive == archive and paths[0] != archive:
                self.stage(
                    [
                        {
                            "op": "replace",
                            "name": entries[0].path,
                            "target": str(paths[0]),
                        }
                    ]
                )

        choose(self, "open", replace, folder=self.directory)

    def add(self, folder=False):
        choose(
            self,
            "select_folder" if folder else "open",
            self.add_paths,
            True,
            self.directory,
        )

    def add_paths(self, paths):
        """Передаёт проверку имён единому обработчику выбора, вставки и переноса."""
        ArchiveImport(self).start(paths)

    def remove(self):
        selected = self.table.selected()
        if selected and self.editable():
            ask(
                self,
                "RemoveEntries",
                "\n".join(e.name for e in selected[:5]),
                ["Cancel", "ToolDelete"],
                lambda k: (
                    self.stage([{"op": "delete", "name": e.path} for e in selected])
                    if k == "ToolDelete"
                    else None
                ),
                danger="ToolDelete",
            )

    def named(self, op):
        items = self.table.selected()
        edit = op == "rename"
        if edit and len(items) != 1:
            return
        parent, _, leaf = items[0].path.rpartition("/") if edit else ("", "", "")
        prefix = (parent + "/" if parent else "") if edit else self.prefix
        entry = Gtk.Entry(text=leaf, activates_default=True)

        def done(key):
            if key != "ToolSave":
                return
            name = entry.get_text().strip()
            if name in ("", ".", "..") or "/" in name or "\\" in name:
                message(self, "Error", tr("Invalid"))
                return
            path = prefix + name
            self.stage(
                [
                    {"op": op, "name": items[0].path, "target": path}
                    if edit
                    else {"op": op, "name": path}
                ]
            )

        ask(
            self,
            {
                "rename": "RenameEntry",
                "folder": "NewFolder",
                "file": "NewFile",
            }[op],
            "",
            ["Cancel", "ToolSave"],
            done,
            entry,
        )

    def remember(self, cut):
        """Передаёт копии наружу, перемещение ограничено текущим архивом."""
        entries = self.table.selected()
        if not entries:
            return
        copy_files(self, entries, cut)

    def copy_path(self):
        """Копирует путь к каждой выбранной записи с именем архива."""
        names = [
            str(self.display_path() / e.path) if self.archive else e.path
            for e in self.table.selected()
        ]
        if names:
            self.get_clipboard().set("\n".join(names))

    def duplicate(self):
        """Дублирует выделение в исходных папках, сохраняя расширения."""
        self.copy_members([e.path for e in self.table.selected()], duplicate=True)

    def copy_members(self, paths, *, cut=False, duplicate=False):
        """Подбирает назначения для всей группы. Возвращает признак постановки в очередь."""
        if not paths or self.saving or self.loading or not self.editable():
            return False
        taken = member_names(self.rows, self.pending)
        edits = []
        for path in paths:
            target = path if duplicate else self.prefix + Path(path).name
            if cut and path == target:
                continue
            if target.startswith(path + "/"):
                message(self, "Error", tr("Invalid"))
                return False
            target = vacant_name(target, taken)
            taken[target] = None
            edits.append(
                {"op": "rename" if cut else "copy", "name": path, "target": target}
            )
        if not edits:
            return False
        self.stage(edits)
        return True

    def paste_files(self):
        if not self.editable():
            return
        provider = self.get_clipboard().get_content()
        if self.clip and self.clip[0] is provider and self.clip[1] == self.archive:
            _, _, cut, paths = self.clip
            if not self.copy_members(paths, cut=cut):
                return
            if cut:
                self.clip = None
                self.get_clipboard().set_content(None)
        else:
            if self.get_clipboard().get_formats().contain_gtype(
                Gdk.FileList
            ) or self.get_clipboard().get_formats().contain_mime_type("text/uri-list"):
                paste_local(self)

    def menu_for(self, items):
        menu = Gtk.Popover()
        content = box(True, 2)
        for key, fn in items:
            if key is None:
                content.append(Gtk.Separator())
                continue
            w = Gtk.Button(label=tr(key))
            w.get_child().set_xalign(0)
            w.add_css_class("flat")
            w.connect("clicked", lambda _, action=fn: (menu.popdown(), action()))
            content.append(w)
        if len(items) > 10:
            area = Gtk.ScrolledWindow(
                child=content,
                propagate_natural_width=True,
                propagate_natural_height=True,
                max_content_height=440,
                hscrollbar_policy=Gtk.PolicyType.NEVER,
            )
            menu.set_child(area)
        else:
            menu.set_child(content)
        return menu

    def context(self, cell, rect):
        selected = self.table.selected()
        items = [("OpenItem", self.open_selected)] if len(selected) == 1 else []
        if self.archive and len(selected) == 1 and self.search.get_text().strip():
            items.append(("LocateResult", self.locate_result))
        if self.archive or (
            selected
            and all(not e.folder and archive_extension(e.name) for e in selected)
        ):
            if self.archive:
                if selected:
                    items.append(("ExtractSelected", self.extract))
                items.append(("ExtractAll", lambda: self.extract(entire=True)))
            else:
                items.append(("Extract", self.extract))
            items.append(("TestArchive", self.verify))
        items.extend(
            [
                ("SelectAll", self.table.selection.select_all),
                ("CopyPath", self.copy_path),
            ]
        )
        if self.editable():
            items.extend(self.edit_actions())
            if len(selected) == 1 and not selected[0].folder:
                items.append(("ReplaceEntry", self.replace_selected))
            items.append(("PickFolder", lambda: self.add(True)))
        else:
            items.append(("Copy", lambda: self.remember(False)))
            if not self.archive:
                items.append(("Create", self.create))
        if (
            len(selected) == 1
            and not selected[0].folder
            and not archive_extension(selected[0].name)
        ):
            items.append(("ExternalOpen", self.external))
        menu = self.menu_for(items)
        menu.set_parent(cell)
        menu.set_pointing_to(rect)
        menu.connect("closed", lambda p: p.unparent())
        menu.popup()

    def edit_actions(self):
        return [
            ("NewFolder", lambda: self.named("folder")),
            ("NewFile", lambda: self.named("file")),
            ("RenameEntry", lambda: self.named("rename")),
            ("Duplicate", self.duplicate),
            ("Cut", lambda: self.remember(True)),
            ("Copy", lambda: self.remember(False)),
            ("Paste", self.paste_files),
            ("RemoveEntries", self.remove),
        ]

    def main_actions(self):
        return [
            (
                "PickFolder",
                lambda: choose(
                    self,
                    "select_folder",
                    lambda p: self.navigate(p[0]),
                    folder=self.directory,
                ),
            ),
            ("Tools", self.tools_menu),
            ("ShowPanel", self.app.center.show),
            (None, None),
            ("Settings", lambda: preferences(self)),
            ("HelpGuide", self.help),
            ("About", lambda: about(self)),
        ]

    def open_selected(self):
        items = self.table.selected()
        if len(items) == 1:
            self.open_entry(items[0])

    def bind_actions(self):
        ctrl = Gtk.EventControllerKey()

        def keys(_, key, code, state):
            if (
                isinstance(self.get_focus(), (Gtk.Editable, Gtk.TextView))
                and key != Gdk.KEY_Escape
            ):
                return False
            if state & Gdk.ModifierType.CONTROL_MASK:
                funcs = {
                    Gdk.KEY_l: self.location,
                    Gdk.KEY_o: self.open_file,
                    Gdk.KEY_n: self.create,
                    Gdk.KEY_f: self.find,
                    Gdk.KEY_a: self.table.selection.select_all,
                    Gdk.KEY_c: lambda: self.remember(False),
                    Gdk.KEY_s: self.commit,
                    Gdk.KEY_z: self.undo,
                    Gdk.KEY_comma: lambda: preferences(self),
                }
                if self.editable():
                    funcs.update(
                        {
                            Gdk.KEY_x: lambda: self.remember(True),
                            Gdk.KEY_v: self.paste_files,
                            Gdk.KEY_d: self.duplicate,
                        }
                    )
            elif state & Gdk.ModifierType.ALT_MASK:
                funcs = {
                    Gdk.KEY_Left: lambda: self.travel(-1),
                    Gdk.KEY_Right: lambda: self.travel(1),
                    Gdk.KEY_Up: self.up,
                }
            else:
                funcs = {
                    Gdk.KEY_Escape: self.reset_title,
                    Gdk.KEY_F5: self.reload,
                    Gdk.KEY_BackSpace: self.up,
                    Gdk.KEY_space: self.open_selected,
                    Gdk.KEY_F1: self.help,
                    Gdk.KEY_Delete: self.remove,
                }
                if self.editable():
                    funcs[Gdk.KEY_F2] = lambda: self.named("rename")
            if (
                state & Gdk.ModifierType.CONTROL_MASK
                and state & Gdk.ModifierType.SHIFT_MASK
                and Gdk.keyval_to_lower(key) == Gdk.KEY_c
            ):
                self.copy_path()
                return True
            if key not in funcs:
                return False
            funcs[key]()
            return True

        ctrl.connect("key-pressed", keys)
        self.add_controller(ctrl)
        target = Gtk.DropTarget.new(Gdk.FileList, Gdk.DragAction.COPY)

        def drop(controller, files, x, y):
            transfer = controller.get_current_drop()
            if transfer and transfer.get_drag():
                return False
            paths = [Path(f.get_path()) for f in files.get_files() if f.get_path()]
            if (
                not paths
                or self.loading
                or self.saving
                or (self.archive and not self.editable())
            ):
                return False
            if self.editable():
                self.add_paths(paths)
            elif len(paths) == 1 and (
                paths[0].is_dir() or archive_extension(paths[0].name)
            ):
                self.navigate(paths[0])
            else:
                Draft(self, paths).present()
            return True

        target.connect("drop", drop)
        self.add_controller(target)
