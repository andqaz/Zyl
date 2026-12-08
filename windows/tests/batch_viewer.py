"""Проверяет команды очереди и отмену через реальные контролы Win32."""
import ctypes as c
from ctypes import wintypes as t
import hashlib, os, subprocess, tempfile, time, zipfile
from pathlib import Path

from viewer_controls import cls, enum, label, send, text, u, wait

def digest(p):
    return hashlib.sha256(p.read_bytes()).digest()

with tempfile.TemporaryDirectory() as td:
    root=Path(td);a=root/'ui.zip'
    with zipfile.ZipFile(a,'w') as z:
        for n in ['keep','remove','edit']:z.writestr(n,n)
    original=digest(a)
    added=root/'new.bin';added.write_bytes(os.urandom(64<<20))
    replacement=root/'replacement.txt';replacement.write_bytes(b'replaced')
    proc=subprocess.Popen([str(Path(__file__).resolve().parents[2]/'build/Zyl.Native/Zyl.Desktop.exe'),'browse',a])
    try:
        top=lambda: [h for h in enum(proc.pid) if u.IsWindowVisible(h)]
        w=wait(lambda:next((h for h in top() if 'ui.zip' in label(h)),0),'viewer')
        get=lambda id:u.GetDlgItem(w,id)
        cmd=lambda id:u.PostMessageW(w,273,id,0)
        # Проверяем видимость и геометрию, а не только наличие HWND в шаблоне ресурсов.
        order=[301,302,336,337,352,303,333,309,353,310,354,335,304,355,349,338]
        for width in (650,806,1050):
            u.SetWindowPos(w,0,60,60,width,620,0x14)
            wait(lambda:all(u.IsWindowVisible(get(id)) for id in order),'visible tools')
            end=0
            for id in order:
                bounds=t.RECT()
                assert u.GetWindowRect(get(id),c.byref(bounds))
                assert end <= bounds.left < bounds.right,(width,id)
                end=bounds.right
                if id in (352,353,354,355):
                    assert bounds.right-bounds.left>=2 and bounds.bottom-bounds.top>=30
        u.SetWindowPos(w,0,60,60,806,620,0x14)
        def select(name):
            text(get(306),name)
            wait(lambda:send(get(305),0x1004,0,0)==1,'filter')
            send(get(305),0x100,0x24,0)
        def pick(action,p):
            cmd(action)
            picker=wait(lambda:next((h for h in top() if h!=w and cls(h)=='#32770' and u.GetDlgItem(h,1)),0),'picker')
            edit=wait(lambda:next((h for h in enum(proc.pid,picker) if cls(h)=='Edit' and u.GetDlgCtrlID(h) in (1001,1148)),0),'filename')
            text(edit,str(p));u.PostMessageW(picker,273,1,0)
            wait(lambda:not u.IsWindow(picker),'picker closed')
        send(get(347),0xf5,0,0)
        select('remove');cmd(337)
        d=wait(lambda:next((h for h in top() if u.GetDlgItem(h,6)),0),'confirm delete')
        u.PostMessageW(d,273,6,0)
        wait(lambda:'(1)' in label(get(310)),'queued deletion')
        select('edit');pick(348,replacement)
        wait(lambda:'(2)' in label(get(310)),'queued replacement')
        pick(336,added)
        wait(lambda:'(3)' in label(get(310)),'queued addition')
        assert original==digest(a)
        text(get(306),'')
        def close_choice(choice):
            u.PostMessageW(w,16,0,0)
            dialog=wait(lambda:next((h for h in top() if all(u.GetDlgItem(h,id) for id in (6,7,2))),0),'save before closing')
            u.PostMessageW(dialog,273,choice,0)
            wait(lambda:not u.IsWindow(dialog),'close decision')

        assert label(get(310)).split(' (')[0] in ('Сохранить','Save','Сақтау')
        close_choice(2)
        assert original==digest(a) and u.IsWindow(w)
        moved=added.with_suffix('.moved')
        added.rename(moved)
        close_choice(6)
        error=wait(lambda:next((h for h in top() if h!=w and u.GetDlgItem(h,20) and not u.GetDlgItem(h,113)),0),'missing input error')
        u.PostMessageW(error,16,0,0)
        wait(lambda:u.IsWindowEnabled(get(310)) and '(3)' in label(get(310)),'queue retained after error')
        assert original==digest(a) and u.IsWindow(w)
        moved.rename(added)
        close_choice(6)
        progress=wait(lambda:next((h for h in top() if u.GetDlgItem(h,113)),0),'progress')
        def val():return send(u.GetDlgItem(progress,113),0x408,0,0)
        wait(lambda:0<val()<100 and ':' in label(u.GetDlgItem(progress,115)),'percent and ETA')
        u.PostMessageW(progress,273,2,0)
        wait(lambda:u.IsWindowEnabled(get(310)) and '(3)' in label(get(310)),'retry enabled')
        assert original==digest(a)
        cmd(310)
        wait(lambda:'(0)' in label(get(310)),'published')
        with zipfile.ZipFile(a) as z:
            assert set(z.namelist())=={'keep','edit','new.bin'}
            assert z.read('edit')==b'replaced' and hashlib.sha256(z.read('new.bin')).digest()==digest(added)
        cmd(338)
        about=wait(lambda:next((h for h in top() if u.GetDlgItem(h,420)),0),'About')
        u.PostMessageW(about,273,1,0)
        wait(lambda:not u.IsWindow(about),'About closed')
        def queue_delete(name):
            select(name);cmd(337)
            d=wait(lambda:next((h for h in top() if u.GetDlgItem(h,6)),0),'confirm delete')
            u.PostMessageW(d,273,6,0)
            wait(lambda:'(1)' in label(get(310)),'queued delete')
        queue_delete('keep')
        before=digest(a);close_choice(7);proc.wait(10)
        assert before==digest(a)
        proc=subprocess.Popen([str(Path(__file__).resolve().parents[2]/'build/Zyl.Native/Zyl.Desktop.exe'),'browse',a])
        w=wait(lambda:next((h for h in top() if 'ui.zip' in label(h)),0),'reopen')
        send(get(347),0xf5,0,0)
        queue_delete('keep')
        close_choice(6);proc.wait(40)
        with zipfile.ZipFile(a) as z:
            assert set(z.namelist())=={'edit','new.bin'} and z.testzip() is None
        print('Viewer passed: Save, Yes, No, Cancel, progress cancellation, retry and About.',flush=True)
    finally:
        for h in enum(proc.pid):u.PostMessageW(h,16,0,0)
        try:proc.wait(2)
        except subprocess.TimeoutExpired:proc.kill();proc.wait()
