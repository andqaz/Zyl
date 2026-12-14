# Сверяет содержимое открытой и сохранённой нативным просмотрщиком записи для ZIP и 7z с паролем и без.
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
 cl.exe /nologo /std:c++20 /utf-8 /EHsc /MT /DUNICODE /D_UNICODE /DNOMINMAX "$PSScriptRoot/desktop-edit.cpp" Archive.obj ViewerCatalog.obj Options.obj Process.obj /link /OUT:desktop-edit.exe user32.lib shell32.lib ole32.lib windowsapp.lib advapi32.lib
 if($LASTEXITCODE){throw 'Test build'}
 $root=New-Item -Type Directory -Path (Join-Path $env:TEMP ("ZylEditTest-"+[guid]::NewGuid()))
 foreach($extension in 'zip','7z'){
   foreach($protected in $false,$true){
     $file=Join-Path $root 'тест.txt'
     [IO.File]::WriteAllText($file,'original')
     $archive=Join-Path $root ("archive-$protected.$extension")
     $key=if($protected){'native-test-17'}else{''}
     if($protected){$key| & "$bin/zyl.exe" pack -password $file $archive|Out-Null}else{& "$bin/zyl.exe" pack $file $archive|Out-Null}
     if($LASTEXITCODE){throw 'pack'}
     & ./desktop-edit.exe $bin $archive $key
     if($LASTEXITCODE){throw "edit $archive"}
     $content=$key| & "$bin/zyl.exe" read $archive 'тест.txt'
     if($LASTEXITCODE -or $content -ne 'updated by native desktop'){throw "verification $archive"}
     if($protected){'wrong'| & "$bin/zyl.exe" read $archive 'тест.txt' 2>$null|Out-Null;if(!$LASTEXITCODE){throw 'encryption lost'}}
     Write-Output "OK $extension encrypted=$protected"
   }
 }
}finally{
 Pop-Location
 if($root -and $root.Parent.FullName -eq [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()) -and $root.Name -like 'ZylEditTest-*'){Remove-Item -Recurse -Force -LiteralPath $root.FullName}
}
