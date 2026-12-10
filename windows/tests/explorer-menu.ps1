# Открывает реальный Проводник в изолированной папке и вызывает команды из контекстного меню Windows 11.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class MenuInput {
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
"Тексеру" | Set-Content -LiteralPath $file

function Invoke-VisibleCommand([string]$filename,[string]$label,[string]$alsoSelect) {
    $item=$window.Document.Folder.ParseName($filename)
    $window.Document.SelectItem($item,29)
    if ($alsoSelect) { $window.Document.SelectItem($window.Document.Folder.ParseName($alsoSelect), 1) }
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
    if(!($items|Where-Object {$_.Current.Name -match 'Показать дополнительные параметры|Show more options'})){throw "Ожидалось основное меню Windows 11"}
    if(!$cmd){
        $group=$items|Where-Object {$_.Current.Name -eq 'Zyl'}|Select-Object -First 1
        if($group){
            $bounds=$group.Current.BoundingRectangle
            [void][MenuInput]::SetCursorPos([int]($bounds.Left+$bounds.Width/2),[int]($bounds.Top+$bounds.Height/2))
            [MenuInput]::mouse_event(2,0,0,0,0)
            [MenuInput]::mouse_event(4,0,0,0,0)
            foreach($attempt in 1..8){
                Start-Sleep -Milliseconds 200
                $items=$desktop.FindAll(4,$menuItems)|Where-Object {!$_.Current.IsOffscreen}
                $cmd=$items|Where-Object {$_.Current.Name -eq $label}|Select-Object -First 1
                if($cmd){break}
            }
        }
    }
    if(!$cmd){throw ("Команда отсутствует: "+($items.Current.Name -join ' | '))}
    $button=$cmd.Current.BoundingRectangle
    [void][MenuInput]::SetCursorPos([int]($button.Left+$button.Width/2),[int]($button.Top+$button.Height/2))
    [MenuInput]::mouse_event(2,0,0,0,0)
    [MenuInput]::mouse_event(4,0,0,0,0)
    Write-Output "Проводник: $label"
}
try {
    [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
    $shell.Explore($source.FullName)
    foreach($attempt in 1..30){
        Start-Sleep -Milliseconds 200
        $window=$shell.Windows() | Where-Object {$_.Document.Folder.Self.Path -eq $source.FullName} | Select-Object -Last 1
        if($window){break}
    }
    if(!$window){throw 'Окно Проводника не открылось'}
    $registry='HKCU:\Software\Classes'
    $create=(Get-Item "$registry/AllFilesystemObjects/shell/Zyl.Create").GetValue('')
    $browse=(Get-Item "$registry/SystemFileAssociations/.zip/shell/Zyl.Browse").GetValue('')
    $extract=(Get-Item "$registry/SystemFileAssociations/.zip/shell/Zyl.Extract").GetValue('')
    Invoke-VisibleCommand ([IO.Path]::GetFileName($file)) $create
    foreach($attempt in 1..50){
        Start-Sleep -Milliseconds 200
        $archive=Get-ChildItem $source.FullName -File | Where-Object {$_.Extension -in '.zip','.7z'} | Select-Object -First 1
        if($archive){break}
    }
    if(!$archive){throw 'Архив не создан'}
    Start-Sleep -Milliseconds 500
    $window.Refresh()
    Start-Sleep -Milliseconds 500
    $otherExt=if($archive.Extension -eq '.zip'){'.7z'}else{'.zip'}
    $other=Join-Path $source.FullName ("second"+$otherExt)
    & "$env:LOCALAPPDATA/Programs/Zyl/zyl.exe" pack $file $other | Out-Null
    if($LASTEXITCODE){throw 'Не создан второй архив для проверки'}
    foreach($path in $archive.FullName,$other){
        $window.Refresh()
        Start-Sleep -Milliseconds 500
        $name=[IO.Path]::GetFileName($path)
        Invoke-VisibleCommand $name $browse
        $listed=$false
        foreach($attempt in 1..40){
            Start-Sleep -Milliseconds 200
            $browser=Get-Process Zyl.Desktop -ErrorAction SilentlyContinue | Where-Object MainWindowTitle -eq ($name+' — Zyl') | Select-Object -First 1
            if($browser){
                $view=[System.Windows.Automation.AutomationElement]::FromHandle($browser.MainWindowHandle)
                if($view.FindAll(4,$any) | Where-Object {$_.Current.Name -eq 'Zyl-menu-proof.txt'}) {$listed=$true;break}
            }
        }
        if(!$listed){throw "Win32 не показал содержимое: $name"}
        [void]$browser.CloseMainWindow()
        Write-Output "Win32 показал исходный файл внутри $name"
        Invoke-VisibleCommand $name $extract
        $unpacked=Join-Path $source.FullName (([IO.Path]::GetFileNameWithoutExtension($name))+'/Zyl-menu-proof.txt')
        foreach($attempt in 1..50){
            if(Test-Path -LiteralPath $unpacked){break}
            Start-Sleep -Milliseconds 150
        }
        if((Get-FileHash -LiteralPath $unpacked).Hash -ne (Get-FileHash -LiteralPath $file).Hash){throw "Ошибка распаковки $name"}
        Write-Output "Проверена распаковка $name"
    }
    $folder=New-Item -ItemType Directory (Join-Path $source.FullName 'ZylFolder')
    Copy-Item -LiteralPath $file -Destination $folder.FullName
    $window.Refresh()
    Start-Sleep -Milliseconds 400
    Invoke-VisibleCommand $folder.Name $create ([IO.Path]::GetFileName($file))
    foreach($attempt in 1..60) {
        Start-Sleep -Milliseconds 150
        $combined=Get-ChildItem $source.FullName -File | Where-Object BaseName -eq $source.Name | Select-Object -First 1
        if ($combined) {break}
    }
    if (!$combined) {throw 'Для смешанного выделения не создан общий архив'}
    $contents = & "$env:ProgramFiles/7-Zip/7z.exe" l -slt $combined.FullName
    foreach ($member in 'Zyl-menu-proof.txt','ZylFolder\Zyl-menu-proof.txt') {
        if ("Path = $member" -notin $contents) {throw "Отсутствует $member"}
    }
    Write-Output 'Проверен общий архив файла и папки'
    Invoke-VisibleCommand $folder.Name $create
    foreach($attempt in 1..40){
        Start-Sleep -Milliseconds 200
        if(Get-ChildItem $source.FullName -File | Where-Object BaseName -eq $folder.Name){Write-Output 'Проводник создал архив папки';return}
    }
    throw 'Архив папки не создан' 
} finally {
    if($browser){[void]$browser.CloseMainWindow()}
    if($window){$window.Quit()}
    $actual=[IO.Path]::GetFullPath($source.FullName)
    if([IO.Path]::GetDirectoryName($actual) -eq [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()) -and $source.Name -like 'ZylExplorer-*'){Remove-Item -LiteralPath $actual -Recurse -Force}
}
