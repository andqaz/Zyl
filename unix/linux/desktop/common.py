"""Общие настройки GTK, локализация и фабрики стандартных элементов GNOME."""

import configparser
import json
import os
from pathlib import Path

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
gi.require_version("Gdk", "4.0")
from gi.repository import Adw, Gdk, Gio, GLib, Gtk, Pango  # noqa: F401

ROOT = Path(__file__).resolve().parent.parent
CORE = ROOT / "zyl"
CONFIG = Path(GLib.get_user_config_dir()) / "zyl/desktop.ini"
LANGS = {
    "en": "English",
    "ru": "Русский",
    "kk": "Қазақша",
    "de": "Deutsch",
    "es": "Español",
    "pt": "Português",
    "fr": "Français",
    "it": "Italiano",
    "ja": "日本語",
    "ko": "한국어",
    "zh": "简体中文",
}
# Единый справочник поставки собран из shared/formats.inc.
_FORMATS = json.loads((ROOT / "formats.json").read_text("utf8"))
FORMATS = [ext for ext, (role, _) in _FORMATS.items() if role in ("edit", "pack")]
SINGLE = [ext for ext, (role, _) in _FORMATS.items() if role == "single"]


def archive_extension(name):
    """Различает составные расширения TAR, одиночные потоки и части ZIP/7z."""
    parts = name.lower().rsplit(".", 2)
    if len(parts) < 2:
        return ""
    suffix = parts[-1]
    if len(parts) == 3:
        pair = ".".join(parts[-2:])
        if pair in _FORMATS:
            return pair
        if (
            parts[-2] in ("zip", "7z")
            and 3 <= len(suffix) <= 9
            and suffix.isascii()
            and suffix.isdecimal()
        ):
            number = int(suffix)
            if number and f"{number:03d}" == suffix:
                return parts[-2]
    return suffix if suffix in _FORMATS else ""


def extraction_targets(paths):
    """Возвращает источник и имя папки один раз на серию нумерованных томов."""
    seen = set()
    for path in paths:
        base = path.stem
        if path.suffix[1:].isdigit() and archive_extension(path.name) in ("zip", "7z"):
            series = path.with_suffix("")
            if series in seen:
                continue
            seen.add(series)
            base = series.stem
        if base in ("", ".", ".."):
            base = path.name
        yield path, base


def archive_asset(name):
    """Возвращает значок из общего каталога по расширению или его псевдониму."""
    ext = archive_extension(name)
    return ROOT / (_FORMATS[ext][1] + ".png") if ext else None


ENCODINGS = [
    "0",
    "866",
    "1251",
    "437",
    "850",
    "1250",
    "1252",
    "1253",
    "1254",
    "1255",
    "1256",
    "932",
    "936",
    "949",
    "950",
]
prefs = configparser.ConfigParser(interpolation=None)
prefs.optionxform = str
prefs.read(CONFIG, encoding="utf8")
if not prefs.has_section("Desktop"):
    prefs.add_section("Desktop")
options = prefs["Desktop"]
language = options.get("ZYL_LANGUAGE")
if language not in LANGS:
    language = next((s[:2] for s in GLib.get_language_names() if s[:2] in LANGS), "en")
words = json.loads((ROOT / "Languages" / (language + ".json")).read_text("utf-8-sig"))


def tr(key):
    """Получает строку из поставляемых словарей, оставляет технические названия."""
    return words.get(key, key)


def item_count(count):
    """Формирует подпись счётчика с единственным числом для языков с разными формами."""
    if count == 1:
        singular = {
            "en": "1 item",
            "de": "1 Element",
            "es": "1 elemento",
            "it": "1 elemento",
            "fr": "1 élément",
            "pt": "1 item",
        }
        if language in singular:
            return singular[language]
    return tr("Items").replace("{0}", str(count))


