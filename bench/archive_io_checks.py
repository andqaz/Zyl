"""Проверки публикации, конкурентных запусков, паролей и сохранения исходного архива."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile


def main():
    """Проверяет команды через CLI в отдельном каталоге, включая отказ при ошибке CRC."""
    exe = Path("build/zyl.exe").resolve()

    def run(*args, ok=True, password=b""):
        proc = subprocess.run([exe, *args], input=password, capture_output=True, timeout=45)
        if (proc.returncode == 0) != ok:
            raise RuntimeError((args, proc.returncode, proc.stderr))
    with tempfile.TemporaryDirectory() as tmp:
        p = Path(tmp)
        source, extra = p/"source", p/"extra"
        source.mkdir()
        extra.mkdir()
        (source/"пусто").mkdir()
        (source/"a").write_bytes(b"alpha" * 8181)
        (extra/"日本語").write_bytes(b"beta")
        (extra/"a").write_bytes(b"keep the existing archive entry")
        (source/"b").write_bytes(b"beta" * 8192)
        seven = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
        solid = p/"solid.7z"
        subprocess.run([seven,"a","-ms=on",solid,"."],cwd=source,check=True,stdout=subprocess.DEVNULL)
        run("extract","-j","8",solid,p/"solid-out")
        assert (p/"solid-out"/"b").read_bytes()==(source/"b").read_bytes()
        blocks=p/"blocks"
        for i in range(6):
            group=blocks/f"group-{i}"
            group.mkdir(parents=True)
            (group/"один файл.bin").write_bytes(bytes([i])* (2<<20))
        for option in ("-ms=on","-ms=4m"):
            archive=p/(option[4:]+".7z")
            subprocess.run([seven,"a",option,archive,"."],cwd=blocks,check=True,stdout=subprocess.DEVNULL)
            dest=p/("decoded-"+option[4:])
            run("extract","-j","4",archive,dest)
            for file in blocks.rglob("*.bin"):
                if (dest/file.relative_to(blocks)).read_bytes()!=file.read_bytes():
                    raise ValueError("Нарушен порядок записей solid-блока")
        for fmt in ("zip","7z"):
            orig, new = p/("base."+fmt), p/("more."+fmt)
            run("pack",source,orig)
            old = hashlib.sha256(orig.read_bytes()).digest()
            run("add","-j","2",orig,extra,new)
            if old != hashlib.sha256(orig.read_bytes()).digest():
                raise ValueError("Исходный архив изменился")
            out = p/("out-"+fmt)
            commands = [subprocess.Popen([exe,"extract","-j","2",new,out],stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL) for _ in range(2)]
            if sorted(c.wait() for c in commands) != [0,1]:
                raise ValueError("Назначение должно получить ровно одного владельца")
            if (out/"a").read_bytes() != (source/"a").read_bytes() or (out/"日本語").read_bytes()!=b"beta" or not (out/"пусто").is_dir():
                raise ValueError("Неполная распаковка")
            run("add",orig,extra,new,ok=False)
            enc = p/("encrypted."+fmt)
            secret = b"test-fixture\n"
            run("pack","-password",source,enc,password=secret*2)
            run("extract","-native",enc,p/("bad-"+fmt),ok=False,password=b"invalid\n")
            if (p/("bad-"+fmt)).exists():
                raise ValueError("Опубликована частичная распаковка")
            run("extract","-native",enc,p/("good-"+fmt),password=secret)
            if fmt=="7z":
                enc_new=p/"updated-encrypted.7z"
                run("add",enc,extra,enc_new,ok=False)
                run("add","-password",enc,extra,enc_new,password=secret*4)
                run("read",enc_new,"日本語",ok=False,password=b"invalid\n")
                run("extract","-native",enc_new,p/"updated-encrypted",password=secret)
                if (p/"updated-encrypted"/"日本語").read_bytes()!=b"beta":
                    raise ValueError("Ошибка шифрования добавленных файлов")
        broken=p/"broken.zip"
        with zipfile.ZipFile(broken,"w") as z:
            z.writestr("good","normal")
            z.writestr("bad","crc-fixture")
        broken.write_bytes(broken.read_bytes().replace(b"crc-fixture",b"bad-fixture"))
        run("extract",broken,p/"broken",ok=False)
        if (p/"broken").exists() or list(p.glob(".zyl-*")):
            raise ValueError("Остались незавершённые файлы")
    print("Archive I/O checks passed")


if __name__ == "__main__":
    main()
