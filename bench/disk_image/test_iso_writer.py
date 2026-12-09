"""Проверяет установленный Windows-писатель ISO через CLI и независимый 7-Zip.

Покрывает границы буфера и сектора, имена Joliet и публикацию результата.
"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from benchmark_images import manifest, seven, zyl


class IsoWriterTests(unittest.TestCase):
    """Интеграционные проверки поведения команды pack."""

    def test_tree_and_progress(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            src = folder / "source"
            (src / "Қазақша" / "empty").mkdir(parents=True)
            for i, size in enumerate((0, 1, 2047, 2048, 2049, 131071, 131072, 131073)):
                (src / "Қазақша" / f"файл{i};1").write_bytes(os.urandom(size))

            for workers in (1, 8):
                image = folder / f"tree{workers}.iso"
                output = subprocess.check_output(
                    [zyl, "pack", "-progress", "-j", str(workers), src, image],
                    text=True,
                )
                percentages = [int(line.split()[1]) for line in output.splitlines()]
                self.assertEqual(percentages, sorted(set(percentages)))
                self.assertGreater(len(percentages), 1)
                self.assertEqual(percentages[-1], 100)
                destination = folder / f"out{workers}"
                subprocess.run(
                    [seven, "x", "-y", "-o" + str(destination), image],
                    stdout=subprocess.DEVNULL,
                    check=True,
                )
                self.assertEqual(manifest(src), manifest(destination))
                self.assertTrue((destination / "Қазақша" / "empty").is_dir())

    def test_publication_and_owner_cancellation(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            src = folder / "source"
            src.mkdir()
            image = folder / "single.iso"
            member = src / "single.txt"
            member.write_bytes(b"Zyl")
            subprocess.run([zyl, "pack", member, image], check=True)
            original = image.read_bytes()
            for target in (image, src / "nested.iso"):
                result = subprocess.run(
                    [zyl, "pack", src, target], check=False, capture_output=True
                )
                self.assertNotEqual(result.returncode, 0)
            self.assertEqual(image.read_bytes(), original)
            self.assertFalse((src / "nested.iso").exists())
            cancelled = folder / "cancelled.iso"
            result = subprocess.run(
                [zyl, "pack", src, cancelled],
                env={**os.environ, "ZYL_WAIT_FOR_OWNER": "1"},
                check=False,
                input=b"",
                capture_output=True,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(cancelled.exists())
            self.assertFalse(list(folder.glob(".zyl-iso-*")))

    def test_cancel_during_payload(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            src = folder / "large.bin"
            with src.open("wb") as stream:
                stream.truncate(128 << 20)
            target = folder / "cancelled.iso"
            with subprocess.Popen(
                [zyl, "pack", "-progress", src, target],
                stdout=subprocess.PIPE,
                text=True,
            ) as proc:
                try:
                    first = proc.stdout.readline().split()
                    self.assertEqual(first[0], "PROGRESS")
                    self.assertLess(int(first[1]), 100)
                finally:
                    proc.kill()
                    proc.wait()
            self.assertFalse(target.exists())
            self.assertFalse(list(folder.glob(".zyl-iso-*")))


if __name__ == "__main__":
    unittest.main()
