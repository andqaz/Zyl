# Собирает x64 COM-обработчики и регистрирует идентичность Zyl у текущего пользователя Windows 11.
param([Parameter(Mandatory)][string]$Destination)
$ErrorActionPreference = "Stop"
$installed = Join-Path $Destination "Zyl.Shell.dll"
$latestSource = (Get-Item "$PSScriptRoot/ExplorerCommand.cpp","$PSScriptRoot/ExplorerCommand.def" | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc
if (!(Test-Path -LiteralPath $installed) -or (Get-Item -LiteralPath $installed).LastWriteTimeUtc -lt $latestSource) {
    $finder = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $finder -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw "Для сборки Zyl.Shell нужен компилятор Microsoft C++ x64." }
    Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64" | Out-Null
    $build = New-Item -ItemType Directory -Force (Join-Path $PSScriptRoot "../../build/shell")
    Push-Location $build.FullName
    try {
        cl.exe /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /LD "$PSScriptRoot/ExplorerCommand.cpp" /link /OUT:Zyl.Shell.dll "/DEF:$PSScriptRoot/ExplorerCommand.def" shell32.lib ole32.lib shlwapi.lib advapi32.lib runtimeobject.lib oleaut32.lib
        if ($LASTEXITCODE) { throw "Ошибка сборки Zyl.Shell.dll" }
        Copy-Item -LiteralPath "Zyl.Shell.dll" -Destination $Destination -Force
    } finally { Pop-Location }
}
$identity = New-Item -ItemType Directory -Force "$Destination/Identity"
$registered = Get-AppxPackage -Name Zyl.Explorer | Where-Object InstallLocation -eq $identity.FullName
if ($registered -and $registered.Status -eq "Ok" -and (Test-Path "$identity/AppxManifest.xml") -and (Get-FileHash "$identity/AppxManifest.xml").Hash -eq (Get-FileHash "$PSScriptRoot/AppxManifest.xml").Hash) { return }
New-Item -ItemType Directory -Force "$identity/Assets" | Out-Null
Copy-Item "$Destination/Assets/Zyl.png" "$identity/Assets" -Force
Copy-Item "$PSScriptRoot/AppxManifest.xml" $identity.FullName -Force
$makepri = Get-ChildItem "${env:ProgramFiles(x86)}/Windows Kits/10/bin/*/x64/makepri.exe" |
    Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
if (!$makepri) { throw "Для подготовки значков требуется Windows SDK." }
& "$PSScriptRoot/../Store/BuildIcons.ps1" -Stage $identity.FullName -MakePri $makepri.FullName
Add-AppxPackage -Register "$identity/AppxManifest.xml" -ExternalLocation $Destination