def save():
    """Атомарно обновляет общий с расширением Nautilus профиль."""
    import tempfile

    CONFIG.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(mode="w", dir=CONFIG.parent, delete=False) as f:
        prefs.write(f, space_around_delimiters=False)
    os.replace(f.name, CONFIG)


def theme():
    """Применяет выбор системной, тёмной или светлой палитры."""
    Adw.StyleManager.get_default().set_color_scheme(
        {"Light": Adw.ColorScheme.FORCE_LIGHT, "Dark": Adw.ColorScheme.FORCE_DARK}.get(
            options.get("ZYL_THEME"), Adw.ColorScheme.DEFAULT
        )
    )


def box(vertical=False, gap=6, margin=0):
    """Контейнер с симметричными внутренними полями."""
    return Gtk.Box(
        orientation=Gtk.Orientation.VERTICAL
        if vertical
        else Gtk.Orientation.HORIZONTAL,
        spacing=gap,
        margin_top=margin,
        margin_bottom=margin,
        margin_start=margin,
        margin_end=margin,
    )


def label(text, style="", **kw):
    """Однострочная подпись с сокращением и полным текстом при наведении."""
    w = Gtk.Label(label=str(text), xalign=0, ellipsize=Pango.EllipsizeMode.END, **kw)
    if style:
        w.add_css_class(style)
    return w


def button(icon, hint, action, style="flat"):
    """Кнопка с локализованным доступным названием."""
    w = Gtk.Button(icon_name=icon, tooltip_text=tr(hint), valign=Gtk.Align.CENTER)
    if style:
        w.add_css_class(style)
    w.connect("clicked", lambda *_: action())
    return w


def scroll(child):
    """Область вертикальной прокрутки, которая не расширяет окно."""
    return Gtk.ScrolledWindow(
        child=child, vexpand=True, hexpand=True, hscrollbar_policy=Gtk.PolicyType.NEVER
    )


def clear(container):
    """Освобождает дочерние элементы перед обновлением содержимого."""
    while container.get_first_child():
        container.remove(container.get_first_child())


def choose(parent, mode, callback, multiple=False, folder=None, name=None):
    """Открывает системный выбор локальных путей, учитывая отмену."""
    dialog = Gtk.FileDialog()
    if folder:
        dialog.set_initial_folder(Gio.File.new_for_path(str(folder)))
    if name:
        dialog.set_initial_name(name)
    method = (
        "select_multiple_folders"
        if multiple and mode == "select_folder"
        else mode + ("_multiple" if multiple else "")
    )

    def done(obj, result):
        try:
            data = getattr(obj, method + "_finish")(result)
        except GLib.Error as e:
            if e.code != Gtk.DialogError.DISMISSED:
                message(parent, "Error", e.message)
            return
        paths = [f.get_path() for f in (data if multiple else [data])]
        if all(paths):
            callback([Path(p) for p in paths])
        else:
            message(parent, "Error", tr("Invalid"))

    getattr(dialog, method)(parent, None, done)


def ask(parent, title, body, choices, callback, extra=None, danger=None):
    """Показывает неблокирующий диалог и передаёт идентификатор ответа."""
    dlg = Adw.MessageDialog(
        transient_for=parent, modal=True, heading=tr(title), body=body
    )
    if extra:
        dlg.set_extra_child(extra)
    for key in choices:
        dlg.add_response(key, tr(key))
    dlg.set_close_response(choices[0])
    if len(choices) > 1:
        dlg.set_default_response(choices[-1] if not danger else choices[0])
        dlg.set_response_appearance(
            danger or choices[-1],
            Adw.ResponseAppearance.DESTRUCTIVE
            if danger
            else Adw.ResponseAppearance.SUGGESTED,
        )
    dlg.connect("response", lambda _, key: callback(key))
    dlg.present()


def message(parent, title, body):
    """Сообщает результат операции."""
    ask(parent, title, body[:1500], ["Close"], lambda _: None)
