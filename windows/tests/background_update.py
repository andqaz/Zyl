"""Проверяет реальную загрузку BITS и переключение установленного Zyl в изолированном каталоге.
HTTP-сервер заменяет только адрес выпуска. EXE, подпись, архив и блокировки настоящие.
"""
import argparse
import concurrent.futures
import hashlib
import http.server
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import threading
import time
import zipfile

ROOT = Path(__file__).resolve().parents[2]
BINARY = ROOT / 'build/Zyl.Native'
AGENT = ROOT / 'windows/Updater'
BASE = 'Zyl-1.3.1-Windows-x64'


def wait_for(predicate, description, state):
    for _ in range(900):
        if (state/'status').exists() and (state/'status').read_text() == 'failed':
            raise RuntimeError((state/'last-error').read_text(encoding='utf-8-sig'))
        if predicate():
            return
        time.sleep(.15)
    raise TimeoutError(description)


class ReleaseServer(http.server.BaseHTTPRequestHandler):
    """Отдаёт метаданные и поддерживает запросы диапазонов BITS."""
    def do_HEAD(self):
        self.serve(False)

    def do_GET(self):
        self.serve(True)

    def serve(self, body):
        if self.path == '/latest':
            self.server.checks += 1
            data = json.dumps(dict(tag_name='v1.3.1', draft=False, prerelease=False,
                              assets=[{'name':BASE+ext} for ext in ('.json','.zip')])).encode()
        elif self.path in ('/v1.3.1/'+BASE+'.json','/v1.3.1/'+BASE+'.zip'):
            data=(self.server.packages / self.path.split('/')[-1]).read_bytes()
        else:
            self.send_error(404)
            return
        bounds=re.fullmatch(r'bytes=(\d+)-(\d*)', self.headers.get('Range',''))
        first,last=0,len(data)-1
        if bounds:
            first=int(bounds[1]);last=int(bounds[2] or last)
        self.send_response(206 if bounds else 200)
        if bounds:self.send_header('Content-Range',f'bytes {first}-{last}/{len(data)}')
        self.send_header('Accept-Ranges','bytes')
        self.send_header('Content-Length',str(last-first+1))
        self.send_header('Last-Modified','Mon, 07 Dec 2026 12:00:00 GMT')
        self.send_header('Content-Type','application/zip' if self.path.endswith('.zip') else 'application/json')
        self.end_headers()
        if body:
            if self.path.endswith('.zip'):
                self.server.transfer_started.set()
                try:
                    for pos in range(first,last+1,65536):
                        self.wfile.write(data[pos:min(last+1,pos+65536)])
                        time.sleep(.025)
                except (ConnectionError,OSError):
                    pass  # BITS closes the range request when suspended.
            else:self.wfile.write(data[first:last+1])


