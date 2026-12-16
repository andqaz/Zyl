"""Проверяет фактический интерфейс DEB с отдельным профилем, сигналами GTK и архивами."""

import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib
from pathlib import Path
from unittest.mock import patch

base = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(base / "desktop"))
work = tempfile.TemporaryDirectory(dir=Path("build").resolve(), prefix="gtk-workspace-")
root = Path(work.name)
os.environ.update(
    XDG_CONFIG_HOME=str(root / "config"), XDG_CACHE_HOME=str(root / "cache")
)
from app import Application
from common import (
    FORMATS,
    SINGLE,
    Adw,
    GLib,
    Gtk,
    archive_extension,
    extraction_targets,
    language,
    options,
    tr,
)
from dialogs import create_dialog
from draft import Draft
from gi.repository import Gio
from gtk4_recovery import check_recovery
from jobs import records
from transfer import file_provider

assert list(records(io.BytesIO(b"29% + aZYL_STATE PAUSE\n"), "pack")) == [
    b"29% + a",
    b"ZYL_STATE PAUSE",
]

options.update(ZYL_AUTO_UPDATE="Disabled", ZYL_LANGUAGE="ru")
ctx = GLib.MainContext.default()


def wait(condition, timeout=15):
    """Прокручивает настоящий цикл GTK до события или диагностического таймаута."""
    stop = time.monotonic() + timeout
    while not condition():
        if time.monotonic() > stop:
            raise TimeoutError(condition.__code__.co_firstlineno)
        if not ctx.iteration(False):
            time.sleep(0.001)


def fail(kind, value, tb):
    """Не позволяет PyGObject скрыть исключение обработчика от CI."""
    sys.__excepthook__(kind, value, tb)
    os._exit(1)


sys.excepthook = fail
app = Application()
assert app.register(None)
from workspace import Workspace

app.workspace = win = Workspace(app)
win.present()
archive = root / "Expedition.zip"
with zipfile.ZipFile(archive, "w") as z:
    z.writestr("Photos/Lake.txt", "Almaty")
    z.writestr("Route.txt", "Кольсай")
    z.writestr("Map.csv", "A,B")
options["OpenInstead"] = "Disabled"
win.navigate(root)
wait(lambda: win.directory == root and not win.loading)
index = next(i for i, e in enumerate(win.table.entries) if e.name == archive.name)
win.table.view.emit("activate", index)
wait(lambda: win.archive == archive)
assert len(win.table.entries) == 3
assert not app.center.jobs and not (root / "Expedition").exists()
assert archive_extension("Data.TAR.GZ") == "tar.gz"
assert archive_extension("Travel.7z.002") == "7z"
assert not archive_extension("Notes.001")
print("PASS internal activation without extraction", flush=True)
win.table.selection.select_item(1, True)
for all_files, mode in ((False, "selection"), (True, "extract")):
    with (
        patch("actions.choose") as choose_target,
        patch.object(app.center, "start") as start,
    ):
        win.extract(entire=all_files)
        choose_target.call_args.args[2]([root])
        assert start.call_args.args[1:3] == (mode, archive)
        assert len(win.table.selected()) == 1
win.table.selection.unselect_all()
print("PASS independent selection and full extraction commands", flush=True)


def check_positions(widget):
    """Находит флажки по геометрии GTK независимо от темы и масштаба Xvfb."""
    if isinstance(widget, Gtk.Stack) and isinstance(
        widget.get_visible_child(), Gtk.Image
    ):
        ok, rect = widget.compute_bounds(win)
        if ok and widget.get_width() > 0:
            yield (
                int(rect.get_x() + rect.get_width() / 2),
                int(rect.get_y() + rect.get_height() / 2),
            )
    child = widget.get_first_child()
    while child:
        yield from check_positions(child)
        child = child.get_next_sibling()


wait(lambda: len(list(check_positions(win.table.view))) == 3)
print("DISPLAY", type(win.get_display()).__name__, flush=True)
pointer = None
if os.environ.get("GDK_BACKEND") == "wayland":
    from wayland_input import WaylandPointer

    pointer = WaylandPointer(win, wait)
