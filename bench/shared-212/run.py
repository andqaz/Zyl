"""Compares packaged Zyl, 7-Zip and platform ZIP tools on identical archives.
Run in an isolated build directory containing shared.zip and shared.7z.
Verification and cleanup run outside the measured child process interval.
"""
from pathlib import Path
import ctypes as ct
import hashlib
import json
import os
import platform
import subprocess as sp
import sys
import tempfile
import time
import zipfile

base = Path.cwd()
src = base / 'sample'
cli, seven = map(lambda x: str(Path(x).resolve(strict=True)), sys.argv[1:3])
windows = sys.platform == 'win32'
mac = sys.platform == 'darwin'
system = 'Windows' if windows else 'macOS' if mac else 'Ubuntu'
flags = 8 if windows else 0  # DETACHED_PROCESS, as used in the Windows desktop app.


def sha(data):
    """Return the SHA-256 digest for one file."""
    return hashlib.sha256(data).hexdigest()


def verify(folder):
    """Fail on missing, renamed, unexpected or corrupted regular files."""
    actual = {p.relative_to(folder).as_posix(): sha(p.read_bytes())
              for p in folder.rglob('*') if p.is_file()}
    if actual != expected:
        raise ValueError((len(actual), list(actual)[:2], list(expected)[:2]))


def measure(args):
    """Measure a complete process and return elapsed ms and peak working set in bytes."""
    start = time.perf_counter()
    with sp.Popen(args, cwd=src, creationflags=flags, stdin=sp.DEVNULL, stdout=sp.DEVNULL) as p:
        if windows:
            p.wait()
        else:
            _, status, usage = os.wait4(p.pid, 0)
            p.returncode = os.waitstatus_to_exitcode(status)
        ms = round((time.perf_counter() - start) * 1000, 3)
        if p.returncode:
            raise RuntimeError((args, p.returncode))
        if windows:
            info = (ct.c_size_t * 10)()
            if not ct.windll.psapi.GetProcessMemoryInfo(ct.c_void_p(int(p._handle)), info, ct.sizeof(info)):
                raise ct.WinError()
            peak = info[1]
        else:
            peak = usage.ru_maxrss * (1 if mac else 1024)
    return ms, peak


with zipfile.ZipFile('shared.zip') as z:
    expected = {i.filename: sha(z.read(i)) for i in z.infolist() if not i.is_dir()}
    if not src.exists():
        z.extractall(src)
verify(src)
assert len(expected) == 2000
result = dict(system=system, platform=platform.platform(), cpu=os.cpu_count(), rows=[])
for fmt in ('zip', '7z'):
    shared = base / ('shared.' + fmt)
    for op in ('extract', 'pack'):
        tools = ['Zyl 2.1.2', '7-Zip 26.06']
        if fmt == 'zip':
            tools.append('Windows tar' if windows else 'ditto' if mac else 'Info-ZIP')
        for trial in range(4):
            j = trial % len(tools)
            for tool in tools[j:] + tools[:j]:
                with tempfile.TemporaryDirectory(dir=base) as tmp:
                    out = Path(tmp) / 'out'
                    arc = shared if op == 'extract' else Path(tmp) / ('test.' + fmt)
                    if tool == tools[0]:
                        pack, extract = [cli,'pack','-level','5',src,arc], [cli,'extract',arc,out]
                    elif tool == tools[1]:
                        pack, extract = [seven,'a','-mx=5',arc,'.'], [seven,'x',arc,'-o'+str(out)]
                    elif windows:
                        tar = os.path.join(os.environ['SystemRoot'],'System32','tar.exe')
                        pack, extract = [tar,'-acf',arc,'.'], [tar,'-xf',arc,'-C',out]
                        out.mkdir()
                    elif mac:
                        pack, extract = ['ditto','-c','-k','--norsrc',src,arc], ['ditto','-x','-k',arc,out]
                    else:
                        pack, extract = ['zip','-qr',arc,'.'], ['unzip','-qq',arc,'-d',out]
                    ms, peak = measure(pack if op == 'pack' else extract)
                    if op == 'extract' or trial == 0:
                        if op == 'pack':
                            measure([seven,'x',arc,'-o'+str(out)])
                        verify(out)
                    result['rows'].append(dict(fmt=fmt, op=op, tool=tool, trial=trial, ms=ms,
                                               peak=peak, size=arc.stat().st_size, sha256=sha(arc.read_bytes()),
                                               verified=op=='extract' or trial==0))
                    Path(system+'.json').write_text(json.dumps(result,indent=2))
                    print(fmt,op,tool,trial,ms,flush=True)
