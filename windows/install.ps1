# Устанавливает нативную сборку Zyl и регистрирует команды Проводника Windows.
param([string]$Go="go",[switch]$UseBuild)
$ErrorActionPreference="Stop"
$repo=Split-Path $PSScriptRoot -Parent
Push-Location $repo
try {
    if(!$UseBuild){ & "$PSScriptRoot/Desktop/build.ps1" -Go $Go }
    $package=(Resolve-Path build/Zyl.WinUI).Path
    $destination=(New-Item -ItemType Directory -Force "$env:LOCALAPPDATA/Programs/Zyl").FullName
    foreach($item in Get-ChildItem $package){
        $target=Join-Path $destination $item.Name
        if(!$item.PSIsContainer -and (Test-Path -LiteralPath $target -PathType Leaf) -and
            (Get-FileHash -LiteralPath $target).Hash -eq (Get-FileHash -LiteralPath $item.FullName).Hash){continue}
        try {
            Copy-Item -LiteralPath $item.FullName -Destination $destination -Recurse -Force -ErrorAction Stop
        } catch [System.IO.IOException] {
            if ($item.Name -notin 'Zyl.Desktop.exe','Zyl.Progress.exe','Zyl.Shell.dll' -or !(Test-Path -LiteralPath $target)) { throw }
            # Windows разрешает переименовать загруженный модуль. Открытые архивы продолжат работу в прежнем процессе.
            $backupPath = Join-Path $destination ($item.Name + '.' + [guid]::NewGuid() + '.previous')
            Move-Item -LiteralPath $target -Destination $backupPath
            try { Copy-Item -LiteralPath $item.FullName -Destination $target -ErrorAction Stop }
            catch { Move-Item -LiteralPath $backupPath -Destination $target -Force; throw }
        }
    }
    Get-ChildItem -LiteralPath $destination -File -Filter '*.previous' | Where-Object {
        $_.Name -match '^Zyl\.(Desktop\.exe|Progress\.exe|Shell\.dll)\.[0-9a-f-]{36}\.previous$'
    } | ForEach-Object {
        try { Remove-Item -LiteralPath $_.FullName -ErrorAction Stop }
        catch { Write-Verbose "Занятый прежний модуль будет удалён при следующем обновлении: $($_.Exception.Message)" }
    }
    $exe = Join-Path $destination "Zyl.Desktop.exe"
    $process = Start-Process $exe -ArgumentList "--register" -Wait -PassThru -WindowStyle Hidden
    if ($process.ExitCode) { throw "Ошибка регистрации команд Проводника." }
    $menu = [Environment]::GetFolderPath("Programs")
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $menu "Zyl.lnk"))
    $link.TargetPath = $exe
    $link.IconLocation = (Join-Path $destination "Assets/Zyl.ico") + ",0"
    $link.WorkingDirectory = $destination
    $link.Save()
    # Ярлык сохраняется после регистрации типов. Обновляем также кэш самих объектов
    # оболочки, чтобы открытые окна увидели замену ресурсов по прежнему пути.
    if (-not ('Zyl.Install.ShellIcons' -as [type])) {
        Add-Type -Namespace Zyl.Install -Name ShellIcons -MemberDefinition @'
            [System.Runtime.InteropServices.DllImport("shell32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode, ExactSpelling = true)]
            public static extern void SHChangeNotify(int eventId, uint flags, string path, System.IntPtr unused);
'@
    }
    foreach ($iconOwner in @($exe, $link.FullName)) {
        [Zyl.Install.ShellIcons]::SHChangeNotify(0x2000, 0x0005, $iconOwner, [IntPtr]::Zero)
    }
    # Старые управляемые файлы сохраняются за пределами активной установки для отката.
    $old=Get-ChildItem -LiteralPath $destination -File | Where-Object {
        if(Test-Path -LiteralPath (Join-Path $package $_.Name)){return $false}
        $_.Name -like 'Microsoft.*.dll' -or $_.Name -in @('App.xbf','WinRT.Runtime.dll','WebView2Loader.dll','System.Numerics.Tensors.dll','Zyl.Desktop.dll','Zyl.Desktop.pdb','Zyl.Desktop.pri','Zyl.Desktop.deps.json','Zyl.Desktop.runtimeconfig.json')
    }
    if($old){
        $backup=New-Item -Type Directory -Path (Join-Path "$env:LOCALAPPDATA/Zyl" ("WinUI-backup-"+[guid]::NewGuid()))
        foreach($item in $old){Move-Item -LiteralPath $item.FullName -Destination $backup.FullName}
    }
    Write-Output $exe
} finally { Pop-Location }