else:
    # Xvfb без оконного менеджера не всегда передаёт фокус первому окну.
    subprocess.run(["xdotool", "windowfocus", str(win.get_surface().get_xid())], check=True)
    wait(win.is_active)

    def trace_press(gesture, count, x, y):
        """Показывает реальную цель щелчка при расхождениях разметки GTK в Xvfb."""
        print("X11 press", x, y, win.pick(x, y, Gtk.PickFlags.DEFAULT), flush=True)

    trace = Gtk.GestureClick(button=1)
    trace.set_propagation_phase(Gtk.PropagationPhase.CAPTURE)
    trace.connect("pressed", trace_press)
    win.add_controller(trace)
    win.table.selection.connect("selection-changed", lambda *_: print("X11 selection", len(win.table.selected()), flush=True))
points = sorted(check_positions(win.table.view), key=lambda p: p[1])
for index, expected in ((0, 1), (1, 2), (0, 1), (1, 0)):
    x, y = points[index]
    if pointer:
        pointer.move(x, y)
    else:
        subprocess.run(
            [
                "xdotool",
                "mousemove",
                "--window",
                str(win.get_surface().get_xid()),
                str(x),
                str(y),
            ],
            check=True,
        )
    wait(
        lambda x=x, y=y: isinstance(
            win.pick(x, y, Gtk.PickFlags.DEFAULT).get_ancestor(Gtk.Stack).get_visible_child(),
            Gtk.CheckButton,
        )
    )
    if pointer:
        pointer.click()
    else:
        # После первого наведения GTK может ещё переразмечать колонки.
        frame = win.get_frame_clock()
        tick = frame.get_frame_counter()
        win.queue_draw()
        wait(lambda: frame.get_frame_counter() > tick)
        print("X11 target", x, y, win.pick(x, y, Gtk.PickFlags.DEFAULT), flush=True)
        subprocess.run(["xdotool", "mousedown", "1"], check=True)
        try:
            end = time.monotonic() + 0.1
            wait(lambda: time.monotonic() >= end)
        finally:
            subprocess.run(["xdotool", "mouseup", "1"], check=True)
        print("X11 checkbox", index, "selected", len(win.table.selected()), "expected", expected, flush=True)
    wait(lambda expected=expected: len(win.table.selected()) == expected, 3)
if pointer:
    with patch.object(Gio.AppInfo, "launch_default_for_uri") as launch:
        pointer.help_key()
        wait(lambda: launch.called, 3)
        page = base / "Help" / (language + ".html")
        assert launch.call_args.args[0] == page.as_uri() and page.is_file()
        print("PASS Wayland F1 opens packaged guide", flush=True)
print("PASS mouse checkbox multi-selection", flush=True)
win.open_entry(win.table.entries[0])
wait(lambda: win.prefix == "Photos/")
win.find()
win.whole.set_active(False)
win.search.set_text("*.txt size:>6 date:>=2020-01-01")
wait(lambda: not win.table.entries)
win.whole.set_active(True)
wait(lambda: len(win.table.entries) == 1)
assert win.table.entries[0].path == "Route.txt"
win.search.set_text("*/La?e.txt size:<=1KiB")
wait(lambda: win.table.entries and win.table.entries[0].path == "Photos/Lake.txt")
win.reset_title()
print("PASS mask, size, date and scope", flush=True)
win.travel(-1)
wait(lambda: win.prefix == "")
win.search.set_text("lake")
wait(lambda: len(win.table.entries) == 1)
assert win.table.entries[0].path == "Photos/Lake.txt"
win.table.selection.select_item(0, True)
win.locate_result()
wait(lambda: win.prefix == "Photos/" and win.table.selected())
assert win.table.selected()[0].path == "Photos/Lake.txt"
print("PASS reveal search result", flush=True)
win.up()
wait(lambda: len(win.table.entries) == 3)
win.table.selection.select_item(2, True)
win.inspector.peek.set_active(True)
wait(lambda: isinstance(win.inspector.content.get_last_child(), Gtk.ScrolledWindow))
text = win.inspector.content.get_last_child().get_child().get_buffer()
assert text.get_text(*text.get_bounds(), True) == "Кольсай"
print("PASS archive navigation, search, details and text preview", flush=True)
win.table.selection.select_item(0, False)
stream = Gio.MemoryOutputStream.new_resizable()
provider = file_provider(win, win.table.selected())
finished = []


def sent(obj, res, *_):
    finished.append(provider.write_mime_type_finish(res))


