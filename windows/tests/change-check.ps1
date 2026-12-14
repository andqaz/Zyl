# Собирает и запускает сквозную проверку добавления, удаления и OLE для ZIP и 7z.
$ErrorActionPreference='Stop'
$repo=(Resolve-Path "$PSScriptRoot/../..").Path
$bin="$repo/build/Zyl.Native"
$objects="$repo/build/desktop-win32"
$finder="${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vs=& $finder -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64"|Out-Null
Push-Location $objects
try {
 cl.exe /nologo /std:c++20 /utf-8 /EHsc /MT /DUNICODE /D_UNICODE /DNOMINMAX "$PSScriptRoot/change-check.cpp" ArchiveExport.obj EntryStream.obj Archive.obj ViewerCatalog.obj Options.obj Operation.obj ExtractMerge.obj Process.obj Worker.obj Update.obj UpdateInputs.obj BatchUpdate.obj /link /OUT:change-check.exe user32.lib shell32.lib ole32.lib windowsapp.lib advapi32.lib uuid.lib
 if($LASTEXITCODE){throw 'Test build'}
 python -X utf8 "$PSScriptRoot/change-check.py"
 if($LASTEXITCODE){throw 'Archive changes test'}
 python "$PSScriptRoot/zip64_update.py"
 if($LASTEXITCODE){throw 'Streaming ZIP64 update test'}
 python -X utf8 "$PSScriptRoot/batch_update.py"
 if($LASTEXITCODE){throw "Batch update test"}
}finally{Pop-Location}
