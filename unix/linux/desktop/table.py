"""Колонки GTK, флажки выбора, сортировка и контекстные действия файлового списка."""

from catalog import Catalog
from common import Gdk, Gtk, box, label, scroll, tr
from transfer import bind_drag


class Table:
    """Отображает общую модель файлов и записей архива."""

    def __init__(self, owner):
        self.owner = owner
        self.selection = Gtk.MultiSelection()
        self.selection.connect("selection-changed", lambda *_: owner.inspect())
        self.view = Gtk.ColumnView(model=self.selection, show_column_separators=False)
        self.view.add_css_class("data-table")
        # Перехватываем щелчок до смены фокуса строки в GtkColumnView.
        # Иначе первый переход к следующей строке сбрасывает уже отмеченные файлы.
        checks = Gtk.GestureClick(button=1)
        checks.set_exclusive(True)
        checks.set_propagation_phase(Gtk.PropagationPhase.CAPTURE)
        checks.connect("pressed", self.check_pressed)
        owner.add_controller(checks)
        self.view.connect("activate", lambda _, i: owner.open_entry(self.entries[i]))
        self.entries = []
        self.columns = []
        for pos, (key, width) in enumerate(
            [("Name", -1), ("Modified", 145), ("EntryType", 94), ("Size", 101)]
        ):
            factory = Gtk.SignalListItemFactory()
            factory.connect("setup", self.setup, pos)
            factory.connect("bind", self.bind, pos)
            column = Gtk.ColumnViewColumn(
                title=tr(key), factory=factory, resizable=True, expand=not pos
            )
            column.set_fixed_width(width)
            self.view.append_column(column)
            self.columns.append(column)
        self.area = scroll(self.view)
        self.area.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.AUTOMATIC)
        self.area.get_hadjustment().connect("changed", self.fit)

    def check_pressed(self, gesture, count, x, y):
        """Отмечает только указанный флажок, оставляя обычные щелчки таблице."""
        target = self.owner.pick(x, y, Gtk.PickFlags.DEFAULT)
        if target is None or not target.is_ancestor(self.view):
            return
        slot = target.get_ancestor(Gtk.Stack)
        check = slot.get_visible_child() if slot else None
        if isinstance(check, Gtk.CheckButton):
            gesture.set_state(Gtk.EventSequenceState.CLAIMED)
            check.set_active(not check.get_active())

    def fit(self, *_):
        width = self.area.get_width() or 680
        self.columns[1].set_visible(width > 535)
        self.columns[2].set_visible(width > 650)

    def show(self, entries):
        """Сбрасывает выделение при переходе в новый каталог."""
        self.entries = entries
        self.selection.set_model(Catalog(entries))
        self.area.get_vadjustment().set_value(0)
        self.owner.inspect()

    def selected(self):
        bits = self.selection.get_selection()
        return [self.entries[bits.get_nth(i)] for i in range(bits.get_size())]

    def setup(self, factory, item, pos):
        cell = box(gap=10)
        cell.set_size_request(-1, 36)
        item.text = label("", "dim-label" if pos else "", hexpand=True)
        if pos == 3:
            item.text.set_xalign(1)
        if not pos:
            item.icon = Gtk.Image(pixel_size=24)
            item.check = Gtk.CheckButton(valign=Gtk.Align.CENTER)
            # В GTK 4.14 кнопка способна повторно переключиться при отпускании.
            # Мышь обрабатывает таблица, клавиатура остаётся у флажка.
            item.check.set_can_target(False)
            item.check.set_focus_on_click(False)
            item.slot = Gtk.Stack()
            for child in (item.icon, item.check):
                item.slot.add_child(child)
            cell.append(item.slot)
            item.hover = False
            motion = Gtk.EventControllerMotion()
            motion.connect("enter", lambda *_: self.highlight(item, True))
            motion.connect("leave", lambda *_: self.highlight(item, False))
            cell.add_controller(motion)
            item.check.connect("toggled", lambda b: self.toggle(item, b))
            item.connect(
                "notify::selected", lambda *_: self.highlight(item, item.hover)
            )
        cell.append(item.text)
        click = Gtk.GestureClick(button=3)
        click.connect("pressed", lambda g, n, x, y: self.context(item, cell, x, y))
        cell.add_controller(click)
        bind_drag(self, item, cell)
        item.set_child(cell)

    def context(self, item, cell, x, y):
        if not item.get_selected():
            self.selection.select_item(item.get_position(), True)
        rect = Gdk.Rectangle()
        rect.x, rect.y, rect.width, rect.height = int(x), int(y), 1, 1
        self.owner.context(cell, rect)

    def reveal(self, path):
        """Выделяет запись по полному пути в уже отсортированном каталоге."""
        for index, entry in enumerate(self.entries):
            if entry.path == path:
                self.selection.select_item(index, True)
                if hasattr(self.view, "scroll_to"):
                    self.view.scroll_to(index, None, Gtk.ListScrollFlags.FOCUS, None)
                return

    def highlight(self, item, hover):
        item.hover = hover
        item.check.set_active(item.get_selected())
        item.slot.set_visible_child(
            item.check if hover or item.get_selected() else item.icon
        )

    def toggle(self, item, b):
        if b.get_active() == item.get_selected() or not item.get_item():
            return
        if b.get_active():
            self.selection.select_item(item.get_position(), False)
        else:
            self.selection.unselect_item(item.get_position())

    def bind(self, factory, item, pos):
        e = item.get_item().entry
        if not pos:
            e.paint(item.icon)
            item.check.set_tooltip_text(e.name)
            self.highlight(item, False)
            value = e.name
        elif pos == 1:
            value = (
                f"{e.day % 100:02}.{e.day // 100 % 100:02}.{e.day // 10000}"
                if e.day
                else "—"
            )
        else:
            value = e.kind if pos == 2 else e.size_text
        item.text.set_text(value)
        item.text.set_tooltip_text(value)
