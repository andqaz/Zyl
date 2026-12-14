"""Проверяет освобождение дочернего zyl.exe при закрытии WinUI во время просмотра и проверки архива.
UI Automation управляет только тестовым окном. Для воспроизведения медленного
декодирования приостанавливается только его собственный процесс read или check-stream.
"""

import argparse
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

import psutil
from viewer_controls import cls, enum, u

SELECT = r"""
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$root=[Windows.Automation.AutomationElement]::FromHandle([IntPtr]WINDOW_HANDLE)
function Find-ZylControl($property,$value){
    $condition=[Windows.Automation.PropertyCondition]::new($property,$value)
    for($i=0;$i -lt 50;$i++){
        $node=$root.FindFirst([Windows.Automation.TreeScope]::Descendants,$condition)
        if($node){return $node}
        Start-Sleep -Milliseconds 80
    }
    throw "Missing $value"
}
$row=Find-ZylControl ([Windows.Automation.AutomationElement]::NameProperty) 'member.png'
$row.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select()
$preview=Find-ZylControl ([Windows.Automation.AutomationElement]::AutomationIdProperty) 'BUTTON_ID'
$preview.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
"""


def check(exe, archive, button, verb):
    """Возвращает время выхода окна и проверяет завершение именно его декодера."""
    app = psutil.Popen([exe, "browse", archive])
    child = None
    try:
        deadline = time.monotonic() + 12
        while time.monotonic() < deadline:
            window = next(
                (
                    h
                    for h in enum(app.pid)
                    if u.IsWindowVisible(h) and cls(h) == "WinUIDesktopWin32WindowClass"
                ),
                None,
            )
            if window:
                break
            time.sleep(0.025)
        else:
            raise TimeoutError("WinUI")
        driver = subprocess.Popen(
            [
                "powershell.exe",
                "-NoProfile",
                "-Command",
                SELECT.replace("WINDOW_HANDLE", str(window)).replace(
                    "BUTTON_ID", button
                ),
            ]
        )
        try:
            while time.monotonic() < deadline:
                for p in app.children():
                    try:
                        if p.name().lower() == "zyl.exe" and p.cmdline()[1:2] == [verb]:
                            p.suspend()
                            child = p
                            break
                    except psutil.NoSuchProcess:
                        continue
                if child:
                    break
                time.sleep(0.001)
            if not child:
                raise TimeoutError(verb)
            time.sleep(0.15)
            start = time.monotonic()
            assert u.PostMessageW(window, 16, 0, 0)
            try:
                code = app.wait(4)
            except psutil.TimeoutExpired:
                raise RuntimeError(
                    f"Window still alive, {verb} running={child.is_running()}"
                ) from None
            assert code == 0 and not child.is_running(), (code, child)
            print(verb, "close ms", round(1000 * (time.monotonic() - start)))
        finally:
            if driver.poll() is None:
                driver.kill()
            driver.wait(5)
    finally:
        if child and child.is_running():
            child.resume()
        if app.poll() is None:
            app.kill()
            app.wait(5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=Path("build").resolve()) as temp:
        path = Path(temp) / "preview.zip"
        with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as container:
            container.writestr("member.png", bytes(30 << 20))
        for button, verb in [("Test", "check-stream"), ("Preview", "read")]:
            check(args.exe.resolve(strict=True), path, button, verb)
