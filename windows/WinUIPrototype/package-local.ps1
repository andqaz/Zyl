# Создаёт локальный или магазинный MSIX для Windows 11 из автономной сборки WinUI.
# Отдельная идентичность оставляет канал обновления Store за опубликованным пакетом.
param([string]$Source = "build/Zyl.WinUI",[string]$Repack,[switch]$Store,[switch]$Isolated,
      [switch]$RequestElevation,[string]$OutputDirectory,[uint16]$LocalRevision=0)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path "$PSScriptRoot/../..").Path
if($RequestElevation -and !$Store){throw 'RequestElevation is only for a separate Store submission'}
if($Store -and $Isolated){throw 'Isolated is only available for local packages'}
if($Store -and $Repack){throw 'Store packages require a clean stage'}
if($Store -and $LocalRevision){throw 'LocalRevision applies to local test packages only'}
$arch=if($env:VSCMD_ARG_TGT_ARCH -eq 'arm64'){'arm64'}else{'x64'}
$suffix=if($arch -eq 'arm64'){'-arm64'}else{''}
$sourceDir = (Resolve-Path $Source).Path
$stage = if($Repack){(Resolve-Path $Repack).Path}else{(New-Item -ItemType Directory "$repo/build/local-$([guid]::NewGuid())").FullName}
$kit = (Get-Command makeappx.exe).Source
$makepri = Join-Path (Split-Path $kit) "makepri.exe"
if($Repack){
    Copy-Item "$sourceDir/Zyl.Desktop.exe" $stage -Force
} else {
Get-ChildItem $sourceDir -Exclude 'AsyncProbe.exe','StoreOutputProbe.exe','Zyl.Publish.exe','resources*.pri','Zyl.Progress.exe','Zyl.Shell.dll','Identity' | Copy-Item -Destination $stage -Recurse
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
if($LocalRevision){$pkg.Identity.Version = ([version]$pkg.Identity.Version).ToString(3) + ".$LocalRevision"}
}
# По умолчанию в Store остаётся выбор доступной папки. Для отдельной заявки
# с обоснованием allowElevation собираем тот же помощник, что и в локальном MSIX.
if(!$Store -or $RequestElevation){
$cap = $doc.CreateElement('rescap','Capability',$pkg.GetNamespaceOfPrefix('rescap'))
$cap.SetAttribute('Name','allowElevation')
[void]$pkg.Capabilities.AppendChild($cap)
Push-Location $stage
try {
    & cl.exe /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /DUNICODE /D_UNICODE /DNOMINMAX "$repo/windows/Publish/Main.cpp" /Fe:Zyl.Publish.exe /link /SUBSYSTEM:WINDOWS advapi32.lib shell32.lib runtimeobject.lib ole32.lib oleaut32.lib
    if ($LASTEXITCODE) {throw 'Zyl.Publish'}
    Remove-Item -LiteralPath Main.obj
} finally {Pop-Location}
}
# У действий уведомлений свой протокол, чтобы повторная активация попала в нужное задание.
$uap = $pkg.GetNamespaceOfPrefix('uap')
$appExtensions = $pkg.Applications.Application.Extensions
if($Isolated){
    # Не регистрируем вторые команды Проводника, ассоциации и COM-классы поверх Store.
    $pkg.Properties.DisplayName = 'Zyl (Test)'
    $app = $pkg.Applications.Application
    $app.GetElementsByTagName('VisualElements',$uap).Item(0).SetAttribute('DisplayName','Zyl (Test)')
    $appExtensions.RemoveAll()
}
$action = $doc.CreateElement('uap','Extension',$uap)
$action.SetAttribute('Category','windows.protocol')
$protocol = $doc.CreateElement('uap','Protocol',$uap)
$scheme=if($Store){'zyl-transfer'}else{'zyl-local-transfer'}
$protocol.SetAttribute('Name',$scheme)
[void]$action.AppendChild($protocol)
[void]$appExtensions.AppendChild($action)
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
foreach($name in 'LICENSE','readme.txt'){
    $file=if($name -eq 'LICENSE'){'LICENSE.txt'}else{$name}
    if((Get-FileHash -LiteralPath "$repo/$name").Hash -ne (Get-FileHash -LiteralPath "$stage/$file").Hash){
        throw "Stale $file in package. Rebuild WinUI."
    }
}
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
    $variant = if($RequestElevation){'-Elevation'}else{''}
    $target = "$destination/Zyl-$($pkg.Identity.Version)-Store-$arch$variant.msix"
}
if($OutputDirectory){
    $dest = New-Item -ItemType Directory -Force $OutputDirectory
    $target = Join-Path $dest.FullName ([IO.Path]::GetFileName($target))
}
& $kit pack /d $stage /p $target /o
if ($LASTEXITCODE) {throw 'MakeAppx'}
Get-Item $target
