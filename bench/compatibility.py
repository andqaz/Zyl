"""Сквозные проверки CLI с Unicode, историческими кодировками ZIP и паролями обоих форматов."""
from pathlib import Path
import subprocess
import tempfile
import zipfile


def main():
    """Проверяет вывод выбранного файла, отказ с неверным паролем и защиту от перезаписи."""
    exe = Path("build/zyl.exe").resolve()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        source = root / "input"
        source.mkdir()
        name = "Қазақша 日本語 😀.txt"
        content = bytes(range(256)) * 123
        (source / name).write_bytes(content)
        for fmt in ("zip", "7z"):
            for encrypted in (False, True):
                archive = root / f"test-{encrypted}.{fmt}"
                pack = [exe, "pack"] + (["-password"] if encrypted else []) + [source, archive]
                subprocess.run(pack, input=b"Fixture123\nFixture123\n", check=True, capture_output=True)
                data = subprocess.run([exe, "read", archive, name], input=b"Fixture123\n",
                                      check=True, capture_output=True)
                if data.stdout != content:
                    raise ValueError("Повреждён вывод read")
                if encrypted and subprocess.run([exe, "read", archive, name], input=b"wrong\n",
                                                capture_output=True).returncode == 0:
                    raise ValueError("Принят неверный пароль")
                original = archive.read_bytes()
                if subprocess.run(pack, capture_output=True).returncode == 0 or archive.read_bytes() != original:
                    raise ValueError("Повторная упаковка повредила архив")
                if fmt == "zip" and not encrypted:
                    replacement = root / "replacement"
                    replacement.write_bytes(b"updated")
                    edited = root / "edited.zip"
                    subprocess.run([exe, "replace", archive, name, replacement, edited], check=True)
                    with zipfile.ZipFile(edited) as reader:
                        if reader.read(name) != b"updated" or archive.read_bytes() != original:
                            raise ValueError("Ошибка замены элемента ZIP")
        for cp in (866, 1251, 437):
            name = "Папка" if cp != 437 else "café"
            archive = root / f"cp{cp}.zip"
            # ASCII-шаблон позволяет задать точные исходные байты имени без UTF-8 флага.
            placeholder = "x" * len(name)
            with zipfile.ZipFile(archive, "w") as writer:
                writer.writestr(placeholder, content)
            archive.write_bytes(archive.read_bytes().replace(placeholder.encode(), name.encode(f"cp{cp}")))
            result = subprocess.run([exe, "read", "-cp", str(cp), archive, name],
                                    check=True, capture_output=True)
            if result.stdout != content:
                raise ValueError(f"Ошибка декодирования CP{cp}")
    print("Проверены ZIP/7z, пароли, Unicode, CP866, CP1251, CP437 и защита от перезаписи")


if __name__ == "__main__":
    main()
