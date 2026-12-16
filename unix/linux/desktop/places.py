"""Папки XDG, смонтированные тома и локальные каталоги облачных клиентов."""

from pathlib import Path

from common import Gio, GLib, Gtk, box, label, scroll, tr


class Places:
    """Перестраивает навигацию при подключении или извлечении диска."""

    def __init__(self, owner):
        self.owner = owner
        self.body = box(True, 4, 10)
        self.area = scroll(self.body)
        self.area.add_css_class("sidebar")
        self.monitor = Gio.VolumeMonitor.get()
        self.connections = [
            self.monitor.connect(signal, self.refresh)
            for signal in ("mount-added", "mount-removed", "mount-changed")
        ]
        self.refresh()

    def refresh(self, *_):
        from common import clear

        clear(self.body)
        self.groups = []
        self.group("Library")
        self.add(Path.home(), GLib.get_user_name(), "user-home-symbolic")
        for key, code in zip(
            ("Desktop", "Downloads", "Documents", "Pictures", "Music", "Movies"),
            ("DESKTOP", "DOWNLOAD", "DOCUMENTS", "PICTURES", "MUSIC", "VIDEOS"),
        ):
            path = GLib.get_user_special_dir(
                getattr(GLib.UserDirectory, "DIRECTORY_" + code)
            )
            if path and Path(path) != Path.home() and Path(path).is_dir():
                self.add(
                    Path(path),
                    tr(key),
                    "user-desktop-symbolic"
                    if code == "DESKTOP"
                    else "folder-" + code.lower() + "-symbolic",
                )
        self.group("Drives")
        self.add(Path("/"), "Linux  /", "drive-harddisk-symbolic")
        for mount in self.monitor.get_mounts():
            path = mount.get_root().get_path()
            if path and path != "/" and not mount.is_shadowed():
                self.add(Path(path), mount.get_name(), "drive-removable-media-symbolic")
        clouds = [
            Path.home() / n
            for n in (
                "Dropbox",
                "Nextcloud",
                "OneDrive",
                "Google Drive",
                "MEGA",
                "pCloudDrive",
            )
        ]
        if any(p.is_dir() for p in clouds):
            self.group("CloudStorage")
            for path in clouds:
                if path.is_dir():
                    self.add(path, path.name, "folder-remote-symbolic")
        self.select(self.owner.directory)

    def group(self, title):
        self.body.append(
            label(tr(title), "heading", margin_start=10, margin_top=13, margin_bottom=6)
        )
        self.list = Gtk.ListBox(selection_mode=Gtk.SelectionMode.SINGLE)
        self.list.add_css_class("navigation-sidebar")
        self.list.connect("row-activated", lambda _, row: self.owner.navigate(row.path))
        self.groups.append(self.list)
        self.body.append(self.list)

    def add(self, path, name, icon):
        row = Gtk.ListBoxRow(tooltip_text=str(path))
        row.path = path
        line = box(gap=12, margin=5)
        line.append(Gtk.Image(icon_name=icon, pixel_size=18))
        line.append(label(name))
        row.set_child(line)
        self.list.append(row)

    def select(self, folder):
        """Выбирает ближайшего родителя текущей папки."""
        match = None
        for group in self.groups:
            group.unselect_all()
            for row in group:
                if folder.is_relative_to(row.path) and (
                    not match or len(row.path.parts) > len(match.path.parts)
                ):
                    match = row
        if match:
            match.get_parent().select_row(match)
