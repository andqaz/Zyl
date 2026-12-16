"""Фоновые задания desktop-job. Секреты передаются только через stdin, отмена закрывает канал."""

import json
import os
import re
import subprocess
import tempfile
import threading
import time
from pathlib import Path

from common import CORE, GLib, options


def background(work, done):
    """Выполняет загрузку вне потока GTK, возвращая результат и исключение в GLib."""

    def run():
        try:
            result = work()
        except Exception as error:  # noqa: BLE001 — граница фонового потока, ошибка возвращается окну
            GLib.idle_add(done, None, error)
        else:
            GLib.idle_add(done, result, None)

    threading.Thread(target=run, daemon=True).start()


def records(stream, mode):
    """7zz перерисовывает прогресс символами BS и иногда оставляет его перед ответом паузы."""
    if mode in ("compare", "hash", "audit", "update-info"):
        yield from stream
        return
    pending = b""
    while chunk := stream.read1(65536):
        parts = re.split(rb"[\x08\r\n]+", pending + chunk)
        pending = parts.pop()
        for part in parts:
            if not part.strip():
                continue
            status = re.search(rb"ZYL_STATE (?:PAUSE|RESUME|ERROR|FINAL)$", part)
            if status and status.start():
                yield part[: status.start()]
                part = part[status.start() :]
            yield part
    if pending:
        yield pending


class Job:
    """Управляет жизненным циклом отдельного процесса Zyl и его протоколом."""

    def __init__(self, mode, *args, secret="", settings=None):
        self.mode, self.args, self.secret = mode, args, secret
        self.env = dict(os.environ, ZYL_GTK4="1", ZYL_APPKIT_CATALOG="1")
        self.env.update({k: v for k, v in options.items() if k.startswith("ZYL_")})
        self.env.update(settings or {})
        self.proc = None
        self.percent = -1
        self.started = time.monotonic()
        self.paused = self.cancelled = self.finished = self.final = False
        self.elapsed = 0
        self.error = ""
        self.pause_time = None
        self.lock = threading.Lock()

    def send(self, text):
        """Передаёт ответ или команду управления активному процессу."""
        with self.lock:
            if self.proc and not self.proc.stdin.closed:
                try:
                    self.proc.stdin.write((text + "\n").encode())
                    self.proc.stdin.flush()
                except BrokenPipeError:
                    return

    def cancel(self):
        """Останавливает группу кодека через протокол родительского процесса."""
        with self.lock:
            self.cancelled = True
            if self.proc and not self.proc.stdin.closed:
                try:
                    self.proc.stdin.close()
                except BrokenPipeError:
                    return

    def seconds(self):
        """Считает время без пауз."""
        return (
            self.elapsed
            if self.finished
            else int((self.pause_time or time.monotonic()) - self.started)
        )

    def run(self, conflict=None, skipped_links=None):
        """Блокирует только рабочий поток до завершения и очистки ядром."""
        if len(self.secret.encode()) > 4000 or any(c in self.secret for c in "\r\n"):
            raise ValueError("Invalid password")
        with (
            tempfile.TemporaryDirectory(prefix="zyl-job-") as folder,
            tempfile.TemporaryFile() as errors,
        ):
            args = []
            for arg in self.args:
                if isinstance(arg, list):
                    path = Path(folder) / "plan.json"
                    path.write_text(json.dumps(arg), encoding="utf8")
                    arg = path
                args.append(arg)
            if skipped_links and self.mode == "extract":
                self.env["ZYL_REPORT_LINKS"] = "1"
            with subprocess.Popen(
                [CORE, "desktop-job", self.mode, *args],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=errors,
                env=self.env,
            ) as proc:
                with self.lock:
                    if self.cancelled:
                        proc.stdin.close()
                    else:
                        proc.stdin.write((self.secret + "\n").encode())
                        proc.stdin.flush()
                    self.secret = ""
                    self.proc = proc
                output = []
                try:
                    if self.mode == "catalog":
                        output.append(proc.stdout.read())
                    else:
                        for raw in records(proc.stdout, self.mode):
                            line = raw.decode(errors="replace").strip()
                            if re.fullmatch(r"ZYL_LINKS [1-9][0-9]*", line):
                                if skipped_links:
                                    GLib.idle_add(skipped_links, self, int(line[10:]))
                                else:
                                    self.cancel()
                            elif line.startswith("CONFLICT "):
                                if conflict:
                                    GLib.idle_add(conflict, self, line[9:])
                                else:
                                    self.cancel()
                            elif line.startswith("ZYL_STATE "):
                                state = line.split()[-1]
                                self.final = state == "FINAL"
                                if state == "PAUSE":
                                    self.pause_time = time.monotonic()
                                    self.paused = True
                                if state == "RESUME" and self.pause_time:
                                    self.started += time.monotonic() - self.pause_time
                                    self.pause_time = None
                                    self.paused = False
                            elif line.startswith("PROGRESS ") or re.match(
                                r"^\d+%", line
                            ):
                                for value in re.findall(
                                    r"(?:PROGRESS )(\d+)|(\d+)%", line
                                ):
                                    self.percent = min(100, int(value[0] or value[1]))
                            elif self.mode in (
                                "compare",
                                "hash",
                                "audit",
                                "update-info",
                                "repair",
                            ):
                                output.append(raw)
                    code = proc.wait()
                finally:
                    if proc.poll() is None:
                        self.cancel()
                if code:
                    errors.seek(0)
                    raise RuntimeError(
                        errors.read(65536).decode(errors="replace").strip() or str(code)
                    )
                data = b"".join(output)
                return (
                    json.loads(data)
                    if self.mode == "catalog"
                    else data.decode(errors="replace")
                )
