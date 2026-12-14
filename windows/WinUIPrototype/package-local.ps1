# Создаёт локальный или магазинный MSIX для Windows 11 из автономной сборки WinUI.
# Отдельная идентичность оставляет канал обновления Store за опубликованным пакетом.
param([string]$Source = "build/Zyl.WinUI",[string]$Repack,[switch]$Store)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path "$PSScriptRoot/../..").Path
if($Store -and $Repack){throw 'Store packages require a clean stage'}
$arch=if($env:VSCMD_ARG_TGT_ARCH -eq 'arm64'){'arm64'}else{'x64'}
$suffix=if($arch -eq 'arm64'){'-arm64'}else{''}
$sourceDir = (Resolve-Path $Source).Path
$stage = if($Repack){(Resolve-Path $Repack).Path}else{(New-Item -ItemType Directory "$repo/build/local-$([guid]::NewGuid())").FullName}
$kit = (Get-Command makeappx.exe).Source
$makepri = Join-Path (Split-Path $kit) "makepri.exe"
if($Repack){
    Copy-Item "$sourceDir/Zyl.Desktop.exe" $stage -Force
} else {
Get-ChildItem $sourceDir -Exclude 'resources*.pri','Zyl.Progress.exe','Zyl.Shell.dll','Identity' | Copy-Item -Destination $stage -Recurse
Push-Location $stage
try {
    & cl.exe /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /DZYL_STORE_BUILD /DZYL_WINUI /LD "$repo/windows/Shell/ExplorerCommand.cpp" /link /OUT:Zyl.Shell.dll "/DEF:$repo/windows/Shell/ExplorerCommand.def" windowscodecs.lib user32.lib gdi32.lib shell32.lib ole32.lib shlwapi.lib advapi32.lib runtimeobject.lib oleaut32.lib
    if ($LASTEXITCODE) {throw 'Shell'}
    Remove-Item -LiteralPath ExplorerCommand.obj,ExplorerCommand.exp,ExplorerCommand.lib -ErrorAction Stop
} finally {Pop-Location}
}
[xml]$doc = Get-Content "$repo/windows/Store/AppxManifest.xml" -Raw
$pkg = $doc.Package
$pkg.Identity.ProcessorArchitecture = $arch
if(!$Store){
$pkg.Identity.Name = 'Zyl.WinUI.Local'
$pkg.Identity.Publisher = 'CN=Zyl Local, OID.2.25.311729368913984317654407730594956997722=1'
# Имя берём из общего манифеста. Ревизия нужна для обновления локального MSIX без удаления данных.
if ($pkg.Identity.Version -eq '1.6.1.0') { $pkg.Identity.Version = '1.6.1.1' }
}
# У действий уведомлений свой протокол, чтобы повторная активация попала в нужное задание.
$uap = $pkg.GetNamespaceOfPrefix('uap')
$action = $doc.CreateElement('uap','Extension',$uap)
$action.SetAttribute('Category','windows.protocol')
$protocol = $doc.CreateElement('uap','Protocol',$uap)
$scheme=if($Store){'zyl-transfer'}else{'zyl-local-transfer'}
$protocol.SetAttribute('Name',$scheme)
[void]$action.AppendChild($protocol)
[void]$pkg.Applications.Application.Extensions.AppendChild($action)
if(!$Store){$pkg.Dependencies.TargetDeviceFamily.MinVersion = '10.0.22000.0'}
# Регистрируем только те классы, которые вошли в локальную сборку Windows App SDK.
[xml]$runtime = Get-Content "$repo/build/winui-obj$suffix/WinRT.manifest" -Raw
$extensions = $doc.CreateElement('Extensions',$pkg.NamespaceURI)
foreach ($dll in $runtime.assembly.file) {
    if (!(Test-Path -LiteralPath "$stage/$($dll.name)")) { Write-Verbose "Skipped $($dll.name)"; continue }
    $ext = $doc.CreateElement('Extension',$pkg.NamespaceURI)
    $ext.SetAttribute('Category','windows.activatableClass.inProcessServer')
    $server = $doc.CreateElement('InProcessServer',$pkg.NamespaceURI)
    $path = $doc.CreateElement('Path',$pkg.NamespaceURI)
    $path.InnerText = $dll.name
    [void]$server.AppendChild($path)
    foreach ($entry in $dll.activatableClass) {
        $class = $doc.CreateElement('ActivatableClass',$pkg.NamespaceURI)
        $class.SetAttribute('ActivatableClassId',$entry.name)
        $class.SetAttribute('ThreadingModel',$entry.threadingModel)
        [void]$server.AppendChild($class)
    }
    [void]$ext.AppendChild($server)
    [void]$extensions.AppendChild($ext)
}
[void]$pkg.AppendChild($extensions)
$doc.Save("$stage/AppxManifest.xml")
# Индексируем только ресурсы приложения и PRI платформы, исключая повторную индексацию XAML.
$pri=(New-Item -ItemType Directory "$repo/build/pri-$([guid]::NewGuid())").FullName
Copy-Item "$stage/Assets","$stage/Microsoft*.pri","$stage/AppxManifest.xml" $pri -Recurse
& "$repo/windows/Store/BuildIcons.ps1" -Stage $pri -MakePri $makepri
Copy-Item "$pri/resources*.pri" $stage -Force
Copy-Item "$pri/Assets/*" "$stage/Assets" -Force
$target = "$repo/build/Zyl-$($pkg.Identity.Version)-WinUI-$arch.msix"
if($Store){
    $destination = New-Item -ItemType Directory -Force "$repo/build/store"
    $target = "$destination/Zyl-$($pkg.Identity.Version)-Store-$arch.msix"
}
& $kit pack /d $stage /p $target /o
if ($LASTEXITCODE) {throw 'MakeAppx'}
Get-Item $target
