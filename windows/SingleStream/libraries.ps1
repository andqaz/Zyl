# Статические библиотеки потоковых форматов для нативного CLI. Фиксируем ревизии
# и компилируем официальные исходники тем же CRT, что и загрузчик.
param([string]$Repo,[string]$Destination)
$ErrorActionPreference='Stop'
$cache="$Repo/build/single-codecs"
$includes=@()
$libraries=@()
foreach($spec in @(
 @{name='zstd';url='facebook/zstd';rev='916e8e70b33317d469a41ee837e47317807815c8';seed='tarzst-bench/upstream';files=@('common/*.c','compress/*.c','decompress/*.c');license='LICENSE'},
 @{name='lz4';url='lz4/lz4';rev='ebb370ca83af193212df4dcbadcc5d87bc0de2f0';seed='tarlz4/upstream';files=@('*.c');license='lib/LICENSE'})){
 $source="$cache/$($spec.name)"
 if(!(Test-Path "$source/.git")){
  $origin="https://github.com/$($spec.url).git"
  $seed="$Repo/build/$($spec.seed)"
  if(Test-Path "$seed/.git"){$origin=$seed}
  git clone -q --no-checkout $origin $source
  if($LASTEXITCODE){throw "Checkout $origin"}
  git -C $source checkout -q --detach $spec.rev
  if($LASTEXITCODE){throw "Revision $($spec.rev)"}
 }
 if((git -C $source rev-parse HEAD) -ne $spec.rev){throw "Unexpected source revision in $source"}
 $lib="$source/lib"
 $clang=$env:ZYL_CODEC_CLANG
 if(!$clang){$clang=(Get-Command clang-cl.exe -ErrorAction SilentlyContinue).Source}
 $useClang=$clang -and $env:VSCMD_ARG_TGT_ARCH -eq 'x64'
 $compilerTag=if($useClang){'llvm-opt'}else{'msvc'}
 $obj=(New-Item -ItemType Directory -Force "$cache/obj-$($spec.name)-$($spec.rev)-$env:VSCMD_ARG_TGT_ARCH-$compilerTag").FullName
 $archive="$obj/$($spec.name).lib"
 if(!(Test-Path $archive)){
  Push-Location $obj
  try{
   $sources=foreach($pattern in $spec.files){(Get-ChildItem "$lib/$pattern").FullName}
   if($useClang){
    & $clang --driver-mode=cl --target=x86_64-pc-windows-msvc /nologo /c /O2 /MT /clang:-O3 '/clang:-fgnuc-version=4.2.1' $sources | Out-Host
    if($LASTEXITCODE){throw "Compile $($spec.name)"}
    if($spec.name -eq 'zstd'){
     & $clang --driver-mode=gcc --target=x86_64-pc-windows-msvc '-fgnuc-version=4.2.1' -c "$lib/decompress/huf_decompress_amd64.S" -o huf_asm.obj
    }
   }else{& cl.exe /nologo /c /O2 /MT /DZSTD_DISABLE_ASM $sources | Out-Host}
   if($LASTEXITCODE){throw "Compile $($spec.name)"}
   & lib.exe /nologo "/OUT:$archive" (Get-ChildItem *.obj).FullName | Out-Host
   if($LASTEXITCODE){throw "Archive $($spec.name)"}
  }finally{Pop-Location}
 }
 Copy-Item "$source/$($spec.license)" "$Destination/$($spec.name)-LICENSE.txt" -Force
 $includes+="/I$lib"
 $libraries+=$archive
}
@{includes=$includes;libraries=$libraries}
