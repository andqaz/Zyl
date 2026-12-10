# Собирает автономный пакет Microsoft Store из нативного выпуска Zyl.
# Запускается из Developer PowerShell x64 с Go и Windows SDK в PATH.
param([string]$Go = "go", [switch]$SkipNativeBuild)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path "$PSScriptRoot/../..").Path
if (!$SkipNativeBuild) { & "$repo/windows/Desktop/build.ps1" -Store -Go $Go }
$native = "$repo/build/Store.Native"
$destination = New-Item -ItemType Directory -Force "$repo/build/store"
# Новый промежуточный каталог исключает попадание файлов предыдущей сборки.
$stage = New-Item -ItemType Directory "$destination/stage-$([guid]::NewGuid())"
try {
    foreach ($name in @("Zyl.Desktop.exe","Zyl.Progress.exe","Zyl.Shell.dll","zyl.exe","zyl-core.dll",
                        "zyl-7zr.exe","zyl-deflate.dll","7z.exe","7z.dll","Assets","Languages","help")) {
        Copy-Item -LiteralPath "$native/$name" -Destination $stage -Recurse
    }
    Copy-Item "$native/*.txt" $stage
    $arch=if($env:VSCMD_ARG_TGT_ARCH -eq 'arm64'){'arm64'}else{'x64'}
    $manifest=[IO.File]::ReadAllText("$PSScriptRoot/AppxManifest.xml").Replace('ProcessorArchitecture="x64"',('ProcessorArchitecture="{0}"' -f $arch))
    [IO.File]::WriteAllText("$stage/AppxManifest.xml",$manifest)
    Add-Type -AssemblyName System.Drawing
    $image = [Drawing.Image]::FromFile("$stage/Assets/Zyl.png")
    try {
        foreach ($size in 44,50,150) {
            $bitmap = [Drawing.Bitmap]::new($size,$size)
            $graphics = [Drawing.Graphics]::FromImage($bitmap)
            try {
                $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                $graphics.DrawImage($image,0,0,$size,$size)
                $bitmap.Save("$stage/Assets/Store$size.png",[Drawing.Imaging.ImageFormat]::Png)
            } finally { $graphics.Dispose(); $bitmap.Dispose() }
        }
    } finally { $image.Dispose() }
    $sdk = Get-ChildItem "${env:ProgramFiles(x86)}/Windows Kits/10/bin/*/x64/makeappx.exe" |
        Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
    if (!$sdk) { throw "Требуется MakeAppx из Windows SDK" }
    $version = ([xml](Get-Content "$stage/AppxManifest.xml" -Raw)).Package.Identity.Version
    $package = "$destination/Zyl-$version-Store-$arch.msix"
    & $sdk.FullName pack /d $stage.FullName /p $package /o
    if ($LASTEXITCODE) { throw "Ошибка упаковки MSIX" }
    Get-Item $package
} finally {
    $resolved = (Resolve-Path -LiteralPath $stage.FullName).Path
    if ([IO.Path]::GetDirectoryName($resolved) -eq $destination.FullName -and $stage.Name -match '^stage-[0-9a-f-]{36}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