provider.write_mime_type_async("text/uri-list", stream, 0, None, sent, None)
wait(lambda: finished)
assert finished[0]
stream.close()
paths = [
    Path(Gio.File.new_for_uri(uri).get_path())
    for uri in stream.steal_as_bytes().get_data().decode().splitlines()
]
assert (paths[0] / "Lake.txt").read_text() == "Almaty" and paths[
    1
].read_text() == "Кольсай"
print("PASS file and directory URI export", flush=True)
win.batch.set_active(True)
draft = Draft(win, paths)
draft.present()
wait(lambda: draft.get_mapped())
assert draft.add(paths) and len(draft.paths) == 2
draft.remove(1)
assert list(draft.paths) == ["Photos"] and paths[1].is_file()
draft.close()
win.remember(False)
wait(lambda: win.clip is not None)
assert win.get_clipboard().get_content() is win.clip[0]
win.clip = None


def current_dialog():
    """Возвращает открытый модальный диалог проверяемого приложения."""
    return next(
        (d for d in Gtk.Window.list_toplevels() if d.get_visible() and d.get_modal()),
        None,
    )


def respond(key):
    """Закрывает тестовое окно после программного сигнала ответа Adwaita."""
    dlg = current_dialog()
    dlg.response(key)
    if dlg.get_visible():
        dlg.destroy()


win.paste_files()
wait(current_dialog)
current_dialog().get_extra_child().set_active(True)
respond("ConflictBoth")
wait(lambda: bool(win.pending) and not current_dialog(), 5)
assert {change["name"] for change in win.pending[0]} == {"Photos (2)", "Route (2).txt"}
win.undo()
previous = win.get_clipboard().get_content()
win.copy_path()
assert win.get_clipboard().get_content() is not previous
win.get_clipboard().set_content(None)
print("PASS draft and GTK clipboard import", flush=True)


data = archive.read_bytes()
for method, value in (
    ("SHA-256", hashlib.sha256(data).hexdigest()),
    ("SHA-512", hashlib.sha512(data).hexdigest()),
    ("MD5", hashlib.md5(data, usedforsecurity=False).hexdigest()),
    ("CRC32", f"{zlib.crc32(data):08x}"),
):
    win.digest(archive, method)
    wait(current_dialog)
    dlg = current_dialog()
    result = dlg.get_extra_child().get_last_child()
    field = result.get_prev_sibling()
    field.set_text(value.upper())
    assert result.get_text() == tr("Match")
    field.set_text("0")
    assert result.get_text() == tr("Mismatch")
    dlg.close()
    wait(lambda: not current_dialog())
app.center.clear_done()
print("PASS digest comparison (4 algorithms)", flush=True)
folder = root / "Compare"
folder.mkdir()
(folder / "Extra.txt").write_text("extra")
(folder / "Route.txt").write_text("changed")
updated = root / "Updated.zip"
win.compare(archive, folder)
wait(current_dialog)
review = current_dialog()
assert not review.accept.get_sensitive()
review.all.set_active(True)
assert review.selection.get_selection().get_size() == len(review.changes)
review.all.set_active(False)
for i, (_, name) in enumerate(review.changes):
    if name in ("Extra.txt", "Map.csv"):
        review.selection.select_item(i, False)
assert review.all.get_inconsistent()
exported = root / "comparison.json"
with patch("tools.choose", side_effect=lambda _w, _m, cb, **kw: cb([exported])):
    review.export.emit("clicked")
wait(exported.is_file)
report = json.loads(exported.read_text())
assert "Extra.txt" in report["Extra"] and "Map.csv" in report["Missing"]
assert "Route.txt" in report["Changed"]
assert review.selection.get_selection().get_size() == 2
print("PASS full JSON export preserves selective changes", flush=True)
with patch(
    "tools.choose",
    side_effect=lambda _owner, _mode, callback, **_kw: callback([updated]),
):
    review.accept.emit("clicked")
wait(lambda: not app.center.active())
assert archive.read_bytes() == data
with zipfile.ZipFile(updated) as z:
    assert z.read("Extra.txt") == b"extra" and "Map.csv" not in z.namelist()
    assert z.read("Route.txt").decode() == "Кольсай"
app.center.clear_done()
print("PASS selective ZIP update and source integrity", flush=True)


def rows_in(widget):
    """Находит строки параметров упаковки в иерархии Libadwaita."""
    if isinstance(widget, Adw.PreferencesRow):
        yield widget
        return
    child = widget.get_first_child()
    while child:
        yield from rows_in(child)
        child = child.get_next_sibling()


