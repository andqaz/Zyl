# Автономная сборка C++/WinRT. Использует готовое ядро Win32 и пакеты NuGet.
param([string]$Core = 'build/Zyl.Native',[string]$OutputName = 'winui-main',[switch]$AsyncTest,[switch]$StoreDestinationTest)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path "$PSScriptRoot/../..").Path
$src=$PSScriptRoot
$arch=if($env:VSCMD_ARG_TGT_ARCH -eq 'arm64'){'arm64'}else{'x64'}
$suffix=if($arch -eq 'arm64'){'-arm64'}else{''}
$base=(Resolve-Path $Core).Path
$work=(New-Item -ItemType Directory -Force "$repo/build/winui-obj$suffix").FullName
$out=(New-Item -ItemType Directory -Force "$repo/build/$OutputName").FullName
$nuget="$HOME/.nuget/packages"
$kit="C:/Program Files (x86)/Windows Kits/10"
$ver='10.0.26100.0'
$foundation="$nuget/microsoft.windowsappsdk.foundation/1.8.260803002"
$ui="$nuget/microsoft.windowsappsdk.winui/1.8.260803003"
$ix="$nuget/microsoft.windowsappsdk.interactiveexperiences/1.8.260708001"
$web="$nuget/microsoft.web.webview2/1.0.3179.45"
$projection="$work/projection"
if (!(Test-Path "$projection/winrt/Microsoft.UI.Xaml.Controls.h")) {
    & "$kit/bin/$ver/x64/cppwinrt.exe" -in "$ui/metadata" "$foundation/metadata" "$ix/metadata/10.0.18362.0" "$web/lib/Microsoft.Web.WebView2.Core.winmd" -ref "$kit/UnionMetadata/$ver/Windows.winmd" -out $projection
    if($LASTEXITCODE){throw "cppwinrt"}
}
foreach($name in 'zyl.exe','zyl-core.dll','zyl-deflate.dll','zyl-7zr.exe','7z.exe','7z.dll','Languages') {
    Copy-Item "$base/$name" -Destination $out -Recurse -Force
}
Copy-Item "$repo/windows/Zyl.Desktop/Assets" $out -Recurse -Force
Copy-Item "$base/*.txt" $out -Force
# При повторном использовании кодеков в каталоге ядра могут быть документы прежнего выпуска.
Copy-Item "$repo/LICENSE" "$out/LICENSE.txt" -Force
Copy-Item "$repo/readme.txt" $out -Force
foreach($package in $foundation,$ui,$ix,"$nuget/microsoft.windowsappsdk.dwrite/1.8.25122902","$nuget/microsoft.windowsappsdk.base/1.8.251216001") {
    $dest=New-Item -ItemType Directory -Force "$out/Licenses/$(Split-Path (Split-Path $package) -Leaf)"
    Get-ChildItem "$package/*" -File -Include '*license*.txt','*notice*.txt' | Copy-Item -Destination $dest.FullName -Force
}
$manifest="$work/WinRT.manifest"
if (!(Test-Path $manifest) -or !(Test-Path "$out/Microsoft.UI.Xaml.dll")) {
    foreach($package in $foundation,$ui,$ix,"$nuget/microsoft.windowsappsdk.dwrite/1.8.25122902") {
        Copy-Item "$package/runtimes-framework/win-$arch/native/*" $out -Recurse -Force
        Get-ChildItem "$package/metadata" -Recurse -Filter *.winmd -ErrorAction SilentlyContinue |
            Where-Object { $_.Directory.Name -ne '10.0.17763.0' } | Copy-Item -Destination $out -Force
    }
    # В ARM64 CRT библиотека vcruntime140_1 обслуживает x64-клиентов ARM64X.
    # Нативные приложения ARM64 импортируют эти функции из vcruntime140.dll.
    Get-ChildItem "$env:VCToolsRedistDir/$arch/Microsoft.VC*.CRT/*.dll" |
        Where-Object { $arch -ne 'arm64' -or $_.Name -ne 'vcruntime140_1.dll' } |
        Copy-Item -Destination $out -Force
    msbuild.exe "$src/Runtime.proj" /nologo /v:minimal "/p:Packages=$nuget" "/p:Dist=$out" "/p:Foundation=$foundation" "/p:WinUI=$ui" "/p:Interactive=$ix" "/p:Generated=$manifest"
    if($LASTEXITCODE){throw "Manifest"}
}
if (!(Test-Path "$out/resources.pri")) {
$priRoot=New-Item -ItemType Directory -Force "$work/pri"
Copy-Item "$out/Microsoft*.pri" $priRoot -Force
$priTool="$kit/bin/$ver/x64/makepri.exe"
& $priTool createconfig /cf "$work/pri.xml" /dq en-US /pv 10.0.0 /o > $null
& $priTool new /pr $priRoot.FullName /cf "$work/pri.xml" /in Zyl /of "$out/resources.pri" /o > $null
if($LASTEXITCODE){throw "PRI"}
}
$desktop="$repo/windows/Desktop"
$common=@('Register','ExplorerPackage','StopInstalledProcesses','SetupCommands','Settings','ReleaseUpdate','ArchiveIndex','ArchiveList','Archive','ViewerCatalog','Process') | ForEach-Object {"$desktop/$_.cpp"}
$common+=@('ArchiveDrop','ArchiveExport','ArchiveNameCommands','ArchiveSavePicker','ArchiveTools','ComboTheme','Dialogs','EntryStream','ExtractSelection','InputPicker','PendingChanges','PopupTheme','Theme','ViewerFields','WelcomeDrop') | ForEach-Object {"$desktop/$_.cpp"}
$common+=@('Options','Password','Window','OperationQueue','Volumes','Operation','ExtractMerge','ConflictDialog','Worker','Update','UpdateInputs','BatchUpdate') | ForEach-Object {"$repo/windows/Progress/$_.cpp"}
$sdk="$repo/build/zip-codecs-d3296e39e1f1f92c7b41c0c3848e65640428d42d/CPP"
$sfx="$sdk/7zip/Bundles/SFXWin"
# Отдельный каталог ресурсов сохраняет исходный SDK без изменений.
$stub="$sfx-Zyl"
New-Item -ItemType Directory -Force $stub | Out-Null
Get-ChildItem $sfx -File | Where-Object Name -ne '7z.ico' | Copy-Item -Destination $stub -Force
Copy-Item "$out/Assets/Sfx.ico" "$stub/7z.ico" -Force
Push-Location $stub
try {
    nmake /nologo CC=cl.exe CXX=cl.exe PLATFORM=$arch O=$arch-zyl NO_ASM_GNU=1
    if($LASTEXITCODE){throw 'SFXWin'}
    Copy-Item $arch-zyl/7z.sfx $out -Force
} finally {Pop-Location}
Copy-Item "$repo/windows/Zyl.Desktop/Languages/*.json","$src/Languages/*.json" "$out/Languages/" -Force
Copy-Item "$src/Strings" $out -Recurse -Force
Copy-Item "$src/Help" $out -Recurse -Force
Push-Location $desktop
try {
    rc.exe /nologo "/fo$work/desktop.res" Desktop.rc
    if($LASTEXITCODE){throw 'Resources'}
} finally {Pop-Location}
Copy-Item "$src/*.xaml" $out -Force
Push-Location $work
try {
    $flags=@('/nologo','/utf-8','/std:c++20','/EHsc','/O2','/MT','/Gy','/bigobj','/DZYL_WINUI','/DUNICODE','/D_UNICODE','/DNOMINMAX',"/I$projection","/I$ui/include","/I$foundation/include","/I$sdk")
    $operationHeader=(Get-Item "$repo/windows/Progress/Operation.h","$desktop/ReleaseUpdate.h","$desktop/ArchiveIndex.h","$desktop/Desktop.h","$desktop/ZipSelection.h","$desktop/Process.h",$PSCommandPath | Sort-Object LastWriteTime -Descending | Select-Object -First 1).LastWriteTime
    $changed=@($common | Where-Object {
        $target=[IO.Path]::GetFileNameWithoutExtension($_)+'.obj'
        !(Test-Path $target) -or $operationHeader -gt (Get-Item $target).LastWriteTime -or (Get-Item $_).LastWriteTime -gt (Get-Item $target).LastWriteTime
    }
    )
    if($changed) {
        cl.exe @flags /MP /c @changed
        if($LASTEXITCODE){throw "Desktop"}
    }
    $objects=$common | ForEach-Object {[IO.Path]::GetFileNameWithoutExtension($_)+'.obj'}
    $sources=@((Get-ChildItem "$src/*.cpp").FullName)
    $headers=(Get-ChildItem "$src/*.h","$repo/windows/Publish/*.h" | Sort-Object LastWriteTime -Descending | Select-Object -First 1).LastWriteTime
    if($operationHeader -gt $headers){$headers=$operationHeader}
    $changed=@($sources | Where-Object {
        $target=[IO.Path]::GetFileNameWithoutExtension($_)+'.obj'
        !(Test-Path $target) -or (Get-Item $_).LastWriteTime -gt (Get-Item $target).LastWriteTime -or $headers -gt (Get-Item $target).LastWriteTime
    })
    if ($changed) {
        cl.exe @flags /MP /c @changed
        if($LASTEXITCODE){throw "WinUI C++"}
    }
    $objects+=@($sources | ForEach-Object {[IO.Path]::GetFileNameWithoutExtension($_)+'.obj'})
    if ($AsyncTest) {
        cl.exe @flags /DZYL_TEST_ASYNC_TRANSFERS /c "$src/Shell.cpp" /FoAsyncShell.obj
        if($LASTEXITCODE){throw "WinUI transfer test"}
        cl.exe @flags /DZYL_TEST_ASYNC_TRANSFERS /c "$src/Activity.cpp" /FoAsyncActivity.obj
        if($LASTEXITCODE){throw "WinUI test journal"}
        $objects=@($objects | Where-Object {$_ -notin 'Shell.obj','Activity.obj'}) + 'AsyncShell.obj','AsyncActivity.obj'
    }
    if ($StoreDestinationTest) {
        if ($AsyncTest) {throw 'Choose a single probe'}
        cl.exe @flags /DZYL_TEST_STORE_DESTINATION /c "$src/ProtectedOutput.cpp" /FoStoreOutputProbe.obj
        if($LASTEXITCODE){throw 'Store destination test'}
        $objects=@($objects | Where-Object {$_ -ne 'ProtectedOutput.obj'}) + 'StoreOutputProbe.obj'
    }
    $viewer=if ($AsyncTest) {'AsyncProbe.exe'} elseif ($StoreDestinationTest) {'StoreOutputProbe.exe'} else {'Zyl.Desktop.exe'}
    cl.exe @flags @objects desktop.res /link dwmapi.lib uxtheme.lib oleaut32.lib "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS "/OUT:$out/$viewer" /MANIFEST:EMBED "/MANIFESTINPUT:$manifest" "/MANIFESTINPUT:$repo/windows/Zyl.Desktop/app.manifest" "$foundation/lib/native/$arch/Microsoft.WindowsAppRuntime.lib" windowsapp.lib user32.lib gdi32.lib shell32.lib shlwapi.lib comctl32.lib ole32.lib uuid.lib advapi32.lib
    if($LASTEXITCODE){throw "WinUI"}
} finally { Pop-Location }
