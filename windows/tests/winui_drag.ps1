# Проверяет перенос между окном WinUI и Проводником в отдельном рабочем каталоге.
# Запускайте в отдельном pwsh -STA с интерактивным экраном. Тест управляет мышью.
# Сценарии 1–6 проверяют файл, два файла, папку, две папки, смесь и архив.
param(
    [Parameter(Mandatory)][string]$Desktop,
    [ValidateSet('zip','7z')][string]$Format='zip',
    [ValidateRange(1,6)][int]$Case=1
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,UIAutomationClientsideProviders,System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class DragInput {
 [DllImport("user32")]public static extern IntPtr GetForegroundWindow();
 [DllImport("user32")]public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32")]public static extern void mouse_event(uint f,uint x,uint y,uint data,UIntPtr extra);
 [DllImport("user32")]public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32")]public static extern bool SetWindowPos(IntPtr h,IntPtr order,int x,int y,int width,int height,uint flags);
 [DllImport("user32")]public static extern bool SetProcessDPIAware();

}
'@
[void][DragInput]::SetProcessDPIAware()
$screen=[Windows.Forms.Screen]::PrimaryScreen.Bounds
if($screen.Width -lt 2240 -or $screen.Height -lt 900){throw 'Requires a 2240 x 900 desktop or larger'}
$bin=(Resolve-Path -LiteralPath $Desktop).Path
$build=(Resolve-Path -LiteralPath "$PSScriptRoot/../../build").Path
if((Get-Item $build).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Unexpected build path'}
$any=[Windows.Automation.Condition]::TrueCondition

$shell=New-Object -ComObject Shell.Application
$activate=New-Object -ComObject WScript.Shell

$root=New-Item -ItemType Directory -Path "$build/run-$Format-$Case-$([guid]::NewGuid().ToString('N').Substring(0,5))"
try {
$src=New-Item -ItemType Directory -Path "$root/source"
$out=New-Item -ItemType Directory -Path "$root/out"
$seed=New-Item -ItemType Directory -Path "$root/seed"
Set-Content "$seed/zzz.txt" 'initial'
$names=@(switch ($Case){1{'alpha.txt'} 2{'alpha.txt';'beta.bin'} 3{'FolderA'} 4{'FolderA';'FolderB'} 5{'FolderA';'alpha.txt';'beta.bin'} 6{'inner.zip'}})
foreach($name in $names){
 if($name.StartsWith('Folder')){
  $null=New-Item -ItemType Directory -Path "$src/$name/Inside","$src/$name/Empty"
  Set-Content "$src/$name/Inside/leaf.txt" "$name leaf"
 }elseif($name -eq 'inner.zip'){ & "$bin/zyl.exe" pack $seed.FullName "$src/$name" | Out-Null }
 else{Set-Content "$src/$name" "Contents $name"}
}
$archive="$root/proof.$Format"
& "$bin/zyl.exe" pack $seed.FullName $archive | Out-Null
if($LASTEXITCODE){throw 'pack'}
function Find-ItemRow($h,$name) {
 $view=[Windows.Automation.AutomationElement]::FromHandle([intptr]$h)
 foreach($attempt in 1..18){
  try{$items=$view.FindAll(4,$any)}catch{Start-Sleep -Milliseconds 170;$view=[Windows.Automation.AutomationElement]::FromHandle([intptr]$h);continue}
  foreach($el in $items){
   if($el.Current.Name -in @($name,[IO.Path]::GetFileNameWithoutExtension($name)) -and $el.Current.ControlType.ProgrammaticName -in 'ControlType.ListItem','ControlType.DataItem','ControlType.Text'){return $el}
  }
  Start-Sleep -Milliseconds 160
 }
 $items|ForEach-Object {"$($_.Current.ControlType.ProgrammaticName) $($_.Current.AutomationId) $($_.Current.Name) $($_.Current.BoundingRectangle)"} | Set-Content "$root/uia.txt"
 throw "Row missing $name"
}
function Set-ActiveWindow($h){
 if([DragInput]::GetForegroundWindow() -ne $h){$activate.SendKeys('%')}
 [void][DragInput]::SetForegroundWindow($h)
 Start-Sleep -Milliseconds 300
 if([DragInput]::GetForegroundWindow() -ne $h){throw 'Focus'}
}
# Проводник и Zyl используют разные отступы перед именем.
function Invoke-FileDrag($rect,[int]$endX,[int]$endY){
 $x=[int]$rect.Left+$(if($endX -lt 800){84}else{45});$y=[int]($rect.Top+$rect.Height/2)
 [void][DragInput]::SetCursorPos($x,$y);Start-Sleep -Milliseconds 80
 [DragInput]::mouse_event(2,0,0,0,0);Start-Sleep -Milliseconds 120
 try {
  foreach($i in 1..22){
   $px=[int](($x+($endX-$x)*$i/22)*65536/$screen.Width)
   $py=[int](($y+($endY-$y)*$i/22)*65536/$screen.Height)
   [DragInput]::mouse_event(32769,$px,$py,0,0)
   Start-Sleep -Milliseconds 34
  }
  Start-Sleep -Milliseconds 240
  $position=[Windows.Forms.Cursor]::Position
  if([math]::Abs($position.X-$endX) -gt 10 -or [math]::Abs($position.Y-$endY) -gt 10){
   $activate.SendKeys("{ESC}")
   throw "Pointer moved"
  }
 }
 finally{[DragInput]::mouse_event(4,0,0,0,0)}
}
 Write-Output $root.FullName
 $shell.Explore($src.FullName)
 foreach($i in 1..40){Start-Sleep -Milliseconds 125;$explorer=$shell.Windows()|Where-Object {$_.Document.Folder.Self.Path -eq $src.FullName}|Select-Object -Last 1;if($explorer){break}}
 if(!$explorer){throw 'Explorer'}
 $browser=Start-Process "$bin/Zyl.Desktop.exe" -ArgumentList "browse `"$archive`"" -PassThru
 foreach($i in 1..60){Start-Sleep -Milliseconds 120;$browser.Refresh();if($browser.MainWindowHandle -ne [intptr]::Zero -and $browser.MainWindowTitle){break}}
 $bw=$browser.MainWindowHandle;$ew=[intptr]$explorer.HWND
 Write-Output "hwnd $bw $ew"; if($bw -eq [intptr]::Zero){throw 'Zyl window'}
 [void][DragInput]::SetWindowPos($ew,0,20,70,760,800,0)
 [void][DragInput]::SetWindowPos($bw,0,810,70,1420,800,0)
 Start-Sleep -Milliseconds 1100
 $null=Find-ItemRow $bw 'zzz.txt'
 Set-ActiveWindow $ew
 $explorer.Document.CurrentViewMode=4
 Start-Sleep -Milliseconds 450
 foreach($n in $names){$it=Find-ItemRow $ew $n;Write-Output "select $n";$p=$it.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern); if($n -eq $names[0]){$p.Select()}else{$p.AddToSelection()}}
 Start-Sleep -Milliseconds 200
 $row=Find-ItemRow $ew $names[0];
 Write-Output "Import $($row.Current.BoundingRectangle) "
 Invoke-FileDrag $row.Current.BoundingRectangle 1390 516
 Start-Sleep -Milliseconds 1400
 $null=Find-ItemRow $bw $names[0]
 $entries=(& "$bin/zyl.exe" catalog $archive | ConvertFrom-Json)
 if('zzz.txt' -notin $entries.Name){throw 'Original entry missing'}
 if(@(Get-ChildItem $src).Count -ne $names.Count){throw 'Source changed'}
 [void]$explorer.Navigate2($out.FullName); for($i=0;$i -lt 50;$i++){if($explorer.Document.Folder.Self.Path -eq $out.FullName){break}; Start-Sleep -Milliseconds 100}; if($explorer.Document.Folder.Self.Path -ne $out.FullName){throw "Navigate failed"}
 Start-Sleep -Milliseconds 700
 Set-ActiveWindow $bw
 foreach($n in $names){
  $row=Find-ItemRow $bw $n
  while($row -and $row.Current.ControlType.ProgrammaticName -ne 'ControlType.ListItem'){$row=[Windows.Automation.TreeWalker]::ControlViewWalker.GetParent($row)}
  $pat=$row.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern)
  if ($n -eq $names[0]){$pat.Select();$rect=$row.Current.BoundingRectangle}else{$pat.AddToSelection()}
 }
 Start-Sleep -Milliseconds 300
 Write-Output "Export $rect"
 Invoke-FileDrag $rect 530 540; Start-Sleep -Milliseconds 500;
 foreach($i in 1..50){Start-Sleep -Milliseconds 100;if(@(Get-ChildItem $out).Count -eq $names.Count){break}}
 Start-Sleep -Milliseconds 500
 foreach($file in Get-ChildItem -LiteralPath $src -Recurse){
  $dest=$out.FullName+$file.FullName.Substring($src.FullName.Length)
  if(!(Test-Path -LiteralPath $dest)){throw "Missing $dest"}
  if(!$file.PSIsContainer -and (Get-FileHash -LiteralPath $file.FullName).Hash -ne (Get-FileHash -LiteralPath $dest).Hash){throw 'Content'}
 }
 if(@(Get-ChildItem $out).Count -ne $names.Count){throw 'Extra'}
 Write-Output "PASS $Format $Case"
}finally{
 if($browser -and !$browser.HasExited){[void]$browser.CloseMainWindow();[void]$browser.WaitForExit(4000)}
 if($explorer -and $explorer.Document.Folder.Self.Path -in @($src.FullName,$out.FullName)){$explorer.Quit()}

 $resolved=(Resolve-Path -LiteralPath $root.FullName).Path
 if([IO.Path]::GetDirectoryName($resolved) -ne $build -or $root.Name -notmatch '^run-(zip|7z)-[1-6]-[a-f0-9]{5}$'){
  throw "Unexpected test path $resolved"
 }
 if(((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
    (Get-ChildItem -LiteralPath $resolved -Force -Recurse -Attributes ReparsePoint)){
  throw 'Unexpected link in test directory'
 }
 Remove-Item -LiteralPath $resolved -Recurse -Force
}
