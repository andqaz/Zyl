"""Проверяет сохранение настроек, диалог конфликтов и слияние зашифрованных архивов в установленной версии Zyl."""
import ctypes
import json
from pathlib import Path
import runpy
import subprocess
import tempfile
import time

ui = runpy.run_path(str(Path(__file__).with_name("browser-menus.py")))
home, prefs = ui["home"], ui["profile"]
child, send, post = ui["child"], ui["send"], ui["post"]
password = b"Zyl-conflicts-17\n"
names = ["b.txt", "c.txt", "sub/d.txt"]


def set_policy(index):
    """Сохраняет действие через ComboBox и кнопку OK окна настроек."""
    with subprocess.Popen([home / "Zyl.Desktop.exe", "--settings"]) as proc:
        dialog = ui["wait"](lambda: ui["window"](proc, 345))
        assert send(child(dialog, 345), 0x14E, index, 0) == index
        send(child(dialog,324),0xf1,1,0)
        post(dialog, 0x111, 1, 0)
        assert proc.wait(10) == 0
    assert json.loads(prefs.read_bytes())["FileConflict"] == index


def run_case(base, archive, default, decisions, apply_all=False):
    """Извлекает как при двойном щелчке, проверяет каждый ответ и содержимое итогового дерева."""
    base.mkdir()
    target = base / "tree"
    (target / "sub").mkdir(parents=True)
    for name in names:
        (target / name).write_text("original")
    (target / "sub/untouched.txt").write_text("untouched")
    (target / "b (2).txt").write_text("numbered")
    args = [home / "Zyl.Progress.exe", "extract", archive, base / "placeholder", "--password"]
    responses = []
    with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        proc.stdin.write(password)
        proc.stdin.close()
        try:
            deadline = time.monotonic() + 15
            while proc.poll() is None:
                assert time.monotonic() < deadline, (default, responses)
                dialog = ui["window"](proc, 125)
                if dialog and ui["ui"].IsWindowVisible(dialog):
                    buf = ctypes.create_unicode_buffer(4096)
                    send(child(dialog,121),13,len(buf),ctypes.addressof(buf))
                    name = Path(buf.value).relative_to(target).as_posix()
                    if responses and name == responses[-1][0]:
                        time.sleep(.01)
                        continue
                    choice = decisions[len(responses)]
                    responses.append((name,choice))
                    send(child(dialog,125),0xf1,int(apply_all),0)
                    post(dialog,0x111,{0:2,1:122,2:123,3:124}[choice],0)
                time.sleep(.012)
        finally:
            if proc.poll() is None:
                proc.kill()
        cancelled = 0 in decisions
        assert proc.wait() == (2 if cancelled else 0)
    assert len(responses) == len(decisions)
    assert not list(base.rglob(".zyl-*"))
    assert (target / "sub/untouched.txt").read_text() == "untouched"
    assert (target / "b (2).txt").read_text() == "numbered"
    assert (target / "a-new.txt").exists() != cancelled
    assert (target / "sub/empty").is_dir() != cancelled
    for name in names:
        action = 2 if cancelled else dict(responses).get(name, decisions[0] if apply_all else default)
        file = target / name
        assert file.read_text() == ("archive" if action == 1 else "original")
        copy = file.with_stem(file.stem + (" (3)" if name == "b.txt" else " (2)"))
        assert copy.exists() == (action == 3)
        if copy.exists():
            assert copy.read_text() == "archive"
    print("OK", archive.suffix, default, decisions, "all" if apply_all else "", flush=True)


def main():
    """Создаёт изолированные фикстуры и восстанавливает настройки пользователя после всех сценариев."""
    original = prefs.read_bytes() if prefs.exists() else None
    try:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "src/tree"
            (src / "sub/empty").mkdir(parents=True)
            for name in names + ["a-new.txt"]:
                (src / name).write_text("archive")
            for ext in ("zip","7z"):
                archive = root / ("input." + ext)
                subprocess.run([home / "7z.exe","a","-pZyl-conflicts-17","-mhe=on" if ext=="7z" else "-mem=AES256",
                                archive,"tree"], cwd=src.parent, check=True,stdout=subprocess.DEVNULL)
                for i,(default,answers,all_remaining) in enumerate([
                    (0,[1,2,3],False),(0,[3],True),(0,[1,0],False),
                    (1,[],False),(2,[],False),(3,[],False)]):
                    set_policy(default)
                    run_case(root / (ext+str(i)),archive,default,answers,all_remaining)
    finally:
        if original is None: prefs.unlink(missing_ok=True)
        else: prefs.write_bytes(original)


if __name__=="__main__":
    main()

