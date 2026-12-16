"""Формы создания архива, настроек и сведений о Zyl на Libadwaita."""

from pathlib import Path

from common import (
    FORMATS,
    LANGS,
    ROOT,
    SINGLE,
    Adw,
    Gtk,
    ask,
    choose,
    item_count,
    message,
    options,
    save,
    theme,
    tr,
)


def combo(group, key, values, default, labels=None):
    """Добавляет нативный выбор значения и возвращает строку настроек."""
    row = Adw.ComboRow(
        title=tr(key), model=Gtk.StringList.new(labels or [tr(v) for v in values])
    )
    row.set_selected(values.index(default) if default in values else 0)
    group.add(row)
    return row


def create_dialog(owner, paths):
    """Показывает параметры сжатия, затем запрашивает расположение архива."""
    formats = FORMATS + SINGLE if len(paths) == 1 and paths[0].is_file() else FORMATS
    group = Adw.PreferencesGroup()
    fmt = combo(
        group,
        "Format",
        formats,
        options.get("ZYL_FORMAT"),
        [f.upper() for f in formats],
    )
    level = combo(
        group,
        "Level",
        ["1", "5", "9"],
        options.get("ZYL_LEVEL", "5"),
        [tr(k) for k in ("Fast", "Normal", "Maximum")],
    )
    secret = Adw.PasswordEntryRow(title=tr("OptionalPassword"))
    repeat = Adw.PasswordEntryRow(title=tr("RepeatPassword"))
    volume = Adw.EntryRow(
        title=tr("VolumeSize") + " · " + tr("VolumeUnit"),
        input_purpose=Gtk.InputPurpose.DIGITS,
    )
    solid = Adw.SwitchRow(title=tr("SolidMode"))
    skip = Adw.SwitchRow(title=tr("SkipEmpty"))
    verify = Adw.SwitchRow(title=tr("VerifyAfter"))
    for w in (secret, repeat, volume, solid, skip, verify):
        group.add(w)

    def adjust(*_):
        ext = formats[fmt.get_selected()]
        for w in (secret, repeat, volume):
            w.set_visible(ext in ("zip", "7z"))
        solid.set_visible(ext == "7z")
        skip.set_visible(ext == "cab")
        level.set_sensitive(ext not in ("tar", "iso", "dmg"))

    fmt.connect("notify::selected", adjust)
    adjust()

    def proceed(key):
        if key == "Cancel":
            return
        ext = formats[fmt.get_selected()]
        pwd = secret.get_text() if secret.get_visible() else ""
        if secret.get_visible() and pwd != repeat.get_text():
            message(owner, "Error", tr("PasswordMismatch"))
            return
        size = volume.get_text() if volume.get_visible() else ""
        if size and (not size.isdecimal() or len(size) > 7 or int(size) > 4194303):
            message(owner, "Error", tr("Invalid"))
            return
        env = {
            "ZYL_LEVEL": ("1", "5", "9")[level.get_selected()],
            "ZYL_MAC_VERIFY": str(int(verify.get_active())),
            "ZYL_MAC_SOLID": str(int(ext == "7z" and solid.get_active())),
            # publishDesktopArchive принимает МиБ и переводит их в байты при записи.
            "ZYL_MAC_VOLUME": str(int(size or 0)),
            "ZYL_MAC_SKIP_EMPTY_DIRS": str(int(ext == "cab" and skip.get_active())),
        }
        name = (
            paths[0].name
            if ext in SINGLE
            else paths[0].stem
            if len(paths) == 1
            else paths[0].parent.name
        )

        def pack(files):
            dest = files[0]
            if not dest.name.lower().endswith("." + ext):
                dest = Path(str(dest) + "." + ext)
            owner.app.pack(paths, dest, pwd, env)

        choose(
            owner,
            "save",
            pack,
            folder=paths[0].parent,
            name=(name or "Archive") + "." + ext,
        )

    ask(
        owner,
        "NewArchive",
        item_count(len(paths)),
        ["Cancel", "ToolCreate"],
        proceed,
        group,
    )


