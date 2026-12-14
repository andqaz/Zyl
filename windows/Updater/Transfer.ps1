# Операции обновляющего агента. Использует подписанный выпуск, локальные
# версии и BITS. Блокировка активации охватывает только смену указателя.
function Get-PackageHash($path) {
 $stream=[IO.File]::OpenRead($path)
 $hash=[Security.Cryptography.SHA256]::Create()
 try{return [BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','')}
 finally{$stream.Dispose();$hash.Dispose()}
}

function Get-ReleaseManifest($release,$version) {
 $architecture='x64'
 $identity=Join-Path $root 'Identity/AppxManifest.xml'
 if(Test-Path -LiteralPath $identity){
  $architecture=([xml][IO.File]::ReadAllText($identity)).Package.Identity.ProcessorArchitecture
  if($architecture -notin 'arm64','x64'){throw 'Unknown installed architecture'}
 }
 $base="Zyl-$version-Windows-$architecture"
 if(!($release.assets.name -contains "$base.json") -or !($release.assets.name -contains "$base.zip")){throw 'Missing Windows update package'}
 $url="$downloadBase/v$version/$base"
 $envelope=Invoke-RestMethod "$url.json" -TimeoutSec 25
 $data=[Convert]::FromBase64String($envelope.manifest)
 $key=New-Object Security.Cryptography.RSACryptoServiceProvider
 try{
  $key.FromXmlString([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'release-key.xml')))
  if(!$key.VerifyData($data,'SHA256',[Convert]::FromBase64String($envelope.signature))){throw 'Invalid release signature'}
 }finally{$key.Dispose()}
 $m=[Text.Encoding]::UTF8.GetString($data)|ConvertFrom-Json
 if($m.schema -ne 1 -or $m.version -cne $version -or $m.asset -cne "$base.zip" -or $m.size -le 0 -or $m.size -gt 256MB -or $m.sha256 -notmatch '^[a-f0-9]{64}$'){throw 'Invalid release manifest'}
 return $m
}

function Assert-Enabled {
 if([IO.File]::Exists((Join-Path $state 'stopping')) -or (!$Manual -and [IO.File]::Exists((Join-Path $state 'disabled')))){throw 'Updates paused'}
}

function Test-ArchiveBusy {
 Assert-Enabled
 try{$handle=[IO.File]::Open((Join-Path $state 'archive-work'),'Open','Write','ReadWrite')
     $handle.Dispose();return $false}
 catch [IO.IOException]{return $true}
}

function Wait-ArchiveIdle {
 while(Test-ArchiveBusy){Start-Sleep -Milliseconds 300}
}

function Receive-Package($manifest,$zip) {
 Import-Module BitsTransfer
 $jobName="Zyl $root $($manifest.sha256)"
 $job=Get-BitsTransfer | Where-Object DisplayName -eq $jobName | Select-Object -First 1
 if(!$job){
  $job=Start-BitsTransfer -Source "$downloadBase/v$($manifest.version)/$($manifest.asset)" -Destination $zip -DisplayName $jobName -Priority Low -Asynchronous
 }
 try {
 $deadline=[datetime]::UtcNow.AddHours(2)
 while([datetime]::UtcNow -lt $deadline){
  $job=Get-BitsTransfer -JobId $job.JobId
  switch($job.JobState.ToString()){
   'Transferred'{Complete-BitsTransfer $job;return}
   'Error'{$message=$job.ErrorDescription;Remove-BitsTransfer $job;throw $message}
   'Suspended'{if(!(Test-ArchiveBusy)){Resume-BitsTransfer $job -Asynchronous}}
   default{if(Test-ArchiveBusy){Suspend-BitsTransfer $job}}
  }
  Start-Sleep -Milliseconds 350
 }
 throw 'Transfer paused until next check'
 }catch{
  $remaining=Get-BitsTransfer -JobId $job.JobId -ErrorAction SilentlyContinue
  if($remaining -and $remaining.JobState -in 'Connecting','Transferring','Queued','TransientError'){Suspend-BitsTransfer $remaining}
  throw
 }
}

function Expand-Package($zip,$stage) {
 Add-Type -AssemblyName System.IO.Compression.FileSystem
 $reader=[IO.Compression.ZipFile]::OpenRead($zip)
 try{
  $prefix=[IO.Path]::GetFullPath($stage)+[IO.Path]::DirectorySeparatorChar
  foreach($entry in $reader.Entries){
   Wait-ArchiveIdle
   $target=[IO.Path]::GetFullPath((Join-Path $stage $entry.FullName))
   if(!$target.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Invalid archive path'}
   if(!$entry.Name){[void][IO.Directory]::CreateDirectory($target);continue}
   [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
   [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$target)
  }
 }finally{$reader.Dispose()}
 foreach($name in 'Zyl.Desktop.exe','Zyl.Progress.exe','zyl.exe','zyl-core.dll','7z.dll','Languages/en.json'){
  if(![IO.File]::Exists((Join-Path $stage $name))){throw "Missing $name"}
 }
}

function Set-ActiveVersion($version) {
 $active=Join-Path $state 'active'
 $temp=Join-Path $state 'active.next'
 $draft=Join-Path $state 'active.draft'
 [IO.File]::WriteAllText($draft,$version)
 if([IO.File]::Exists($temp)){[IO.File]::Replace($draft,$temp,$null)}else{[IO.File]::Move($draft,$temp)}
 while($true){
  Assert-Enabled
  try{$gate=[IO.File]::Open((Join-Path $state 'in-use'),'Open','ReadWrite','None');break}
  catch [IO.IOException]{Start-Sleep -Milliseconds 300}
 }
 try{[IO.File]::Replace($temp,$active,(Join-Path $state 'previous'))}
 finally{$gate.Dispose()}
}
