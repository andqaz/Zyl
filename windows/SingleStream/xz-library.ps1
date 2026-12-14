# Собирает потоковый декодер из той же ревизии SDK, что и комплектная 7z.dll.
# Каждый рабочий поток самостоятельно декодирует один проверенный блок XZ.
param([string]$Sdk, [string]$Cache)
$ErrorActionPreference='Stop'
$c=(Resolve-Path "$Sdk/../C").Path
$obj=(New-Item -ItemType Directory -Force "$Cache/xz-blocks-$(Split-Path (Split-Path $Sdk) -Leaf)-$env:VSCMD_ARG_TGT_ARCH").FullName
$lib="$obj/xz-blocks.lib"
if(!(Test-Path $lib)){
 Push-Location $obj
 try{
  $files='XzDec','Xz','XzCrc64','XzCrc64Opt','7zCrc','7zCrcOpt','CpuArch','Alloc','LzmaDec','Lzma2Dec','Sha256','Sha256Opt','Bra','Bra86','BraIA64','Delta'
  $flags=@('/DZ7_ST')
  if($env:VSCMD_ARG_TGT_ARCH -eq 'x64'){
   $asm=(Resolve-Path "$c/../Asm/x86").Path
   & ml64 /nologo /c /Dx64=1 "/I$asm" "$asm/LzmaDecOpt.asm" | Out-Host
   if($LASTEXITCODE){throw 'XZ assembler'}
   $flags+='/DZ7_LZMA_DEC_OPT'
  }
  & cl.exe /nologo /c /O2 /Gy /MT $flags ($files | ForEach-Object {"$c/$_.c"}) | Out-Host
  if($LASTEXITCODE){throw 'XZ decoder build'}
  & lib.exe /nologo "/OUT:$lib" (Get-ChildItem *.obj).FullName | Out-Host
  if($LASTEXITCODE){throw 'XZ decoder library'}
 }finally{Pop-Location}
}
$lib
