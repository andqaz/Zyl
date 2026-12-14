# Собирает клиент прогресса без .NET и WinUI. Требуются MSVC x64 и Windows SDK.
param([Parameter(Mandatory)][string]$Destination)
$ErrorActionPreference='Stop'
$arch=if($env:VSCMD_ARG_TGT_ARCH){$env:VSCMD_ARG_TGT_ARCH}else{'x64'}
$finder="${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vs=& $finder -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(!$vs){throw 'Требуется MSVC x64'}
Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=$arch -host_arch=x64"|Out-Null
$build=New-Item -ItemType Directory -Force "$PSScriptRoot/../../build/progress-win32"
Push-Location $PSScriptRoot
try{
    rc.exe /nologo "/fo$build/progress.res" progress.rc
    if($LASTEXITCODE){throw 'Ошибка сборки ресурсов Win32'}
    $sources=(Get-ChildItem *.cpp).FullName
    Push-Location $build.FullName
    try{
        cl.exe /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /DUNICODE /D_UNICODE /DNOMINMAX $sources progress.res /link /SUBSYSTEM:WINDOWS /OUT:Zyl.Progress.exe /MANIFEST:EMBED "/MANIFESTINPUT:$PSScriptRoot/../Zyl.Desktop/app.manifest" "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" user32.lib gdi32.lib comctl32.lib dwmapi.lib advapi32.lib shell32.lib ole32.lib windowsapp.lib uxtheme.lib
        if($LASTEXITCODE){throw 'Ошибка компиляции окна Win32'}
        Copy-Item -LiteralPath 'Zyl.Progress.exe' -Destination $Destination -Force
    }finally{Pop-Location}
}finally{Pop-Location}
