"""Проверяет диалоги GTK через реальные задачи и сообщения desktop-job.

Использует профиль и цикл событий теста рабочей области. Выбор пути подменён
контролируемой папкой внутри build. Пароли принадлежат только тестовому набору.
"""

import stat
import zipfile
from unittest.mock import patch


def check_links(center, root, wait, dialog, respond):
    """Проверяет отмену и пропуск системных ссылок до публикации данных."""
    from common import tr

    source = root / "Links.zip"
    with zipfile.ZipFile(source, "w") as archive:
        archive.writestr("File.txt", "OK")
        for name, target in (
            ("profile/lock", "127.0.1.1:+65287"),
            ("absolute", "/usr/bin/example"),
            ("relative", "File.txt"),
        ):
            link = zipfile.ZipInfo(name)
            link.create_system = 3
            link.external_attr = (stat.S_IFLNK | 0o777) << 16
            archive.writestr(link, target)

    for answer in ("Cancel", "ConflictSkip"):
        dest = root / ("links-" + answer)
        center.start(
            "Extracting",
            "extract",
            source,
            dest,
            settings={"ZYL_ROOT": "UseArchiveName"},
        )
        wait(dialog)
        assert dialog().get_heading() == tr("SkipExternalLinks"), dialog().get_body()
        assert dialog().get_body().endswith(" · 2") and not dest.exists()
        respond(answer)
        wait(lambda: not center.active())
        if answer == "Cancel":
            assert not dest.exists() and center.jobs[0].cancelled
        else:
            assert (dest / "File.txt").read_text() == "OK"
            assert not (dest / "absolute").is_symlink()
            assert not (dest / "profile/lock").is_symlink()
            relative = dest / "relative"
            assert relative.is_symlink() and str(relative.readlink()) == "File.txt"
            relative.unlink()
    print("PASS cancel and skip unsupported links, keep relative link", flush=True)


def check_recovery(win, root, wait, dialog, respond):
    """Проверяет ремонт ZIP, повтор пароля и смену недоступной папки."""
    from common import Gio, tr

    center = win.app.center
    check_links(center, root, wait, dialog, respond)
    broken = root / "Lost-index.zip"
    fixed = root / "Recovered.zip"
    with zipfile.ZipFile(broken, "w") as z:
        z.writestr("Original.txt", "OK")
    broken.write_bytes(broken.read_bytes()[:-22])
    original = broken.read_bytes()
    center.start("TestArchive", "test", broken)
    wait(dialog)
    assert dialog().get_heading() == tr("RepairZip"), dialog().get_body()
    respond("Cancel")
    wait(lambda: not dialog())
    assert not fixed.exists() and broken.read_bytes() == original
    print("PASS verify damaged ZIP offers recovery", flush=True)
    win.navigate(broken)
    wait(dialog)
    assert dialog().get_heading() == tr("RepairZip")
    with patch(
        "tools.choose", side_effect=lambda _w, _mode, callback, **_kw: callback([fixed])
    ):
        respond("RepairZip")
    wait(dialog)
    assert tr("RepairCount") + "1" in dialog().get_body(), dialog().get_body()
    assert tr("RepairSkipped") + "0" in dialog().get_body()
    respond("Close")
    assert broken.read_bytes() == original
    with zipfile.ZipFile(fixed) as z:
        assert z.read("Original.txt") == b"OK"
    print("PASS repair offer, recovered ZIP and counts", flush=True)
    locked = root / "Denied"
    locked.mkdir(mode=0o555)
    restored = root / "Retry"
    restored.mkdir()
    payload = root / "Original.txt"
    payload.write_bytes(b"data")
    secret = "Sample97"
    dest = restored / "Private.zip"
    try:
        with patch("center.Gtk.FileDialog") as picker:
            picker.return_value.select_folder_finish.return_value = (
                Gio.File.new_for_path(str(restored))
            )
            win.app.pack([payload], locked / dest.name, password=secret)
            wait(lambda: picker.return_value.select_folder.called)
            assert not list(locked.iterdir())
            callback = picker.return_value.select_folder.call_args.args[-1]
            callback(picker.return_value, None)
            wait(lambda: dest.exists() and not center.active())
    finally:
        locked.chmod(0o755)
    with zipfile.ZipFile(dest) as z:
        assert z.getinfo(payload.name).flag_bits & 1
    print("PASS write denied and encrypted retry", flush=True)
    output = root / "Restored-secret"
    center.start(
        "Extracting", "extract", dest, output, settings={"ZYL_ROOT": "UseArchiveName"}
    )
    for answer in ("incorrect", secret):
        wait(dialog)
        assert dialog().get_heading() == tr("Pass"), dialog().get_body()
        dialog().get_extra_child().set_text(answer)
        respond("Unlock")
    wait(lambda: not center.active())
    assert (output / payload.name).read_bytes() == payload.read_bytes()
    center.clear_done()
    print("PASS password retry and protected extraction", flush=True)