def check_volumes(ext):
    """Создаёт три тома через диалог, заменяя только системный выбор пути."""
    source = root / "Volume.bin"
    source.write_bytes(os.urandom(2300000))
    dest = root / ("Volume." + ext)
    create_dialog(win, [source])
    wait(current_dialog)
    dialog = current_dialog()
    controls = list(rows_in(dialog.get_extra_child()))
    picker = next(r for r in controls if r.get_title() == tr("Format"))
    picker.set_selected(FORMATS.index("cab"))
    assert next(r for r in controls if r.get_title() == tr("SkipEmpty")).get_visible()
    picker.set_selected(FORMATS.index(ext))
    next(r for r in controls if r.get_title().startswith(tr("VolumeSize"))).set_text(
        "1"
    )
    if ext == "7z":
        next(r for r in controls if r.get_title() == tr("SolidMode")).set_active(True)
    with patch(
        "dialogs.choose",
        side_effect=lambda _owner, _mode, callback, **_kw: callback([dest]),
    ):
        respond("ToolCreate")
    wait(lambda: not app.center.active())
    parts = sorted(root.glob(dest.name + ".*"))
    assert len(parts) == 3 and all(p.stat().st_size == 1048576 for p in parts[:2]), (
        app.center.jobs[0].error
    )
    assert list(extraction_targets(parts[::-1])) == [(parts[2], "Volume")]
    win.navigate(parts[1])
    wait(lambda: win.archive == parts[1] and win.rows)
    assert win.encoding.get_visible() == (ext == "zip")
    win.navigate(archive)
    wait(lambda: win.archive == archive and win.loading is None)
    output = root / ("unpacked-" + ext)
    app.center.start(
        "Extracting",
        "extract",
        parts[0],
        output,
        settings={"ZYL_ROOT": "UseArchiveName"},
    )
    wait(lambda: not app.center.active())
    assert not app.center.jobs[0].error, app.center.jobs[0].error
    assert next(output.rglob("Volume.bin")).read_bytes() == source.read_bytes()
    app.center.clear_done()
    print("PASS GTK split and extract", ext, flush=True)


check_volumes("zip")
check_volumes("7z")


def check_stream(ext):
    """Проверяет формат одиночного файла и обратную распаковку его данных."""
    src = root / "Note.txt"
    src.write_text("Алматы", encoding="utf8")
    target = root / ("Note.txt." + ext)
    create_dialog(win, [src])
    wait(current_dialog)
    dialog = current_dialog()
    fmt = next(
        r for r in rows_in(dialog.get_extra_child()) if r.get_title() == tr("Format")
    )
    fmt.set_selected((FORMATS + SINGLE).index(ext))

    def accept(_owner, _mode, callback, **kwargs):
        assert kwargs["name"] == target.name
        callback([target])

    with patch("dialogs.choose", side_effect=accept):
        respond("ToolCreate")
    wait(lambda: not app.center.active())
    assert target.is_file(), app.center.jobs[0].error
    dest = root / ("Restored-" + ext)
    app.center.start(
        "Extracting", "extract", target, dest, settings={"ZYL_ROOT": "UseArchiveName"}
    )
    wait(lambda: not app.center.active())
    assert not app.center.jobs[0].error, app.center.jobs[0].error
    assert next(dest.rglob("Note.txt")).read_bytes() == src.read_bytes()
    app.center.clear_done()
    print("PASS single stream", ext, flush=True)


for ext in SINGLE:
    check_stream(ext)
win.stage(
    [
        {"op": "rename", "name": "Route.txt", "target": "Travel.txt"},
        {"op": "folder", "name": "Data"},
    ]
)
win.commit()
wait(current_dialog)
current_dialog().accept.emit("clicked")
wait(lambda: not win.pending and win.loading is None)
with zipfile.ZipFile(archive) as z:
    assert z.read("Travel.txt").decode() == "Кольсай" and "Data/" in z.namelist()
print("PASS queued changes and archive reload", flush=True)
incoming = root / "Travel.txt"
incoming.write_text("Replacement")
for response in ("Cancel", "ConflictSkip", "ConflictReplace"):
    win.add_paths([incoming])
    wait(current_dialog)
    assert current_dialog().get_heading() == tr("ConflictCaption")
    respond(response)
    wait(lambda: not current_dialog())
    if response == "ConflictReplace":
        assert win.pending[0][0]["op"] == "replace"
        win.undo()
    assert not win.pending
