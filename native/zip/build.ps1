# Собирает полный обработчик архивов из закреплённой версии 7-Zip.
# Локальный клон используется только как источник объектов Git; сборка изолирована от него.
param()
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot/../..").Path
$revision = 'd3296e39e1f1f92c7b41c0c3848e65640428d42d'
$source = "$repo/build/zip-codecs-$revision"
$patch = "$PSScriptRoot/stream-descriptor.patch"
if (!(Test-Path "$source/.git")) {
    $remote = 'https://github.com/ip7z/7zip.git'
    if (Test-Path "$repo/build/upstream/.git") {
        git -C "$repo/build/upstream" cat-file -e $revision 2>$null
        if (!$LASTEXITCODE) { $remote = "$repo/build/upstream" }
    }
    git clone --no-checkout $remote $source
    if ($LASTEXITCODE) { throw '7-Zip checkout' }
}
git -C $source checkout --detach $revision
if ($LASTEXITCODE) { throw '7-Zip revision' }
$files = @('CPP/7zip/Archive/7z/7zHandler.h','CPP/7zip/Archive/7z/7zHandlerOut.cpp','CPP/7zip/Archive/7z/7zUpdate.h','CPP/7zip/Archive/7z/7zUpdate.cpp','CPP/7zip/Archive/Zip/ZipIn.cpp','CPP/7zip/Archive/Zip/ZipItem.h','CPP/7zip/Archive/Udf/UdfHandler.cpp','C/LzmaEnc.c','C/Lzma2Enc.c','C/LzFind.c','C/BwtSort.c','Asm/x86/LzFindOpt.asm')
git -C $source restore --source=$revision -- $files
if ($LASTEXITCODE) { throw '7-Zip sources' }
git -C $source apply --unidiff-zero $patch
if ($LASTEXITCODE) { throw 'ZIP descriptor patch' }
git -C $source apply "$PSScriptRoot/periodic-bwt.patch"
if ($LASTEXITCODE) { throw 'BWT patch' }
git -C $source apply "$PSScriptRoot/udf-range.patch"
if ($LASTEXITCODE) { throw 'UDF extent patch' }
git -C $source apply "$PSScriptRoot/input-order.patch"
if ($LASTEXITCODE) { throw '7z input order patch' }
# NMake не отслеживает все зависимости от изменённого 7zHandler.h.
foreach ($unit in '7zRegister.cpp','7zProperties.cpp','7zExtract.cpp','7zHandler.cpp') {
    (Get-Item -LiteralPath "$source/CPP/7zip/Archive/7z/$unit").LastWriteTimeUtc = [DateTime]::UtcNow
}
# Нативный 7z и одиночный XZ используют полную DLL, а не консольный 7zr.
# Оставляем обработчик архивов штатным, применяем только общий код кодека.
$encoder = "$PSScriptRoot/../lzma2/encoder.patch"
if (Test-Path "$source/C/ZylMatchLen.h") {
    git -C $source apply --reverse --include=C/ZylMatchLen.h $encoder
    if ($LASTEXITCODE) { throw 'Unexpected ZylMatchLen.h in codec checkout' }
}
git -C $source apply '--include=C/*' $encoder
if ($LASTEXITCODE) { throw 'LZMA2 encoder patch' }
git -C $source apply "$PSScriptRoot/../lzma2/short-stream.patch"
if ($LASTEXITCODE) { throw 'LZMA short stream patch' }
git -C $source apply "$PSScriptRoot/../lzma2/bt-match.patch"
if ($LASTEXITCODE) { throw 'BT4 match finder patch' }
$arch = if ($env:VSCMD_ARG_TGT_ARCH) { $env:VSCMD_ARG_TGT_ARCH } else { 'x64' }
$finder = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vs = & $finder -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=$arch -host_arch=x64" | Out-Null
Push-Location "$source/CPP/7zip/Bundles/Format7zF"
try {
    nmake /nologo CC=cl.exe CXX=cl.exe "PLATFORM=$arch" NO_ASM_GNU=1
    if ($LASTEXITCODE) { throw '7-Zip codec build' }
    Copy-Item "$arch/7z.dll" "$repo/build/zyl-7z.dll" -Force
} finally { Pop-Location }
