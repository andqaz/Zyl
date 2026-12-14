# Фоновая проверка официального выпуска для одной установки Windows.
# Путь к нему фиксирован. Приватный ключ подписи нужен только при публикации.
param([switch]$Manual)
$ErrorActionPreference='Stop'
$ProgressPreference='SilentlyContinue'
$root=Split-Path $PSScriptRoot
$state=Join-Path $root 'update-state'
$releaseUrl='https://api.github.com/repos/andqaz/Zyl/releases/latest'
$downloadBase='https://github.com/andqaz/Zyl/releases/download'
. (Join-Path $PSScriptRoot 'Transfer.ps1')
try{$agent=[IO.File]::Open((Join-Path $state 'agent.lock'),'OpenOrCreate','ReadWrite','None')}
catch [IO.IOException]{exit}
function Set-Status($value){[IO.File]::WriteAllText((Join-Path $state 'status'),$value)}
try{
 Assert-Enabled
 Set-Status 'checking'
 $release=Invoke-RestMethod $releaseUrl -Headers @{'User-Agent'='Zyl-Windows-Updater'} -TimeoutSec 25
 if($release.draft -or $release.prerelease -or $release.tag_name -notmatch '^v(\d{1,6}\.\d{1,6}\.\d{1,6})$'){throw 'Invalid stable release'}
 $version=$Matches[1]
 [IO.File]::WriteAllText((Join-Path $state 'latest-version'),$version)
 $active=[IO.File]::ReadAllText((Join-Path $state 'active')).Trim()
 if([version]$version -le [version]$active){Set-Status 'current';return}
 $manifest=Get-ReleaseManifest $release $version
 $zip=Join-Path $state $manifest.asset
 Set-Status 'downloading'
 Wait-ArchiveIdle
 if(![IO.File]::Exists($zip)){Receive-Package $manifest $zip}
 Wait-ArchiveIdle
 $guard=[IO.File]::OpenRead($zip)
 $badPackage=$false
 try{
 if((Get-Item $zip).Length -ne $manifest.size -or (Get-PackageHash $zip) -ne $manifest.sha256){
  $badPackage=$true;throw 'Package SHA-256 mismatch'
 }
 $versions=Join-Path $root 'versions'
 $stage=Join-Path $versions ('.stage-'+[Guid]::NewGuid())
 $slot=Join-Path $versions $version
 [void][IO.Directory]::CreateDirectory($stage)
 try{
  Expand-Package $zip $stage
  $reported=& (Join-Path $stage 'zyl.exe') --version
  if($LASTEXITCODE -ne 0 -or $reported -ne "Zyl $version"){throw 'Release version mismatch'}
  if([IO.Directory]::Exists($slot)){
   # Повтор после сбоя допускается только для побайтно идентичного каталога.
   $old=@(Get-ChildItem -LiteralPath $slot -File -Recurse)
   $fresh=@(Get-ChildItem -LiteralPath $stage -File -Recurse)
   if($old.Count -ne $fresh.Count){throw 'Existing package differs'}
   foreach($file in $fresh){
    Wait-ArchiveIdle
    $installed=Join-Path $slot $file.FullName.Substring($stage.Length+1)
    if((Get-PackageHash $installed) -ne (Get-PackageHash $file.FullName)){throw 'Existing package differs'}
   }
  }else{[IO.Directory]::Move($stage,$slot)}
 }finally{if([IO.Directory]::Exists($stage)){[IO.Directory]::Delete($stage,$true)}}
 }finally{
  $guard.Dispose()
  if($badPackage){[IO.File]::Delete($zip)}
 }
 Set-Status 'ready'
 Set-ActiveVersion $version
 [IO.File]::Delete($zip)
 Set-Status 'activated'
}catch{
 [IO.File]::WriteAllText((Join-Path $state 'last-error'),$_.Exception.Message)
 Set-Status 'failed'
 exit 1
}finally{$agent.Dispose()}