def preferences(owner):
    """Сохраняет общие настройки при изменении, язык применяется при запуске."""
    win = Adw.PreferencesWindow(
        transient_for=owner,
        modal=True,
        title=tr("Settings"),
        default_width=670,
        default_height=580,
    )

    def page(key, icon):
        p = Adw.PreferencesPage(title=tr(key), icon_name=icon)
        g = Adw.PreferencesGroup()
        p.add(g)
        win.add(p)
        return g

    def set_option(key, value):
        options[key] = value
        save()
        if key == "ZYL_THEME":
            theme()
        if key == "ZYL_AUTO_UPDATE":
            owner.app.schedule_update()

    def pick(group, key, title, values, labels=None):
        row = combo(group, title, values, options.get(key), labels)
        row.connect(
            "notify::selected", lambda r, _: set_option(key, values[r.get_selected()])
        )
        return row

    def switch(group, key, title, default="Enabled"):
        row = Adw.SwitchRow(
            title=tr(title), active=options.get(key, default) == "Enabled"
        )
        row.connect(
            "notify::active",
            lambda r, _: set_option(key, "Enabled" if r.get_active() else "Disabled"),
        )
        group.add(row)

    ui = page("Appearance", "preferences-desktop-appearance-symbolic")
    pick(
        ui,
        "ZYL_THEME",
        "Theme",
        ["System", "Light", "Dark"],
        [tr("SystemLanguage"), tr("Light"), tr("Dark")],
    )
    pick(
        ui,
        "ZYL_LANGUAGE",
        "Language",
        ["System", *LANGS],
        [tr("SystemLanguage"), *LANGS.values()],
    ).set_subtitle(tr("LanguageRestart"))
    start = Adw.ActionRow(
        title=tr("StartFolder"),
        subtitle=owner.inspector.folder_label(owner.app.start_folder()),
    )

    def change(paths):
        set_option("Startup", str(paths[0]))
        start.set_subtitle(owner.inspector.folder_label(paths[0]))

    start.add_suffix(Gtk.Image(icon_name="folder-open-symbolic"))
    start.set_activatable(True)
    start.connect("activated", lambda *_: choose(win, "select_folder", change))
    ui.add(start)
    switch(ui, "OpenInstead", "OpenInstead", "Disabled")
    switch(ui, "ZYL_AUTO_UPDATE", "AutoUpdate")
    update = Adw.ActionRow(title=tr("CheckUpdates"), activatable=True)
    update.add_suffix(Gtk.Image(icon_name="view-refresh-symbolic"))
    update.connect("activated", lambda *_: owner.app.schedule_update(True, update))
    ui.add(update)
    pack = page("Compression", "package-x-generic-symbolic")
    pick(pack, "ZYL_FORMAT", "Format", FORMATS, [s.upper() for s in FORMATS])
    pick(
        pack,
        "ZYL_LEVEL",
        "Level",
        ["5", "1", "9"],
        [tr(k) for k in ("Normal", "Fast", "Maximum")],
    )
    threads = list(map(str, range(9)))
    pick(pack, "ZYL_PACK_THREADS", "PackThreads", threads, [tr("Auto"), *threads[1:]])
    extract = page("Extraction", "folder-download-symbolic")
    pick(
        extract,
        "ZYL_EXTRACT_THREADS",
        "ExtractThreads",
        threads,
        [tr("Auto"), *threads[1:]],
    )
    pick(extract, "ZYL_ROOT", "Destination", ["UseArchiveRoot", "UseArchiveName"])
    pick(
        extract,
        "ZYL_CONFLICT",
        "FileConflict",
        ["ConflictAsk", "ConflictSkip", "ConflictBoth", "ConflictReplace"],
    )
    menu = page("Nautilus", "system-file-manager-symbolic")
    for suffix, title in [
        ("", "Nautilus"),
        ("_VIEW", "BrowseVerb"),
        ("_EXTRACT", "ExtractVerb"),
        ("_PACK", "CreateVerb"),
    ]:
        switch(menu, "ZYL_MENU" + suffix, title)
    win.present()


def about(owner):
    """Использует системное окно приложения GNOME и текст лицензии поставки."""
    win = Adw.AboutWindow(
        transient_for=owner,
        application_name="Zyl",
        application_icon="zyl",
        developer_name="Andrey Komarov",
        version=(ROOT / "version").read_text().strip(),
        website="https://andqaz.github.io/Zyl/",
        issue_url="https://github.com/andqaz/Zyl/issues",
        copyright="© 2026 Andrey Komarov",
        license_type=Gtk.License.CUSTOM,
        license=(ROOT / "Licenses/Zyl-License.txt").read_text(),
    )
    win.add_link("GitHub", "https://github.com/andqaz/Zyl")
    win.present()
