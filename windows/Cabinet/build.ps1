# Формирует консольную сборку x64. Нативный CAB и полное ядро выполняются
# в одном процессе, поэтому стандартные потоки и отмена принадлежат одному PID.
param([Parameter(Mandatory)][string]$Go,
      [Parameter(Mandatory)][string]$Overlay,
      [Parameter(Mandatory)][string]$Destination)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path "$PSScriptRoot/../..").Path
$obj=(New-Item -Type Directory -Force "$repo/build/windows-cabinet").FullName
$oldCgo=$env:CGO_ENABLED
Push-Location $repo
try {
    $env:CGO_ENABLED='1'
    python native/rar/build.py --go $Go --out "$obj/rar"
    if ($LASTEXITCODE) {throw 'RAR decoder build failed'}
    & $Go build "-modfile=$obj/rar/zyl-rar.mod" "-overlay=$Overlay" -tags 'zyl_wincab,zyl_rar' -buildmode=c-shared -trimpath -ldflags '-s -w' -o "$obj/zyl-core.dll" ./cmd/zyl
    if ($LASTEXITCODE) {throw 'Windows CLI core build failed'}
} finally {
    $env:CGO_ENABLED=$oldCgo
    Pop-Location
}
Push-Location $obj
try {
    $sources=(Get-ChildItem "$PSScriptRoot/*.cpp").FullName
    $sdk="$repo/build/zip-codecs-d3296e39e1f1f92c7b41c0c3848e65640428d42d/CPP"
    if(!(Test-Path "$sdk/7zip/Archive/IArchive.h")){
        & "$repo/native/zip/build.ps1"
    }
    $sources+= (Get-ChildItem "$repo/windows/SingleStream/*.cpp").FullName
    $sources+= (Get-ChildItem "$repo/windows/IsoWriter/*.cpp").FullName
    $codec= & "$repo/windows/SingleStream/libraries.ps1" -Repo $repo -Destination $Destination
    $xz= & "$repo/windows/SingleStream/xz-library.ps1" -Sdk $sdk -Cache $obj
    & cl.exe "/I$sdk/../C" $codec.includes "/I$sdk" /nologo /utf-8 /O2 /EHsc /MT /std:c++17 /DNOMINMAX /DUNICODE /D_UNICODE $sources /Fe:zyl.exe /link /DELAYLOAD:Cabinet.dll /DELAYLOAD:bcrypt.dll /DELAYLOAD:OLEAUT32.dll delayimp.lib cabinet.lib ntdll.lib bcrypt.lib uuid.lib oleaut32.lib $codec.libraries $xz
    if ($LASTEXITCODE) {throw 'Windows CAB frontend build failed'}
    Copy-Item zyl-core.dll,zyl.exe $Destination -Force
} finally { Pop-Location }
