# Проверяет навигацию одного экземпляра WinUI через UI Automation.
# Процессом и тестовыми файлами владеет winui_stress.py. Управление привязано к PID.
param([int]$OwnerId, [int]$Entries, [int]$Rounds)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class ZylStressWindow {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern IntPtr GetProp(IntPtr hwnd, string key);
}
'@
$app = Get-Process -Id $OwnerId

function Wait-ZylRows([int]$Count) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    do {
        $app.Refresh()
        if ($app.HasExited) { throw "Exit $($app.ExitCode)" }
        $handle = $app.MainWindowHandle
        if ($handle -and [ZylStressWindow]::GetProp($handle,'ZylComplete').ToInt64() -and
            [ZylStressWindow]::GetProp($handle,'ZylRows').ToInt64() -eq $Count) { return }
        Start-Sleep -Milliseconds 25
    } while ($watch.Elapsed.TotalSeconds -lt 15)
    throw "Expected $Count rows, got $([ZylStressWindow]::GetProp($handle,'ZylRows'))"
}

function Invoke-ZylControl([string]$Id) {
    $condition = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::AutomationIdProperty, $Id)
    # UI Automation may publish control state after the first row is rendered.
    $watch = [Diagnostics.Stopwatch]::StartNew()
    do {
        $control = $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
        if ($control -and $control.Current.IsEnabled) { break }
        if ($watch.Elapsed.TotalSeconds -ge 5) { throw "Unavailable $Id" }
        Start-Sleep -Milliseconds 25
    } while ($true)
    $control.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
}

function Write-ZylSample([string]$Stage, [int]$Cycle) {
    $app.Refresh()
    if ($app.HasExited -or !$app.Responding) { throw "Unresponsive at $Stage $Cycle" }
    [ordered]@{
        stage=$Stage; cycle=$Cycle; rss=$app.WorkingSet64; private=$app.PrivateMemorySize64
        peak=$app.PeakWorkingSet64; handles=$app.HandleCount; threads=$app.Threads.Count
        ms=$clock.ElapsedMilliseconds
    } | ConvertTo-Json -Compress
}

Wait-ZylRows $Entries
$root = [Windows.Automation.AutomationElement]::FromHandle($app.MainWindowHandle)
$clock = [Diagnostics.Stopwatch]::StartNew()
for ($i=0; $i -le $Rounds; ++$i) {
    Write-ZylSample archive $i
    Invoke-ZylControl Up
    Wait-ZylRows 1
    Write-ZylSample folder $i
    if ($i -eq 0 -or $i -eq $Rounds) {
        Start-Sleep -Seconds 5
        Write-ZylSample idle $i
    }
    if ($i -lt $Rounds) {
        $clock.Restart()
        Invoke-ZylControl HistoryBack
        Wait-ZylRows $Entries
    }
}