win.add_paths([root])
wait(current_dialog)
assert current_dialog().get_body() == tr("ArchiveDestinationConflict")
current_dialog().close()
wait(lambda: not current_dialog())
assert not win.pending
print("PASS conflict choices and parent folder guard", flush=True)
index = next(i for i, e in enumerate(win.table.entries) if e.name == "Travel.txt")
win.table.selection.select_item(index, True)
win.remember(False)
win.paste_files()
assert win.pending[0][0]["target"] == "Travel (2).txt"
win.undo()
win.duplicate()
assert win.pending[0][0]["target"] == "Travel (2).txt"
win.commit()
wait(current_dialog)
current_dialog().accept.emit("clicked")
wait(lambda: not win.pending and win.loading is None)
with zipfile.ZipFile(archive) as z:
    assert z.read("Travel (2).txt") == z.read("Travel.txt")
index = next(i for i, e in enumerate(win.table.entries) if e.name == "Travel.txt")
win.table.selection.select_item(index, True)
win.remember(False)
win.paste_files()
assert win.pending[0][0]["target"] == "Travel (3).txt"
win.undo()
print("PASS numbered copy, paste and duplicate", flush=True)
win.remember(True)
win.navigate(archive, "Data/")
wait(lambda: win.prefix == "Data/" and not win.loading)
win.paste_files()
assert win.pending and win.clip is None
win.navigate(root)
wait(current_dialog)
respond("Save")
wait(lambda: current_dialog() and hasattr(current_dialog(), "accept"))
current_dialog().accept.emit("clicked")
wait(lambda: win.archive is None and win.directory == root and not win.loading)
with zipfile.ZipFile(archive) as z:
    assert (
        "Travel.txt" not in z.namelist()
        and z.read("Data/Travel.txt").decode() == "Кольсай"
    )
app.center.clear_done()
print("PASS cut, paste and save before navigation", flush=True)
win.navigate(archive)
wait(lambda: win.archive == archive and not win.loading)
win.batch.set_active(False)
win.stage([{"op": "folder", "name": "Immediate"}])
wait(lambda: not win.saving and not win.pending and not win.loading)
with zipfile.ZipFile(archive) as z:
    assert "Immediate/" in z.namelist()
app.center.clear_done()
print("PASS immediate archive edit", flush=True)


def check_import_conflicts():
    """Сверяет реальные результаты замены, объединения и нумерации в сохранённом ZIP."""
    photos = root / "Photos"
    photos.mkdir()
    (photos / "Station.txt").write_text("New")
    new_map = root / "Map.csv"
    new_map.write_text("new data")
    win.add_paths([photos, new_map])
    wait(current_dialog)
    current_dialog().get_extra_child().set_active(True)
    respond("ConflictReplace")
    wait(lambda: not win.saving and not win.loading and not win.pending)
    with zipfile.ZipFile(archive) as z:
        assert z.read("Photos/Station.txt") == b"New"
        assert z.read("Photos/Lake.txt") == b"Almaty"
        assert z.read("Map.csv") == b"new data"
    new_map.write_text("both")
    win.add_paths([new_map])
    wait(current_dialog)
    respond("ConflictBoth")
    wait(lambda: not win.saving and not win.loading and not win.pending)
    with zipfile.ZipFile(archive) as z:
        assert z.read("Map (2).csv") == b"both"
        assert z.read("Map.csv") == b"new data"
    print("PASS saved file replacement, folder merge and keep both", flush=True)


check_import_conflicts()
check_recovery(win, root, wait, current_dialog, respond)
outer = root / "Outer.zip"
with zipfile.ZipFile(outer, "w") as bundle:
    bundle.write(archive, "Docs/Inner.zip")
win.navigate(outer, "Docs/")
wait(lambda: win.archive == outer)
win.table.view.emit("activate", 0)
wait(lambda: win.archive is not None and win.archive.name == "Inner.zip")
assert win.display_path() == outer / "Docs/Inner.zip" and win.directory == root
win.up()
wait(lambda: win.archive == outer and win.prefix == "Docs/")
win.navigate(root)
wait(lambda: win.archive is None and not win.loading)
app.center.clear_done()
print("PASS nested archive, logical address and parent navigation", flush=True)
win.navigate(outer)
wait(lambda: win.archive == outer and not win.loading)
replacement = root / "Replacement.zip"
with zipfile.ZipFile(replacement, "w") as bundle:
    bundle.writestr("New.txt", "replace")