def run(old_cli, packages, public_key, interrupt):
    with tempfile.TemporaryDirectory(prefix='Zyl update ') as tmp:
        root=Path(tmp); state=root/'update-state'; state.mkdir()
        old=root/'versions/1.1.1'
        shutil.copytree(BINARY,old)
        shutil.copy2(old_cli,old/'zyl.exe')
        for exe,kind in [('Zyl.Desktop.exe','gui'),('Zyl.Progress.exe','gui'),('zyl.exe','console')]:
            shutil.copy2(ROOT/f'build/desktop-win32/updater/{kind}.exe',root/exe)
        shutil.copytree(AGENT,root/'updater')
        shutil.copy2(public_key,root/'updater/release-key.xml')
        for name in ('archive-work','in-use'): (state/name).touch()
        (state/'active').write_text('1.1.1')
        server=http.server.ThreadingHTTPServer(('127.0.0.1',0),ReleaseServer)
        server.packages=packages;server.checks=0;server.transfer_started=threading.Event()
        threading.Thread(target=server.serve_forever,daemon=True).start()
        address=f'http://127.0.0.1:{server.server_port}'
        worker=root/'updater/worker.ps1'
        original=worker.read_text(encoding='utf-8-sig')
        worker.write_text(original.replace('https://api.github.com/repos/andqaz/Zyl/releases/latest',address+'/latest')
                          .replace('https://github.com/andqaz/Zyl/releases/download',address),encoding='utf-8-sig')
        archive=root/'sample.zip'
        content=os.urandom(1000000)
        with zipfile.ZipFile(archive,'w') as z:z.writestr('данные.bin',content)
        def cli(*args):
            return subprocess.check_output([root/'zyl.exe',*args],timeout=30).decode().strip()
        viewer=subprocess.Popen([root/'Zyl.Desktop.exe','browse',archive])
        try:
            assert cli('--version')=='Zyl 1.1.1'
            assert server.transfer_started.wait(45)
            # Ядро ожидает сигнал владельца на stdin перед запуском реальной упаковки.
            # Это удерживает операцию открытой до наблюдаемой приостановки BITS.
            project=root/'source';project.mkdir();(project/'log.txt').write_bytes(content)
            pack=subprocess.Popen([root/'zyl.exe','pack',project,root/'created.zip'],stdin=subprocess.PIPE,
                                  env={**os.environ,'ZYL_WAIT_FOR_OWNER':'1'})
            try:
                command="Import-Module BitsTransfer; (Get-BitsTransfer | Where-Object DisplayName -like 'Zyl "+str(root)+" *').JobState"
                wait_for(lambda: 'Suspended' in subprocess.check_output(['powershell','-NoProfile','-Command',command]).decode(),
                         'BITS suspended during real pack',state)
            finally:
                pack.communicate(bytes([1]),timeout=30)
            assert pack.returncode==0
            with zipfile.ZipFile(root/'created.zip') as result:
                assert result.read(next(n for n in result.namelist() if n.endswith('log.txt')))==content
            wait_for(lambda:(state/'status').exists() and (state/'status').read_text()=='ready','ready',state)
            assert (state/'active').read_text()=='1.1.1'
            with concurrent.futures.ThreadPoolExecutor(6) as pool:
                assert list(pool.map(lambda _:cli('--version'), range(12)))==['Zyl 1.1.1']*12
            cli('extract',archive,root/'output')
            assert hashlib.sha256((root/'output/данные.bin').read_bytes()).digest()==hashlib.sha256(content).digest()
            assert server.checks==1
            if interrupt:
                import psutil
                wait_for(lambda:(state/'active.next').exists(),'pending activation',state)
                for proc in psutil.process_iter(['name','cmdline']):
                    if proc.info['name']=='powershell.exe' and any(os.path.normcase(arg)==os.path.normcase(str(worker)) for arg in (proc.info['cmdline'] or [])):
                        proc.kill()
                        proc.wait(5)
                        break
                else:raise AssertionError('test updater not found')
        finally:
            import psutil,ctypes
            from viewer_controls import enum, label
            for proc in psutil.Process(viewer.pid).children():
                for hwnd in enum(proc.pid):
                    if archive.name in label(hwnd):ctypes.windll.user32.PostMessageW(hwnd,16,0,0)
            viewer.wait(timeout=15)
            server.shutdown();server.server_close()
        if interrupt:assert cli('--version')=='Zyl 1.3.1'
        wait_for(lambda:(state/'active').read_text()=='1.3.1','activate',state)
        assert cli('--version')=='Zyl 1.3.1'
        assert not old.exists()
        cli('extract',archive,root/'new-output')
        assert (root/'new-output/данные.bin').read_bytes()==content
        assert server.checks==1
        print('PASS: downloaded signed package, deferred activation, 12 concurrent launches, one check, both extraction hashes, old version removed.')


if __name__=='__main__':
    p=argparse.ArgumentParser()
    for arg in ('old_cli','packages','public_key'):p.add_argument(arg,type=Path)
    p.add_argument('--interrupt',action='store_true')
    a=p.parse_args()
    run(a.old_cli,a.packages,a.public_key,a.interrupt)

