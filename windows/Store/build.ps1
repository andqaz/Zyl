# Собирает автономный пакет Microsoft Store из нативного выпуска Zyl.
# Запускается из Developer PowerShell x64 с Go и Windows SDK в PATH.
param([string]$Go = "go", [switch]$SkipNativeBuild, [switch]$RequestElevation)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path "$PSScriptRoot/../..").Path
if (!$SkipNativeBuild) { & "$repo/windows/Desktop/build.ps1" -Store -Go $Go }
& "$repo/windows/WinUIPrototype/package-local.ps1" -Store -RequestElevation:$RequestElevation -Source "$repo/build/Store.WinUI"