replacement.replace(outer)
wait(lambda: win.table.entries and win.table.entries[0].path == "New.txt")
win.batch.set_active(True)
win.stage([{"op": "folder", "name": "Unsaved"}])
outer.unlink()
wait(current_dialog)
assert win.pending and win.archive == outer
respond("Close")
win.navigate(root)
wait(current_dialog)
respond("DiscardEdits")
wait(lambda: win.archive is None and not win.loading)
print("PASS external replacement and unsaved edits after removal", flush=True)
source = root / "Frames.bin"
source.write_bytes(os.urandom(24 * 1024 * 1024))
example = root / "Concurrent.zip"
with zipfile.ZipFile(example, "w", zipfile.ZIP_DEFLATED) as z:
    z.write(source, source.name)
win.reload()
wait(lambda: not win.loading)
index = next(i for i, e in enumerate(win.table.entries) if e.name == example.name)
win.table.selection.select_item(index, True)
result = root / "Parallel.zip"
output = root / "Parallel"
output.mkdir()
options["ZYL_ROOT"] = "UseArchiveName"
ticks = []


def heartbeat():
    """Проверяет обработку событий интерфейса во время работы кодека."""
    ticks.append(len(app.center.active()))
    return bool(ticks[-1])


GLib.timeout_add(10, heartbeat)
app.pack([source], result, settings={"ZYL_LEVEL": "9", "ZYL_PACK_THREADS": "1"})
packing = app.center.active()[0]
with patch(
    "actions.choose",
    side_effect=lambda _owner, _mode, callback, **_kw: callback([output]),
):
    win.extract()
assert len(app.center.active()) == 2
# Удерживаем настоящее задание на паузе, чтобы завершение на быстром SSD
# не опередило отрисовку папки и не сделало проверку зависимой от скорости диска.
wait(lambda: packing.proc is not None)
packing.send("PAUSE")
wait(lambda: packing.paused)
win.navigate(folder)
wait(lambda: win.directory == folder and not win.loading)
assert packing in app.center.active()
packing.send("RESUME")
wait(lambda: bool(ticks) and ticks[-1] == 0)
assert len(ticks) > 2 and not any(j.error for j in app.center.jobs)
with zipfile.ZipFile(result) as z:
    assert z.read(source.name) == source.read_bytes()
assert next(output.rglob(source.name)).read_bytes() == source.read_bytes()
assert win.directory == folder
app.center.clear_done()
print(
    "PASS concurrent GTK pack + extract, navigation, data and events",
    len(ticks),
    flush=True,
)
target = root / "Cancelled.zip"
job = app.center.start(
    "Compression", "pack", source, target, settings={"ZYL_LEVEL": "9"}
)
wait(lambda: job.proc is not None)
if not job.paused:
    job.send("PAUSE")
wait(lambda: job.paused)
app.center.clear_done()
assert app.center.jobs == [job]
job.send("RESUME")
wait(lambda: not job.paused)
job.cancel()
wait(lambda: job.finished)
assert not target.exists() and job.cancelled
app.center.clear_done()
assert not app.center.jobs
print("PASS pause, resume, cancel and clear only completed", flush=True)
closing_archive = root / "Closing.zip"
app.pack([source], closing_archive)
closing_job = app.center.active()[0]
win.close()
wait(lambda: app.workspace is None)
wait(lambda: closing_job.finished and app.center.panel is None)
with zipfile.ZipFile(closing_archive) as z:
    assert z.read(source.name) == source.read_bytes()
print("PASS pack survives closing workspace and panel exits", flush=True)
broken = root / "Broken.zip"
broken.write_bytes(b"invalid ZIP")
job = app.center.start("Extracting", "extract", broken, root / "Broken")
wait(lambda: job.finished and app.center.prompts)
assert job.error
error_window = next(
    w for w in Gtk.Window.list_toplevels() if w.get_visible() and w.get_modal()
)
error_window.close()
wait(lambda: app.center.panel is None)
print("PASS corrupt archive and quick panel shutdown", flush=True)
app.storage.cleanup()
work.cleanup()
if pointer:
    pointer.close()
