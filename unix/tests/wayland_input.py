"""Управляет тестовым указателем в отдельном виртуальном сеансе Mutter.

Используется GTK-тестом только в изолированном композиторе с одной поверхностью
Zyl. В обычном пользовательском сеансе не открывает канал управления.
"""

import os
import time
from pathlib import Path

from gi.repository import Gio, GLib


class WaylandPointer:
    """Отправляет движения и нажатия через собственную шину тестового GNOME."""

    def __init__(self, window, wait):
        runtime = Path(os.environ["XDG_RUNTIME_DIR"]).resolve()
        if (
            runtime.parent.parent != Path("build").resolve()
            or not runtime.parent.name.startswith("wayland-")
            or runtime.name != "runtime"
            or os.environ.get("WAYLAND_DISPLAY") != "zyl-guide"
            or not os.environ.get("DBUS_SESSION_BUS_ADDRESS", "").startswith(
                "unix:path=/tmp/"
            )
        ):
            raise RuntimeError("Expected isolated test compositor")
        self.window = window
        self.wait = wait
        self.bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
        self.name = "org.gnome.Mutter.RemoteDesktop"
        self.path = "/org/gnome/Mutter/RemoteDesktop"
        self.interface = self.name
        self.path = self._call("CreateSession").unpack()[0]
        self.interface += ".Session"
        self._call("Start")
        self.device = window.get_display().get_default_seat().get_pointer()
        self.surface = window.get_surface()
        window.maximize()
        wait(lambda: window.is_maximized() and window.get_width() > 1400, 4)
        self._settle()
        self._move(3000, 3000)
        self._settle()
        self._move(-760, -480)
        self._settle()
        if not self.surface.get_device_position(self.device)[0]:
            for code in (42, 1):
                for pressed in (True, False):
                    self._call(
                        "NotifyKeyboardKeycode", GLib.Variant("(ub)", (code, pressed))
                    )
                self._settle()
            self._settle()
            self._move(12, 12)
        # При медленном запуске обзор GNOME закрывается дольше одного кадра.
        for _ in range(25):
            if self.surface.get_device_position(self.device)[0]:
                return
            self._move(1, 1)
            self._settle()
        raise TimeoutError("Wayland surface did not receive pointer focus")

    def _call(self, method, params=None):
        return self.bus.call_sync(
            self.name, self.path, self.interface, method, params, None, 0, 3000, None
        )

    def _settle(self):
        # Дожидаемся кадра Mutter, чтобы не отправить поправку к старым координатам.
        limit = time.monotonic() + 0.12
        self.wait(lambda: time.monotonic() > limit)

    def _move(self, dx, dy):
        self._call("NotifyPointerMotionRelative", GLib.Variant("(dd)", (dx, dy)))

    def move(self, x, y):
        """Корректирует позицию относительно области GTK с учётом тени окна."""

        def arrived():
            inside, px, py, _ = self.surface.get_device_position(self.device)
            if not inside:
                return False
            dx, dy = x - px, y - py
            if abs(dx) < 2 and abs(dy) < 2:
                return True
            self._move(dx, dy)
            self._settle()
            return False

        self.wait(arrived, 4)
        self._settle()

    def click(self):
        """Нажимает и отпускает основную кнопку мыши в виртуальном сеансе."""
        for pressed in (True, False):
            self._call("NotifyPointerButton", GLib.Variant("(ib)", (272, pressed)))

    def help_key(self):
        """Передаёт F1 сфокусированному окну через тестовую клавиатуру Mutter."""
        # Первое событие подключает виртуальную клавиатуру к месту пользователя.
        # Прежде чем посылать F1, дожидаемся фокуса окна.
        key_left_shift = 42
        for pressed in (True, False):
            self._call(
                "NotifyKeyboardKeycode", GLib.Variant("(ub)", (key_left_shift, pressed))
            )
        self._settle()
        self.wait(self.window.is_active, 3)
        key_f1 = 59  # KEY_F1 в кодах событий ядра Linux.
        for pressed in (True, False):
            self._call("NotifyKeyboardKeycode", GLib.Variant("(ub)", (key_f1, pressed)))

    def close(self):
        """Освобождает указатель и сеанс после проверки."""
        self._call("Stop")
