"""Сверяет пакетное изменение вложенных папок и виртуальные потоки ZIP и 7z в четырёх режимах защиты."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[2]
bin_dir = repo / "build/Zyl.Native"
check = repo / "build/desktop-win32/change-check.exe"


def exercise(root, ext, password):
    """Проверяет данные, шифрование, совпадения, выдачу нескольких файлов и рекурсивное удаление."""
    root.mkdir()
    source = root / "source/nested"
    source.mkdir(parents=True)
    (source/"keep.txt").write_bytes(b"keep")
    archive = root / ("archive."+ext)
    key = (password+"\n").encode()
    subprocess.run([bin_dir/"zyl.exe", "pack", *(["-password"] if password else []), source.parent, archive], input=key, check=True, stdout=subprocess.DEVNULL)
    incoming = root/"папка"
    (incoming/"empty").mkdir(parents=True)
    (incoming/"zero.txt").touch()
    (incoming/"deep.txt").write_bytes(b"payload"*7000)
    file = root/"новый.txt"
    file.write_bytes(b"another")

    def change(mode, *paths, pwd=key, ok=True, cwd=None):
        p = subprocess.run([check,bin_dir,mode,archive,"nested/",*paths],input=pwd,capture_output=True,cwd=cwd)
        assert (p.returncode==0)==ok, (mode,p.returncode,p.stderr.decode(errors="replace"))
    digest = lambda: hashlib.sha256(archive.read_bytes()).digest()
    initial=digest()
    if password:
        change("add",file,pwd=b"wrong\n",ok=False)
        assert digest()==initial
    change("add",incoming,file)
    updated=digest()
    change("add",file,ok=False)
    assert digest()==updated
    if password:
        wrong=subprocess.run([bin_dir/"zyl.exe","read",archive,"nested/новый.txt"],input=b"wrong\n",capture_output=True)
        assert wrong.returncode
    output=root/"out"
    output.mkdir()
    change("export","nested/папка","nested/новый.txt",cwd=output)
    assert (output/file.name).read_bytes()==file.read_bytes()
    assert (output/incoming.name/"empty").is_dir()
    assert (output/incoming.name/"zero.txt").read_bytes()==b""
    assert (output/incoming.name/"deep.txt").read_bytes()==(incoming/"deep.txt").read_bytes()
    change("delete","nested/папка","nested/новый.txt")
    content=subprocess.check_output([bin_dir/"zyl.exe","read",archive,"nested/keep.txt"],input=key)
    assert content==b"keep"
    listing=subprocess.check_output([bin_dir/"zyl.exe","catalog",archive],input=key).decode()
    assert "новый.txt" not in listing and "deep.txt" not in listing
    if not password:
        large=root/"large.bin"
        with large.open("wb") as stream:
            for _ in range(32): stream.write(os.urandom(1024*1024))
        initial=digest()
        change("cancel",large,ok=False)
        assert digest()==initial
    assert not list(root.glob(".zyl-change-*"))
    print("OK",ext,"encrypted" if password else "plain",flush=True)


if __name__=="__main__":
    with tempfile.TemporaryDirectory() as temp:
        for extension in ("zip","7z"):
            for key in ("","Zyl-password-17"):
                exercise(Path(temp)/(extension+str(bool(key))), extension,key)
