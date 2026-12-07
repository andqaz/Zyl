# Проверяет перенос мышью в обе стороны между Проводником и просмотрщиком, затем удаление из архива.
param([ValidateSet('zip','7z')][string]$Format='zip')
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,UIAutomationClientsideProviders,System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class DragInput {
 [DllImport("user32")]public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32")]public static extern void mouse_event(uint f,uint x,uint y,uint data,UIntPtr extra);
 [DllImport("user32")]public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32")]public static extern bool SetWindowPos(IntPtr h,IntPtr order,int x,int y,int width,int height,uint flags);
 [DllImport("user32")]public static extern bool SetProcessDPIAware();
 [DllImport("user32")]public static extern IntPtr GetLastActivePopup(IntPtr h);
 [DllImport("user32")]public static extern bool PostMessage(IntPtr h,uint msg,IntPtr wp,IntPtr lp);
}
'@
[void][DragInput]::SetProcessDPIAware()
$desktop=[Windows.Automation.AutomationElement]::RootElement
$any=[Windows.Automation.Condition]::TrueCondition
$null=$desktop.FindAll(2,$any)
$shell=New-Object -ComObject Shell.Application
$activate=New-Object -ComObject WScript.Shell
$bin="$env:LOCALAPPDATA/Programs/Zyl"
$root=New-Item -Type Directory (Join-Path $env:TEMP ("ZylDrag-"+[guid]::NewGuid()))

function Row($handle,$name){
 $view=[Windows.Automation.AutomationElement]::FromHandle([intptr]$handle)
 foreach($attempt in 1..35){
 $entry=$view.FindAll(4,$any)|Where-Object {$_.Current.Name -in @($name,[IO.Path]::GetFileNameWithoutExtension($name)) -and $_.Current.ControlType.ProgrammaticName -in 'ControlType.ListItem','ControlType.DataItem'}|Select-Object -First 1
 if($entry){return $entry.Current.BoundingRectangle}
 Start-Sleep -Milliseconds 120
 };throw "Не найдена строка $name"
}

