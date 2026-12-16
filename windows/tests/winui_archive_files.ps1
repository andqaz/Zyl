# Проверяет команды таблицы WinUI и результаты в тестовом архиве.
# Отдельный интерактивный процесс pwsh -STA. Сценарий использует клавиатуру
# и заменяет буфер обмена тестовым выделением из файлов и папок.
param(
    [Parameter(Mandatory)][string]$Desktop,
    [ValidateSet('zip','7z')][string]$Format='zip'
)
$bin=(Resolve-Path -LiteralPath $Desktop).Path
$base=(Resolve-Path -LiteralPath "$PSScriptRoot/../../build").Path
if((Get-Item -LiteralPath $base).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Unexpected build path'}
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,System.Windows.Forms
$dir=New-Item -ItemType Directory -Path "$base/check-$Format-$([guid]::NewGuid().ToString('N').Substring(0,6))"
try {
$src=New-Item -ItemType Directory -Path "$dir/input"
$null=New-Item -ItemType Directory -Path "$src/folder/sub","$src/folder/empty","$src/dest","$src/moved"
Set-Content "$src/folder/sub/Фото.txt" 'Фото'
Set-Content "$src/alpha.txt" 'abc'
$a="$dir/Test.$Format"
& "$bin/zyl.exe" pack $src.FullName $a | Out-Null
Write-Output $a
$proc=Start-Process "$bin/Zyl.Desktop.exe" -ArgumentList "browse `"$a`"" -PassThru
$act=New-Object -ComObject WScript.Shell
function Get-WindowElements { $w.FindAll(4,[Windows.Automation.Condition]::TrueCondition) }
function Get-ArchiveRow($name) {
  foreach($n in 1..22){
    foreach($el in (Get-WindowElements)){
      if($el.Current.Name -eq $name -and $el.Current.ControlType.ProgrammaticName -in 'ControlType.ListItem','ControlType.Text'){
    $p=$el
    while($p -and $p.Current.ControlType.ProgrammaticName -ne 'ControlType.ListItem'){$p=[Windows.Automation.TreeWalker]::ControlViewWalker.GetParent($p)}
    if($p){return $p}
      }
    }
    Start-Sleep -Milliseconds 200
  }
  throw "missing $name"
}
function Select-Entry($name){
  $r=Get-ArchiveRow $name
  $r.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select()
  $r.SetFocus()
  Start-Sleep -Milliseconds 150
}
Add-Type @'
using System.Runtime.InteropServices;
public static class KeyInput {
    [DllImport("user32")]public static extern bool SetForegroundWindow(System.IntPtr h);
    [DllImport("user32")]public static extern void keybd_event(byte key,byte s,uint flags,int extra);
    [DllImport("user32")]public static extern System.IntPtr GetForegroundWindow();
}
'@
function Send-ArchiveKey($key,$ms=500) {
  if([KeyInput]::GetForegroundWindow() -ne $proc.MainWindowHandle){throw 'not active'}
  Start-Sleep -Milliseconds 120
  if($key.StartsWith('^')){
    [KeyInput]::keybd_event(17,0,0,0)
    if($key.Contains('+')){[KeyInput]::keybd_event(16,0,0,0)}
    $code=[byte][char]$key.ToUpper()[-1]
    [KeyInput]::keybd_event($code,0,0,0)
    Start-Sleep -Milliseconds 95
    [KeyInput]::keybd_event($code,0,2,0)
    [KeyInput]::keybd_event(16,0,2,0)
    [KeyInput]::keybd_event(17,0,2,0)
  }else{[Windows.Forms.SendKeys]::SendWait($key)}
  Start-Sleep -Milliseconds $ms
}
function Read-Archive{
  $rows=(& "$bin/zyl.exe" catalog $a | ConvertFrom-Json)
  Write-Output ($rows.Name -join ',')
}
  Start-Sleep -Seconds 2
  $proc.Refresh()
  if([KeyInput]::GetForegroundWindow() -ne $proc.MainWindowHandle){$act.SendKeys('%');[void][KeyInput]::SetForegroundWindow($proc.MainWindowHandle); Start-Sleep -Milliseconds 300}
  $w=[Windows.Automation.AutomationElement]::FromHandle($proc.MainWindowHandle)
  foreach($mode in 'copy','move'){
    Select-Entry 'alpha.txt'
    (Get-ArchiveRow 'folder').GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).AddToSelection()
    if($mode -eq 'copy'){Send-ArchiveKey '^c';Select-Entry 'dest'}else{Send-ArchiveKey '^x';Select-Entry 'moved'}
    Send-ArchiveKey '{ENTER}'
    Send-ArchiveKey '^v' 2600
    if($mode -eq 'copy'){
      Send-ArchiveKey '^v' 2000
      $null=Get-ArchiveRow 'alpha (2).txt'
      $drop=[Collections.Specialized.StringCollection]::new()
      Set-Content "$dir/Added.txt" "External"
      [void]$drop.Add("$dir\Added.txt")
      [Windows.Forms.Clipboard]::SetFileDropList($drop)
      Send-ArchiveKey '^v' 1800
      $null=Get-ArchiveRow 'Added.txt'
      [Windows.Forms.Clipboard]::Clear()
    }
    Read-Archive
    $null=Get-ArchiveRow 'alpha.txt'
    $null=Get-ArchiveRow 'folder'
    $up=Get-WindowElements | Where-Object {$_.Current.AutomationId -eq 'Up'} | Select-Object -First 1
    $up.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    Start-Sleep -Milliseconds 450
  }
  & "$bin/7z.exe" x "-o$dir/check" $a | Out-Null
  foreach($target in 'dest','moved'){
    foreach($name in 'alpha.txt','folder/sub/Фото.txt'){
      if((Get-FileHash "$src/$name").Hash -ne (Get-FileHash "$dir/check/$target/$name").Hash){throw 'content mismatch'}
    }
    if(!(Test-Path "$dir/check/$target/folder/empty")){throw 'empty folder missing'}
  }
  if((Test-Path "$dir/check/alpha.txt") -or (Test-Path "$dir/check/folder")){throw 'not moved'}
  if(!(Test-Path "$dir/check/dest/folder (2)/empty") -or (Get-Content "$dir/check/dest/Added.txt") -ne "External"){throw 'paste'}
  "PASS $Format copy, repeated paste, external and move"
} finally {
    if($proc -and !$proc.HasExited) {
        [void]$proc.CloseMainWindow()
        if(!$proc.WaitForExit(5000)){throw "Window still open: $dir"}
    }
    $resolved=(Resolve-Path -LiteralPath $dir.FullName).Path
    if([IO.Path]::GetDirectoryName($resolved) -ne $base -or
       $dir.Name -notmatch '^check-(zip|7z)-[0-9a-f]{6}$' -or
       (Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint -or
       (Get-ChildItem -LiteralPath $resolved -Force -Recurse -Attributes ReparsePoint)) {
        throw "Unexpected test tree $resolved"
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
