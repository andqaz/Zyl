# Собирает просмотрщик и формирует отдельный каталог поставки без управляемой среды.
param([string]$Go="go",[string]$SevenZip="$env:ProgramFiles/7-Zip",[switch]$Store)
$ErrorActionPreference="Stop"
$repo=(Resolve-Path "$PSScriptRoot/../..").Path
$arch=if($env:VSCMD_ARG_TGT_ARCH -eq 'arm64'){'arm64'}else{'x64'}
$goArch=if($arch -eq 'arm64'){'arm64'}else{'amd64'}
if((& $Go env GOARCH) -ne $goArch){throw "Go and MSVC must target the same architecture: GOARCH=$goArch"}
$variant=if($Store){"Store.Native"}else{"Zyl.Native"}
$defines=@()
if($Store){$defines+="/DZYL_STORE_BUILD"}
$output=New-Item -Type Directory -Force "$repo/build/$variant"
$objectDir=if($Store){"desktop-win32-store"}else{"desktop-win32"}
$objects=New-Item -Type Directory -Force "$repo/build/$objectDir"
Push-Location $repo
try {
 $encoderPatchTime=(Get-Item native/lzma2/encoder.patch,native/lzma2/windows-input.patch | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc
 if(!(Test-Path build/zyl-7zr.exe) -or $encoderPatchTime -gt (Get-Item build/zyl-7zr.exe).LastWriteTimeUtc){python native/lzma2/build.py;if($LASTEXITCODE){throw "LZMA2 build"}}
 if(!(Test-Path build/zyl-deflate.dll) -or (Get-Item native/deflate/segment.patch).LastWriteTimeUtc -gt (Get-Item build/zyl-deflate.dll).LastWriteTimeUtc){python native/deflate/build.py;if($LASTEXITCODE){throw "Deflate build"}}
 if(!(Test-Path build/zyl-7z.dll) -or (Get-Item native/zip/stream-descriptor.patch,native/zip/udf-range.patch | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc -gt (Get-Item build/zyl-7z.dll).LastWriteTimeUtc){& "$repo/native/zip/build.ps1"}
 $overlay=Join-Path $objects "go-windows-overlay.json"
 python "$repo/windows/GoToolchain/overlay.py" --go $Go --output $overlay
 if($LASTEXITCODE){throw "Go toolchain overlay"}
 & "$repo/windows/Cabinet/build.ps1" -Go $Go -Overlay $overlay -Destination $output.FullName
 & "$repo/windows/Progress/build.ps1" -Destination $output.FullName
 $sources=@((Get-ChildItem "$PSScriptRoot/*.cpp").FullName)+@("$repo/windows/Progress/Options.cpp","$repo/windows/Progress/Password.cpp","$repo/windows/Progress/Window.cpp","$repo/windows/Progress/Operation.cpp","$repo/windows/Progress/ExtractMerge.cpp","$repo/windows/Progress/ConflictDialog.cpp","$repo/windows/Progress/Worker.cpp","$repo/windows/Progress/Update.cpp","$repo/windows/Progress/UpdateInputs.cpp","$repo/windows/Progress/BatchUpdate.cpp")
 Push-Location $PSScriptRoot
 try {rc.exe /nologo "/fo$objects/desktop.res" Desktop.rc;if($LASTEXITCODE){throw "Resources"}}finally{Pop-Location}
 Push-Location $objects
 try {cl.exe /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /DUNICODE /D_UNICODE /DNOMINMAX @defines $sources desktop.res /link /SUBSYSTEM:WINDOWS "/OUT:$output/Zyl.Desktop.exe" /MANIFEST:EMBED "/MANIFESTINPUT:$repo/windows/Zyl.Desktop/app.manifest" "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" user32.lib gdi32.lib shell32.lib shlwapi.lib dwmapi.lib comctl32.lib ole32.lib uuid.lib windowsapp.lib advapi32.lib uxtheme.lib
 if($LASTEXITCODE){throw "Win32 desktop build"}
 cl.exe /nologo /utf-8 /std:c++20 /EHsc /O2 /MT @defines /LD "$repo/windows/Shell/ExplorerCommand.cpp" /link "/OUT:$objects/Zyl.Shell.dll" "/DEF:$repo/windows/Shell/ExplorerCommand.def" windowscodecs.lib user32.lib gdi32.lib shell32.lib ole32.lib shlwapi.lib advapi32.lib runtimeobject.lib oleaut32.lib
 if($LASTEXITCODE){throw "Shell extension build"}
 Copy-Item "$objects/Zyl.Shell.dll" $output -Force
 }finally{Pop-Location}
 Copy-Item internal/unpack/rardecode-LICENSE.txt $output -Force
 Copy-Item internal/zipname/chardet-LICENSE.txt $output -Force
 Copy-Item "$repo/windows/GoToolchain/upstream/LICENSE" "$output/Go-LICENSE.txt" -Force
 Copy-Item readme.txt $output -Force
 Copy-Item docs/help $output -Recurse -Force
 Copy-Item LICENSE "$output/LICENSE.txt" -Force
 Copy-Item build/zyl-7zr.exe,build/zyl-deflate.dll,build/libdeflate-COPYING.txt,build/7zip-*.txt $output -Force
 if($env:VSCMD_ARG_TGT_ARCH -eq 'arm64'){
  # Собираем консольный клиент из той же ревизии, что и DLL кодеков.
  $sdk="$repo/build/zip-codecs-d3296e39e1f1f92c7b41c0c3848e65640428d42d"
  Push-Location "$sdk/CPP/7zip/UI/Console"
  try{
   nmake /nologo CC=cl.exe CXX=cl.exe PLATFORM=arm64 O=arm64-zyl-console NO_ASM_GNU=1
   if($LASTEXITCODE){throw 'ARM64 7z console build'}
   Copy-Item arm64-zyl-console/7z.exe $output -Force
  }finally{Pop-Location}
  $SevenZip="$sdk/DOC"
 }else{Copy-Item "$SevenZip/7z.exe" $output -Force}
 Copy-Item build/zyl-7z.dll "$output/7z.dll" -Force
 Copy-Item native/zip/udf-range.patch "$output/7zip-Zyl-UDF-patch.txt" -Force
 Copy-Item native/zip/stream-descriptor.patch "$output/7zip-Zyl-ZIP64-patch.txt" -Force
 Copy-Item "$SevenZip/License.txt" "$output/7zip-codecs-License.txt" -Force
 foreach($dir in 'Assets','Languages'){Copy-Item "windows/Zyl.Desktop/$dir" $output.FullName -Recurse -Force}
 dotnet build "$repo/windows/Sfx/Zyl.Sfx.csproj" -c Release -p:RestoreLockedMode=true
 if ($LASTEXITCODE) { throw 'SFX build' }
 Copy-Item "$repo/windows/Sfx/bin/Release/net48/Zyl.Sfx.exe" $output -Force
 if ($Store) { return }
 $identity=New-Item -ItemType Directory -Force "$output/Identity/Assets"
 Copy-Item "$output/Assets/Zyl.png" $identity -Force
 $manifest=[IO.File]::ReadAllText("$repo/windows/Shell/AppxManifest.xml")
 if($env:VSCMD_ARG_TGT_ARCH -eq 'arm64'){$manifest=$manifest.Replace('ProcessorArchitecture="x64"','ProcessorArchitecture="arm64"')}
 [IO.File]::WriteAllText("$output/Identity/AppxManifest.xml",$manifest)
 & "$repo/windows/Store/BuildIcons.ps1" -Stage "$output/Identity" -MakePri (Get-Command makepri.exe -ErrorAction Stop).Source
 & "$repo/windows/Updater/build.ps1" -Objects $objects.FullName
 $output.FullName
}finally{Pop-Location}
