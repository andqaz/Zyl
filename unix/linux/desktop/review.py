"""Просмотр очереди правок и выбор изменений для нового ZIP в виртуальном списке GTK."""

from common import Adw, Gtk, box, button, item_count, label, scroll, tr


class Review(Adw.Window):
    """Для синхронизации возвращает индексы выбранных строк, для очереди сохраняет порядок всех команд."""

    def __init__(
        self, owner, title, subtitle, changes, save=None, selective=False, export=None
    ):
        super().__init__(
            transient_for=owner,
            modal=True,
            title=tr(title),
            default_width=640,
            default_height=470,
        )
        self.changes = changes
        self.selective = selective
        self.save = save
        frame = Adw.ToolbarView()
        self.set_content(frame)
        header = Adw.HeaderBar(
            show_start_title_buttons=False, show_end_title_buttons=False
        )
        header.set_title_widget(
            Adw.WindowTitle(title=tr(title).rstrip("…"), subtitle=subtitle)
        )
        cancel = Gtk.Button(label=tr("Cancel" if save else "Close"))
        cancel.connect("clicked", lambda *_: self.close())
        header.pack_start(cancel)
        if export:
            self.export = button(
                "document-save-as-symbolic", "SaveReport", lambda: export(self)
            )
            header.pack_start(self.export)
        if save:
            self.accept = Gtk.Button(label=tr("ToolSave"))
            self.accept.add_css_class("suggested-action")
            self.accept.connect("clicked", self.submit)
            header.pack_end(self.accept)
        frame.add_top_bar(header)
        pane = box(True, 12, 18)
        frame.set_content(pane)
        strings = Gtk.StringList.new([name for _, name in changes])
        self.selection = (
            Gtk.MultiSelection(model=strings)
            if selective
            else Gtk.NoSelection(model=strings)
        )
        if selective:
            self.all = Gtk.CheckButton(label=tr("SelectAll"))
            self.all.connect("toggled", self.toggle_all)
            pane.append(self.all)
            self.selection.connect("selection-changed", self.refresh)
            self.refresh()
        factory = Gtk.SignalListItemFactory()
        factory.connect("setup", self.setup)
        factory.connect("bind", self.bind)
        view = Gtk.ListView(model=self.selection, factory=factory, show_separators=True)
        area = scroll(view)
        area.add_css_class("card")
        pane.append(area)
        pane.append(
            label(
                tr("PickChanges") if selective else item_count(len(changes)),
                "dim-label",
            )
        )

    def setup(self, _, item):
        """Поддерживает синхронизацию флажков при повторном использовании строк."""
        row = box(False, 12, 12)
        if self.selective:
            item.check = Gtk.CheckButton()
            item.check.connect("toggled", lambda b: self.toggle(item, b))
            item.connect(
                "notify::selected",
                lambda *_: item.check.set_active(item.get_selected()),
            )
            row.append(item.check)
        item.name = label("", hexpand=True)
        item.action = label("", "caption-heading")
        row.append(item.name)
        row.append(item.action)
        item.set_child(row)

    def bind(self, _, item):
        action, name = self.changes[item.get_position()]
        item.action.set_text(tr(action))
        item.name.set_text(name)
        item.name.set_tooltip_text(name)
        if self.selective:
            item.check.set_active(item.get_selected())
            item.check.set_tooltip_text(name)

    def toggle(self, item, check):
        if not item.get_item() or item.get_selected() == check.get_active():
            return
        if check.get_active():
            self.selection.select_item(item.get_position(), False)
        else:
            self.selection.unselect_item(item.get_position())

    def toggle_all(self, check):
        if not self.syncing:
            if check.get_active():
                self.selection.select_all()
            else:
                self.selection.unselect_all()

    def refresh(self, *_):
        count = self.selection.get_selection().get_size()
        self.syncing = True
        self.all.set_inconsistent(0 < count < len(self.changes))
        self.all.set_active(count == len(self.changes))
        self.all.set_label(f"{tr('SelectAll')}   ·   {count} / {len(self.changes)}")
        self.syncing = False
        self.accept.set_sensitive(count > 0)

    def submit(self, *_):
        """Фиксирует выбор до уничтожения виджетов и запускает сохранение у владельца."""
        bits = self.selection.get_selection()
        self.close()
        self.save(bits)
