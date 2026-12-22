"""Нагрузочный прогон реальных файлов и аварийного завершения дочерних процессов.

Использует только временное дерево внутри переданного каталога build.
Результат JSON находится вне временного дерева и сохраняется даже при сбое.
"""
import hashlib
import json
import os
from pathlib import Path
import platform
import random
import subprocess
import sys
import tempfile
import time


def sha(path):
    """Хеширует файл блоками."""
    h=hashlib.sha256()
    with path.open("rb") as f:
        for b in iter(lambda:f.read(1048576),b""):
            h.update(b)
    return h.hexdigest()


def inventory(root):
    """Сверяет все имена, содержимое и пустые каталоги."""
    h=hashlib.sha256()
    count=size=0
    def check(item):
        if item.is_symlink():
            raise ValueError("unexpected link")
        if item.is_dir():
            return 0,b"/"
        with item.open("rb") as f:
            data=f.read()
        return len(data),hashlib.sha256(data).digest()
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(max_workers=8) as pool:
        for folder in sorted(root.iterdir()):
            h.update(folder.name.encode()+b"\0/")
            paths=sorted(folder.iterdir())
            for item,(length,value) in zip(paths,pool.map(check,paths)):
                h.update(item.relative_to(root).as_posix().encode()+b"\0")
                h.update(value)
                count+=1
                size+=length
    return dict(files=count,bytes=size,tree=h.hexdigest())


def measure(exe,*args):
    """Пик рабочего набора Windows или ru_maxrss на Unix."""
    command=list(map(str,[exe,*args]))
    start=time.perf_counter()
    if os.name=="nt":
        import ctypes
        with subprocess.Popen(command) as proc:
            try:
                status=proc.wait(timeout=900)
                seconds=time.perf_counter()-start
                counters=(ctypes.c_size_t*9)()
                counters[0]=ctypes.sizeof(counters)
                if not ctypes.windll.kernel32.K32GetProcessMemoryInfo(
                    ctypes.c_void_p(int(proc._handle)),ctypes.byref(counters),ctypes.sizeof(counters)):
                    raise ctypes.WinError()
                peak=counters[1]
            finally:
                if proc.poll() is None:
                    proc.kill()
    else:
        pid=os.posix_spawn(str(exe),command,os.environ)
        _,status,stats=os.wait4(pid,0)
        seconds=time.perf_counter()-start
        peak=stats.ru_maxrss*(1 if sys.platform=="darwin" else 1024)
    if status:
        raise RuntimeError(f"{args[0]} failed, status {status}")
    return dict(seconds=seconds,peak_bytes=peak)


def interrupt(exe,work,op,source,target):
    """Завершает только свой дочерний процесс, после начала записи и до публикации."""
    with subprocess.Popen([exe,op,source,target]) as proc:
        try:
            deadline=time.monotonic()+30
            while proc.poll() is None and time.monotonic()<deadline:
                items=list(work.iterdir())
                if len(items)==1 and items[0].name.startswith(".zyl-work-"):
                    items=list(items[0].iterdir())
                if any(p.stat().st_size>1048576 if p.is_file() else any(p.iterdir()) for p in items):
                    break
                time.sleep(.002)
            if proc.poll() is not None or time.monotonic()>=deadline:
                raise RuntimeError("interruption window missed")
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()
    if target.exists():
        raise RuntimeError("partial result published")
    deadline=time.monotonic()+10
    while any(work.iterdir()) and time.monotonic()<deadline:
        time.sleep(.02)
    if any(work.iterdir()):
        raise RuntimeError("orphaned workspace")
    return dict(operation=op,exit=proc.returncode,leftovers=len(list(work.iterdir())))


def fixture(work):
    """Одинаковое дерево для испытаний с прерыванием и сравнения CLI."""
    rng=random.Random(1729)
    source=work/"input"
    source.mkdir()
    (source/"empty").mkdir()
    for i in range(100):
        folder=source/f"test-{i:03}"
        folder.mkdir()
        for j in range(1000):
            content=[b"",b"text\n"*200,rng.randbytes(1000),b"\0"*2048][j%4]
            (folder/f"данные-{j:04}.bin").write_bytes(content)
    return source


def run(base,report,exe,reference):
    """Проверяет восстановленное дерево, чтение предыдущей версией и изоляцию после сбоя."""
    result=dict(platform=platform.platform(),cpus=os.cpu_count(),sha256=sha(exe),
                engine=subprocess.check_output([exe,"--version"]).decode().strip(),
                reference=subprocess.check_output([reference,"format","version"]).decode().strip(),
                level=5,interruptions=[],ok=False)
    try:
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            work=Path(tmp)
            source=fixture(work)
            print("created",flush=True)
            result["input"]=inventory(source)
            archive=work/"load.zyl"
            result["pack"]=measure(exe,"pack","-level","5",source,archive)
            result["archive"]=dict(sha256=sha(archive),bytes=archive.stat().st_size)
            subprocess.run([reference,"format","test",archive],check=True,timeout=180)
            print("verified",flush=True)
            dest=work/"extract"
            result["extract"]=measure(exe,"extract",archive,dest)
            result["output"]=inventory(dest)
            if result["input"]!=result["output"]:
                raise RuntimeError("content mismatch")
            for i in range(3):
                for op,src,name in [("pack",source,"abort.zyl"),("extract",archive,"abort")]:
                    with tempfile.TemporaryDirectory(dir=work) as child:
                        p=Path(child)
                        result["interruptions"].append(interrupt(exe,p,op,src,p/name))
            subprocess.run([exe,"test",archive],check=True)
            if sha(archive)!=result["archive"]["sha256"]:
                raise RuntimeError("source archive changed")
        result["ok"]=True
    except BaseException as exc:
        result["failure"]=str(exc)
        raise
    finally:
        report.write_text(json.dumps(result,indent=2),encoding="utf8")


if __name__=="__main__":
    run(*(Path(a).resolve() for a in sys.argv[1:]))
