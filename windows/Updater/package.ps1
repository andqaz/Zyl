# Подписывает пакет Windows ключом текущего пользователя в Windows CAPI.
# Публичный ключ установщика должен совпадать с ключом выпуска.
param([Parameter(Mandatory)][version]$Version,[Parameter(Mandatory)][string]$Source,
 [Parameter(Mandatory)][string]$Output,[string]$KeyContainer='Zyl.Windows.Release.v1',
 [ValidateSet('x64','arm64')][string]$Architecture='x64',[string]$PublicKey,[switch]$Initialize)
$ErrorActionPreference='Stop'
if(!$PublicKey){$PublicKey=Join-Path $PSScriptRoot 'release-key.xml'}
# Проверка до подписи исключает выпуск пакета из кеша другой архитектуры.
$machine=if($Architecture -eq 'arm64'){0xaa64}else{0x8664}
. "$PSScriptRoot/../Sfx/Architecture.ps1"
foreach($binary in Get-ChildItem -LiteralPath $Source -Recurse -File | Where-Object Extension -in '.dll','.exe'){
 if (Test-ZylAnyCpuSfx $binary) { continue }
 $pe=[IO.File]::ReadAllBytes($binary.FullName)
 if([BitConverter]::ToUInt16($pe,[BitConverter]::ToInt32($pe,60)+4) -ne $machine){throw "Unexpected architecture: $($binary.Name)"}
}
$params=New-Object Security.Cryptography.CspParameters
$params.ProviderType=24
$params.KeyContainerName=$KeyContainer
if(!$Initialize){$params.Flags=[Security.Cryptography.CspProviderFlags]::UseExistingKey}
$key=New-Object Security.Cryptography.RSACryptoServiceProvider(3072,$params)
try {
 $public=$key.ToXmlString($false)
 if($Initialize -and !(Test-Path -LiteralPath $PublicKey)){[IO.File]::WriteAllText($PublicKey,$public)}
 if([IO.File]::ReadAllText($PublicKey) -ne $public){throw 'Release key mismatch'}
 if($Version.ToString() -notmatch '^\d+\.\d+\.\d+$'){throw 'Expected three version components'}
 $outDir=[IO.Directory]::CreateDirectory($Output).FullName
 $base="Zyl-$Version-Windows-$Architecture"
 $zip=Join-Path $outDir "$base.zip"
 Add-Type -AssemblyName System.IO.Compression.FileSystem
 [IO.Compression.ZipFile]::CreateFromDirectory((Resolve-Path $Source).Path,$zip)
 $metadata=[ordered]@{schema=1;version="$Version";asset="$base.zip";size=(Get-Item $zip).Length;sha256=(Get-FileHash $zip).Hash}
 $bytes=[Text.Encoding]::UTF8.GetBytes(($metadata|ConvertTo-Json -Compress))
 $signature=$key.SignData($bytes,'SHA256')
 [IO.File]::WriteAllText((Join-Path $outDir "$base.json"),(@{manifest=[Convert]::ToBase64String($bytes);signature=[Convert]::ToBase64String($signature)}|ConvertTo-Json -Compress))
} finally {$key.Dispose()}
