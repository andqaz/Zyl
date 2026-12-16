"""Плавающая панель и история операций одной сессии Zyl."""

import re
import time
from datetime import datetime
from pathlib import Path

from common import Adw, GLib, Gtk, ask, box, button, clear, label, message, scroll, tr
from jobs import Job, background


def clock(seconds):
    """Форматирует целые секунды в минуты и секунды."""
    return f"{seconds // 60:02}:{seconds % 60:02}"


class Center:
    """Общий список независимых заданий, который живёт дольше главного окна."""

    # Каждый кодек сам использует несколько потоков и собственный словарь.
    MAX_RUNNING = 2

    def __init__(self, app):
        self.app = app
        self.jobs = []
        self.waiting = {}
        self.running = set()
        self.views = []
        self.panel = None
        self.timer = 0
        self.prompts = 0

    def close_idle_panel(self):
        """Закрывает окно быстрых действий после ответа на последний диалог."""
        if self.active() or self.prompts or not self.panel:
            return
        self.panel.destroy()
        self.panel = None
        self.views = [v for v in self.views if not v[0]]

    def prompt(self, title, body, choices, callback, extra=None):
        """Удерживает родительское окно до ответа, включая повтор ввода пароля."""
        self.prompts += 1

        def respond(key):
            try:
                callback(key)
            finally:
                self.prompts -= 1
                GLib.idle_add(self.close_idle_panel)

        ask(self.app.workspace or self.panel, title, body, choices, respond, extra)

    def active(self):
        return [j for j in self.jobs if not j.finished]

    def choose_destination(self, mode, args, retry):
        """Удерживает окно до закрытия выбора папки и сохраняет имя и формат результата."""
        self.prompts += 1
        picker = Gtk.FileDialog(title=tr("PickFolder"))

        def chosen(dialog, result):
            try:
                path = dialog.select_folder_finish(result).get_path()
                if not path:
                    self.prompt("Error", tr("Invalid"), ["Close"], lambda _: None)
                    return
                folder = Path(path)
                target = folder if mode == "selection" else folder / Path(args[1]).name
                retry(args[0], target, *args[2:])
            except GLib.Error as error:
                if error.code != Gtk.DialogError.DISMISSED:
                    self.prompt("Error", error.message, ["Close"], lambda _: None)
            finally:
                self.prompts -= 1
                self.close_idle_panel()

        picker.select_folder(self.app.workspace or self.panel, None, chosen)

    def trigger(self):
        """Создаёт меню истории операций в заголовке окна."""
        self.popup = Gtk.Popover()
        self.popup.set_child(self.body(False))
        self.indicator = Gtk.MenuButton(
            icon_name="view-list-symbolic",
            popover=self.popup,
            tooltip_text=tr("Operations"),
        )
        return self.indicator

    def show(self):
        if not self.panel:
            self.panel = Adw.ApplicationWindow(
                application=self.app,
                title=tr("Operations"),
                default_width=420,
                default_height=342,
            )
            frame = Adw.ToolbarView()
            bar = Adw.HeaderBar()
            bar.set_title_widget(
                Adw.WindowTitle(title=tr("Operations"), subtitle="Zyl")
            )
            frame.add_top_bar(bar)
            frame.set_content(self.body(True))
            self.panel.set_content(frame)
            self.panel.connect("close-request", self.hide)
        self.panel.present()

    def hide(self, *_):
        if not self.active():
            self.panel = None
            self.views = [v for v in self.views if not v[0]]
            return False
        self.panel.set_visible(False)
        return True

    def body(self, floating):
        pane = box(True, 8, 16 if floating else 12)
        pane.set_size_request(362, 180 if floating else 308)
        if not floating:
            row = box()
            row.append(label(tr("Operations"), "heading", hexpand=True))
            row.append(button("window-new-symbolic", "ShowPanel", self.show))
            row.append(
                button("edit-clear-all-symbolic", "ClearFinished", self.clear_done)
            )
            pane.append(row)
        items = box(True, 12)
        pane.append(scroll(items))
        self.views = [v for v in self.views if v[0] != floating]
        self.views.append((floating, items, {}))
        self.rebuild()
        return pane

    def clear_done(self):
        """Сохраняет все активные операции, в том числе приостановленные."""
        self.jobs = self.active()
        self.rebuild()

    def dismiss(self, job):
        if job.finished and job in self.jobs:
            self.jobs.remove(job)
            self.rebuild()

    def rebuild(self):
        if self.app.workspace and hasattr(self, "indicator"):
            count = len(self.active())
            if count:
                self.indicator.add_css_class("suggested-action")
            else:
                self.indicator.remove_css_class("suggested-action")
            self.indicator.set_tooltip_text(
                tr("Operations") + (f" ({count})" if count else "")
            )
        for floating, items, cards in self.views:
            clear(items)
            cards.clear()
            for job in self.jobs:
                if floating and job.finished:
                    continue
                card = box(True, 8, 12)
                surface = box(True, 0)
                surface.add_css_class("card")
                surface.append(card)
                top = box(gap=12)
                from catalog import Entry

                icon = Gtk.Image(pixel_size=36)
                Entry(job.name, job.name, False).paint(icon)
                top.append(icon)
                text = box(True, 1)
                text.set_hexpand(True)
                text.append(label(job.name, "heading", tooltip_text=job.name))
                state = label("", "caption")
                text.append(state)
                top.append(text)
                pattern = (
                    "%H:%M" if job.time.date() == datetime.now().date() else "%x %H:%M"
                )
                stamp = Gtk.Label(label=job.time.strftime(pattern))
                stamp.add_css_class("caption")
                stamp.add_css_class("dim-label")
                top.append(stamp)
                if job.finished:
                    top.append(
                        button(
                            "window-close-symbolic",
                            "DismissOperation",
                            lambda j=job: self.dismiss(j),
                        )
                    )
                card.append(top)
                progress = Gtk.ProgressBar()
                progress.set_visible(not job.finished)
                card.append(progress)
                row = box()
                elapsed = label("", "caption", hexpand=True)
                row.append(elapsed)
                percent = Gtk.Label()
                percent.add_css_class("caption-heading")
                row.append(percent)
                pause = button(
                    "media-playback-pause-symbolic",
                    "Pause",
                    lambda j=job: j.send("RESUME" if j.paused else "PAUSE"),
                )
                if not job.finished:
                    row.append(pause)
                    row.append(
                        button(
                            "process-stop-symbolic",
                            "HintCancelOne",
                            lambda j=job: self.cancel(j),
                        )
                    )
                elif job.error:
                    row.append(
                        button(
                            "dialog-information-symbolic",
                            "Error",
                            lambda j=job: message(
                                self.app.workspace or self.panel, "Error", j.error
                            ),
                        )
                    )
                card.append(row)
                items.append(surface)
                cards[job] = (state, progress, elapsed, percent, pause)
            if not cards:
                items.append(
                    Adw.StatusPage(
                        title=tr("NoOperations"), icon_name="folder-symbolic"
                    )
                )
        self.paint()

    def paint(self):
        """Обновляет индикаторы на основном потоке GTK."""
        for _, _, cards in self.views:
            for j, (state, bar, elapsed, percent, pause) in cards.items():
                status = (
                    "Cancelled"
                    if j.cancelled
                    else "Error"
                    if j.error
                    else "Done"
                    if j.finished
                    else "Queued"
                    if j in self.waiting
                    else "Paused"
                    if j.paused
                    else "Finishing"
                    if j.final
                    else ""
                )
                state.set_text(tr(j.title) + (" · " + tr(status) if status else ""))
                if j in self.waiting:
                    pause.set_sensitive(False)
                    bar.set_fraction(0)
                    continue
                seconds = j.seconds()
                info = tr("Spent") + " " + clock(seconds)
                if j.percent >= 0:
                    bar.set_fraction(j.percent / 100)
                    if seconds and 0 < j.percent < 100 and not j.finished:
                        info += (
                            "  ·  "
                            + tr("Left")
                            + " "
                            + clock(max(1, seconds * (100 - j.percent) // j.percent))
                        )
                    percent.set_text(f"{j.percent}%")
                else:
                    bar.pulse()
                elapsed.set_text(info)
                elapsed.set_tooltip_text(info)
                pause.set_sensitive(not j.final and not j.cancelled)
                pause.set_icon_name(
                    "media-playback-start-symbolic"
                    if j.paused
                    else "media-playback-pause-symbolic"
                )
                pause.set_tooltip_text(tr("Resume" if j.paused else "Pause"))
        return bool(self.active())

    def confirm_links(self, job, count):
        """До переноса из временной папки согласовывает пропуск системных ссылок."""
        if job.finished or job.cancelled:
            return

        def respond(key):
            if key == "ConflictSkip":
                job.send(key)
            else:
                job.cancel()

        self.prompt(
            "SkipExternalLinks",
            f"{job.name}\n{tr('AbsoluteLinks')} · {count}",
            ["Cancel", "ConflictSkip"],
            respond,
        )

    def conflict(self, job, name):
        if job.finished or job.cancelled:
            return
        apply = Gtk.CheckButton(label=tr("ConflictAll"))

        def response(key):
            if key == "Cancel":
                job.cancel()
            else:
                job.send(key + (" ALL" if apply.get_active() else ""))

        ask(
            self.app.workspace or self.panel,
            "ConflictCaption",
            name,
            ["Cancel", "ConflictSkip", "ConflictBoth", "ConflictReplace"],
            response,
            apply,
            "ConflictReplace",
        )

    def cancel(self, job):
        """Снимает ожидающую операцию сразу, без создания процесса архиватора."""
        job.cancel()
        if job in self.waiting:
            finish = self.waiting.pop(job)
            job.secret = ""
            job.started = time.monotonic()
            finish(None, None)

    def dispatch(self):
        """Запускает задачи в порядке добавления, независимо от сортировки карточек."""
        while self.waiting and len(self.running) < self.MAX_RUNNING:
            job = next(iter(self.waiting))
            finish = self.waiting.pop(job)
            job.started = time.monotonic()
            if job.cancelled:
                finish(None, None)
                continue
            self.running.add(job)
            background(
                lambda current=job: current.run(self.conflict, self.confirm_links),
                finish,
            )

    def start(
        self, title, mode, *args, secret="", settings=None, done=None, finished=None
    ):
        """Запускает задачу и удерживает приложение до завершения уборки ядром."""
        job = Job(mode, *args, secret=secret, settings=settings)
        job.title = title
        job.time = datetime.now()
        job.name = Path(args[1] if mode in ("pack", "pack-list") else args[0]).name
        self.jobs.insert(0, job)
        self.jobs = [j for i, j in enumerate(self.jobs) if i < 25 or not j.finished]
        self.app.hold()
        if not self.app.workspace:
            self.show()
        elif self.app.workspace.is_active():
            # На Wayland попытка захватить ввод всплывающим меню фонового окна
            # мешает следующему переносу. Об активных задачах сообщает кнопка.
            self.popup.popup()
        if not self.timer:
            self.timer = GLib.timeout_add(180, self.paint)

        def finish(data, error):
            self.running.discard(job)
            if finished:
                finished()
            job.elapsed = job.seconds()
            job.finished = True
            self.jobs = [j for i, j in enumerate(self.jobs) if i < 25 or not j.finished]
            job.error = "" if job.cancelled or not error else str(error)
            if not error and not job.cancelled:
                job.percent = 100
            self.rebuild()
            if not self.active() and self.timer:
                GLib.source_remove(self.timer)
                self.timer = 0
            try:
                if job.error.startswith("ZYL_DESTINATION_DENIED "):
                    self.choose_destination(
                        mode,
                        args,
                        lambda *new_args: self.start(
                            title,
                            mode,
                            *new_args,
                            secret=secret,
                            settings=settings,
                            done=done,
                        ),
                    )
                elif job.error and any(
                    x in job.error.lower() for x in ("password", "encrypted", "парол")
                ):
                    field = Gtk.PasswordEntry(show_peek_icon=True)
                    self.prompt(
                        "Pass",
                        job.name,
                        ["Cancel", "Unlock"],
                        lambda key: (
                            self.start(
                                title,
                                mode,
                                *args,
                                secret=field.get_text(),
                                settings=settings,
                                done=done,
                            )
                            if key == "Unlock"
                            else None
                        ),
                        field,
                    )
                elif (
                    mode == "test"
                    and self.app.workspace
                    and Path(args[0]).suffix.lower() == ".zip"
                    and Path(args[0]) not in self.app.parents
                    and any(
                        cause in job.error
                        for cause in (
                            "Unexpected end of archive",
                            "CRC Failed",
                            "Headers Error",
                        )
                    )
                ):
                    self.prompt(
                        "RepairZip",
                        Path(args[0]).name + "\n" + tr("OfferRepair"),
                        ["Cancel", "RepairZip"],
                        lambda key: (
                            self.app.workspace.repair_zip(Path(args[0]))
                            if key == "RepairZip" and self.app.workspace
                            else None
                        ),
                    )
                elif job.error:
                    self.prompt("Error", job.error[:1500], ["Close"], lambda _: None)
                elif mode == "repair" and not job.cancelled:
                    counts = re.search(r"RECOVERED (\d+) SKIPPED (\d+)", data)
                    summary = str(args[1])
                    if counts:
                        summary = (
                            tr("RepairCount")
                            + counts[1]
                            + "\n"
                            + tr("RepairSkipped")
                            + counts[2]
                            + "\n\n"
                            + summary
                        )
                    self.prompt("RepairZip", summary, ["Close"], lambda _: None)
                    if done:
                        done(data)
                elif not job.cancelled and done:
                    done(data)
            finally:
                self.dispatch()
                self.close_idle_panel()
                self.app.release()

        self.waiting[job] = finish
        self.dispatch()
        self.rebuild()
        return job
