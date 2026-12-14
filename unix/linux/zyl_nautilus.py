"""Adds optional Zyl commands to Nautilus. The .deb owns this file and removes it on uninstall."""

import configparser
import os
import re
import subprocess

from gi.repository import GLib, GObject, Nautilus


class ZylActions(GObject.GObject, Nautilus.MenuProvider):
    """Builds the menu from the local selection and the user's desktop preference."""

    def get_file_items(self, *args):
        files = args[-1]
        paths = [item.get_location().get_path() for item in files]
        if not paths or not all(paths):
            return []
        prefs = configparser.ConfigParser(interpolation=None)
        prefs.read(os.path.join(GLib.get_user_config_dir(), "zyl", "desktop.ini"))
        if prefs.get("Desktop", "ZYL_MENU", fallback="Enabled") != "Enabled":
            return []
        lang = prefs.get("Desktop", "ZYL_LANGUAGE", fallback="System")
        if lang == "System":
            lang = re.split(r"[-_.@]", GLib.get_language_names()[0], maxsplit=1)[0]
        labels = {
            "ru": ["Посмотреть в Zyl", "Извлечь с Zyl", "Сжать в Zyl"],
            "kk": ["Zyl арқылы қарау", "Zyl арқылы шығару", "Zyl арқылы сығу"],
            "en": ["View in Zyl", "Extract with Zyl", "Compress with Zyl"],
        }.get(lang, ["View in Zyl", "Extract with Zyl", "Compress with Zyl"])
        archives = all(
            not f.is_directory() and p.lower().endswith(('.zip', '.7z', '.rar', '.cab', '.iso', '.img', '.wim', '.dmg', '.tar', '.gz', '.gzip', '.xz', '.zst', '.bz2', '.lz4', '.tgz', '.txz', '.tbz', '.tbz2'))
            for f, p in zip(files, paths)
        )
        choices = [2]
        if archives:
            choices = ([0] if len(paths) == 1 else []) + [1, 2]
        result = []
        for i in choices:
            action = ["view", "extract", "pack"][i]
            if prefs.get("Desktop", "ZYL_MENU_" + action.upper(), fallback="Enabled") != "Enabled":
                continue
            item = Nautilus.MenuItem(name="Zyl::" + action, label=labels[i], icon="zyl")
            item.connect("activate", self._launch, action, paths)
            result.append(item)
        return result

    @staticmethod
    def _launch(item, action, paths):
        subprocess.Popen(["/usr/bin/zyl-viewer", "--" + action, *paths], close_fds=True)
