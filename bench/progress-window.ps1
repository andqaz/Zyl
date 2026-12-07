# Измеряет время от отпускания мыши в меню Проводника до видимого окна и память процесса интерфейса.
param([string]$ProcessName,[string]$Output,[int]$Rounds=7)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class MenuInput {
 [DllImport("user32",CharSet=CharSet.Unicode)] private static extern IntPtr FindWindow(string cls,string title);
 [DllImport("user32")] private static extern bool IsWindowVisible(IntPtr hwnd);
 [DllImport("dwmapi")] private static extern int DwmGetWindowAttribute(IntPtr hwnd,int key,out int val,int bytes);
 [DllImport("user32")] public static extern uint GetWindowThreadProcessId(IntPtr h,out int pid);
 [DllImport("user32")] public static extern bool PostMessage(IntPtr h,int msg,IntPtr w,IntPtr l);
 public static IntPtr Visible(string title){var h=FindWindow(null,title);int cloaked;
 return h!=IntPtr.Zero && IsWindowVisible(h) && DwmGetWindowAttribute(h,14,out cloaked,4)==0 && cloaked==0?h:IntPtr.Zero;}

 [DllImport("user32")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32")] public static extern void mouse_event(uint a,uint b,uint c,uint d,UIntPtr e);
 [DllImport("user32")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32")] public static extern bool SetProcessDPIAware();
}
'@
[void][MenuInput]::SetProcessDPIAware()
$desktop=[System.Windows.Automation.AutomationElement]::RootElement
$any=[System.Windows.Automation.Condition]::TrueCondition
$menuItems=[System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::MenuItem)
$shell=New-Object -ComObject Shell.Application
$source=New-Item -ItemType Directory (Join-Path ([IO.Path]::GetTempPath()) ("ZylExplorer-"+[guid]::NewGuid()))
$file=Join-Path $source.FullName "Zyl-menu-proof.txt"
$stream=[IO.File]::Create($file)
try{$random=[Random]::new(510);$bytes=[byte[]]::new(1MB);foreach($i in 1..512){$random.NextBytes($bytes);$stream.Write($bytes,0,$bytes.Length)}}finally{$stream.Dispose()}

function Invoke-VisibleCommand([string]$filename,[string]$label) {
    $item=$window.Document.Folder.ParseName($filename)
    $window.Document.SelectItem($item,29)
    $activate=New-Object -ComObject WScript.Shell
    $activate.SendKeys("%")
    [void][MenuInput]::SetForegroundWindow([intptr]$window.HWND)
    Start-Sleep -Milliseconds 300
    $view=[System.Windows.Automation.AutomationElement]::FromHandle([intptr]$window.HWND)
    foreach ($retry in 1..20) {
    $entry=$view.FindAll(4,$any) | Where-Object {$_.Current.Name -in @($filename,[IO.Path]::GetFileNameWithoutExtension($filename)) -and $_.Current.ClassName -eq 'UIItem'} | Select-Object -First 1
    if($entry){break}; Start-Sleep -Milliseconds 200
    }
    if(!$entry){throw "Проводник не показал $filename"}
    $r=$entry.Current.BoundingRectangle
    [void][MenuInput]::SetCursorPos([int]($r.Left+20),[int]($r.Top+$r.Height/2))
    [MenuInput]::mouse_event(8,0,0,0,0)
    [MenuInput]::mouse_event(16,0,0,0,0)
    Start-Sleep -Milliseconds 700
    $items=$desktop.FindAll(4,$menuItems) | Where-Object {!$_.Current.IsOffscreen}
    $cmd=$items | Where-Object {$_.Current.Name -eq $label} | Select-Object -First 1
    if(!$cmd){throw ("Команда отсутствует: "+($items.Current.Name -join ' | '))}
    if(!($items|Where-Object {$_.Current.Name -match 'Показать дополнительные параметры|Show more options'})){throw "Ожидалось основное меню Windows 11"}
    $button=$cmd.Current.BoundingRectangle
    [void][MenuInput]::SetCursorPos([int]($button.Left+$button.Width/2),[int]($button.Top+$button.Height/2))
    [MenuInput]::mouse_event(2,0,0,0,0)
    $timer=[Diagnostics.Stopwatch]::StartNew()
    [MenuInput]::mouse_event(4,0,0,0,0)
    do{
        $h=[MenuInput]::Visible($title)
        if($h -ne [IntPtr]::Zero){break}
        [Threading.Thread]::Sleep(1)
    }while($timer.ElapsedMilliseconds -lt 12000)
    $ms=$timer.Elapsed.TotalMilliseconds
    if($h -eq [IntPtr]::Zero){throw "Окно не появилось"}
    $processIDValue=0
    [void][MenuInput]::GetWindowThreadProcessId($h,[ref]$processIDValue)
    $process=Get-Process -Id $processIDValue
    if($process.ProcessName -ne $ProcessName){throw "Неожиданный процесс $($process.ProcessName)"}
    Start-Sleep -Milliseconds 300
    $process.Refresh()
    $rows.Add([pscustomobject]@{ms=[math]::Round($ms,1);workingSet=$process.WorkingSet64;privateBytes=$process.PrivateMemorySize64})
    [void][MenuInput]::PostMessage($h,16,0,0)
    if(!$process.WaitForExit(7000)){throw "Отмена не завершилась"}
    Write-Output "Проводник: $label"
}
try {
    $config=Join-Path $env:LOCALAPPDATA Zyl/language
    $lang=if(Test-Path $config){(Get-Content $config -Raw).Trim()}else{[cultureinfo]::CurrentUICulture.TwoLetterISOLanguageName}
    if($lang -notin 'ru','kk','en'){$lang='en'}
    $words=Get-Content "$PSScriptRoot/../windows/Zyl.Desktop/Languages/$lang.json" -Raw|ConvertFrom-Json
    $title=$words.NewArchive+' — Zyl'
    if([MenuInput]::Visible($title) -ne [IntPtr]::Zero){throw 'Уже идёт упаковка'}
    $rows=[Collections.Generic.List[object]]::new()
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    $shell.Explore($source.FullName)
    foreach($attempt in 1..40){Start-Sleep -Milliseconds 150;$window=$shell.Windows()|Where-Object {$_.Document.Folder.Self.Path -eq $source.FullName}|Select-Object -Last 1;if($window){break}}
    $label=(Get-Item 'HKCU:/Software/Classes/Directory/shell/Zyl.Create').GetValue('')
    foreach($round in 1..$Rounds){Invoke-VisibleCommand ([IO.Path]::GetFileName($file)) $label}
    $rows|ConvertTo-Json|Set-Content $Output
    $rows|Format-Table
}finally{
    if($window){$window.Quit()}
    Remove-Item -LiteralPath $file
    if(!(Get-ChildItem -Force -LiteralPath $source.FullName)){[IO.Directory]::Delete($source.FullName)}
}