function Drag($rect,[int]$endX,[int]$endY){
 $x=[int]$rect.Left+20;$y=[int]($rect.Top+$rect.Height/2)
 [void][DragInput]::SetCursorPos($x,$y);Start-Sleep -Milliseconds 80
 [DragInput]::mouse_event(2,0,0,0,0);Start-Sleep -Milliseconds 120
 try{foreach($i in 1..22){[void][DragInput]::SetCursorPos([int]($x+($endX-$x)*$i/22),[int]($y+($endY-$y)*$i/22));Start-Sleep -Milliseconds 34};Start-Sleep -Milliseconds 200}
 finally{[DragInput]::mouse_event(4,0,0,0,0)}
}
try{
 $in=New-Item -Type Directory "$root/input";$dir=New-Item -Type Directory "$in/Папка";Set-Content "$dir/данные.txt" 'payload'
 $src=New-Item -Type Directory "$root/source";Set-Content "$src/proof.txt" 'exported'
 $archive="$root/example.$Format";& "$bin/zyl.exe" pack $src.FullName $archive|Out-Null
 $shell.Explore($in.FullName)
 foreach($i in 1..35){Start-Sleep -Milliseconds 120;$explorer=$shell.Windows()|Where-Object {$_.Document.Folder.Self.Path -eq $in.FullName}|Select-Object -Last 1;if($explorer){break}}
 if(!$explorer){throw 'Explorer'}
 $browser=Start-Process "$bin/Zyl.Desktop.exe" -ArgumentList "browse `"$archive`"" -PassThru
 foreach($i in 1..35){Start-Sleep -Milliseconds 100;$browser.Refresh();if($browser.MainWindowTitle -like "*example.$Format*"){break}}
 $bw=$browser.MainWindowHandle;$ew=[intptr]$explorer.HWND
 [void][DragInput]::SetWindowPos($ew,-1,20,70,720,620,0)
 [void][DragInput]::SetWindowPos($bw,-1,760,70,980,620,0)
 $activate.SendKeys('%');[void][DragInput]::SetForegroundWindow($ew)
 Start-Sleep -Milliseconds 300
 Drag (Row $ew 'Папка') 1230 530
 $new=Row $bw 'Папка'
 $payload=& "$bin/zyl.exe" read $archive 'Папка/данные.txt';if($payload -ne 'payload'){throw 'Import'}
 $activate.SendKeys('%');[void][DragInput]::SetForegroundWindow($bw)
 Drag (Row $bw 'proof.txt') 450 520
 foreach($i in 1..50){Start-Sleep -Milliseconds 140;if(Test-Path "$in/proof.txt"){break}}
 if((Get-FileHash "$in/proof.txt").Hash -ne (Get-FileHash "$src/proof.txt").Hash){throw 'Export'}
 $activate.SendKeys('%');[void][DragInput]::SetForegroundWindow($bw)
 $list=[Windows.Automation.AutomationElement]::FromHandle($bw)
 $row=$list.FindAll(4,$any)|Where-Object {$_.Current.Name -eq 'Папка' -and $_.Current.ControlType.ProgrammaticName -in 'ControlType.ListItem','ControlType.DataItem'}|Select-Object -First 1
 $row.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select()
 [void][DragInput]::PostMessage($bw,273,337,0)
 foreach($attempt in 1..25){Start-Sleep -Milliseconds 100;$dialog=[DragInput]::GetLastActivePopup($bw);if($dialog -ne $bw){break}}
 if(!$dialog -or $dialog -eq $bw){throw 'Нет подтверждения удаления'}
 [void][DragInput]::PostMessage($dialog,273,6,0)
 foreach($i in 1..50){Start-Sleep -Milliseconds 100;$entries=(& "$bin/zyl.exe" catalog $archive|ConvertFrom-Json);if($entries.Count -eq 1){break}}
 if(@($entries.Name) -notcontains 'proof.txt' -or @($entries.Name).Count -ne 1){ $messages=$desktop.FindAll(4,$any) | Where-Object {$_.Current.ProcessId -eq $browser.Id -and $_.Current.ControlType.ProgrammaticName -in 'ControlType.Window','ControlType.Text'}; throw ("Delete: "+ ($entries.Name -join ', ')+"; "+($messages.Current.Name -join ' | ')) }
 $first=Join-Path $root 'one.txt';$second=Join-Path $root 'two.txt'
 Set-Content $first 'one';Set-Content $second 'two'
 foreach($attempt in 1..80){
   $button=$list.FindAll(4,$any)|Where-Object {$_.Current.AutomationId -eq '336'}|Select-Object -First 1
   $oldRow=$list.FindAll(4,$any)|Where-Object {$_.Current.Name -eq 'Папка'}
   if($button -and $button.Current.IsEnabled -and !$oldRow){break}
   Start-Sleep -Milliseconds 100
 }
 [void][DragInput]::PostMessage($bw,273,336,0)
 foreach($attempt in 1..35){Start-Sleep -Milliseconds 100;$dialog=[DragInput]::GetLastActivePopup($bw);if($dialog -ne $bw){break}}
 if(!$dialog -or $dialog -eq $bw){throw 'Нет окна выбора файлов'}
 $picker=[Windows.Automation.AutomationElement]::FromHandle($dialog)
 foreach($attempt in 1..40){
   $fileName=$picker.FindAll(4,$any)|Where-Object {$_.Current.ControlType.ProgrammaticName -eq 'ControlType.Edit' -and $_.Current.AutomationId -in '1148','1001'}|Select-Object -Last 1
   if($fileName){break};Start-Sleep -Milliseconds 150
 }
 if(!$fileName){throw 'Нет поля имени файла'}
 $fileName.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue(('"'+$first+'" "'+$second+'"'))
 [void][DragInput]::PostMessage($dialog,273,1,0)
 $null=Row $bw 'two.txt'
 foreach($name in 'one','two'){
   if((& "$bin/zyl.exe" read $archive "$name.txt") -ne $name){throw "Ошибка добавления $name"}
 }
 "OK $Format Explorer → Zyl: folder; Zyl → Explorer: file; delete and refresh; multi-file picker"
}finally{
 if($browser -and !$browser.HasExited){[void]$browser.CloseMainWindow();if(!$browser.WaitForExit(4000)){$browser.Kill();$browser.WaitForExit()}}
 if($explorer){$explorer.Quit()}
 if($root.Parent.FullName -eq [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()) -and $root.Name -like 'ZylDrag-*'){Remove-Item -LiteralPath $root.FullName -Recurse -Force}
}
