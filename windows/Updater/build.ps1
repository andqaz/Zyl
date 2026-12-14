# Собирает постоянные входы GUI и консоли. Ресурсы просмотрщика сохраняют
# зарегистрированные в Windows идентификаторы иконок архивов.
param([Parameter(Mandatory)][string]$Objects)
$ErrorActionPreference='Stop'
$dir=[IO.Directory]::CreateDirectory((Join-Path $Objects 'updater')).FullName
Push-Location $dir
try {
 foreach($target in @('gui','console')){
  $subsystem=if($target -eq 'gui'){'WINDOWS'}else{'CONSOLE'}
  cl.exe /nologo /std:c++17 /EHsc /utf-8 /O2 /MT /DUNICODE /D_UNICODE "$PSScriptRoot/Launcher.cpp" "$Objects/desktop.res" /link "/SUBSYSTEM:$subsystem" "/OUT:$target.exe" shell32.lib
  if($LASTEXITCODE){throw "Launcher build failed: $target"}
 }
}finally{Pop-Location}
