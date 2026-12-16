# Проверяет команды установленного MSIX через WinUI и временные архивы.
# Отдельный 7-Zip готовит контрольный набор, Zyl выполняет работу с ним.
param([Parameter(Mandatory)][string]$SevenZip,
      [string]$Desktop,
      [switch]$FirstTry,
      [ValidateSet('secret','split','repair','denied','all')][string]$Case='all')
$ErrorActionPreference='Stop'
. "$PSScriptRoot/msix_activation.ps1"
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$tool=(Resolve-Path -LiteralPath $SevenZip).Path
$build=(Resolve-Path -LiteralPath "$PSScriptRoot/../../build").Path
if((Get-Item -LiteralPath $build).LinkType){throw "Unexpected build link"}
$root=New-Item -ItemType Directory -Path "$build/msix-archives-$([guid]::NewGuid().ToString('N'))"
$pass='ZylTest180'
$failed=@()

# Передаёт только известный тестовый пароль в поле конкретной команды.
function Invoke-ArchiveWindow([string]$Verb,[string]$Source,[string]$Dest,[string[]]$Answers=@()) {
 $line="$Verb `"$Source`""
 if($Dest){$line+=" `"$Dest`""}
 $job=if($Desktop){Start-Process -FilePath $Desktop -ArgumentList $line -PassThru -WindowStyle Normal}
      else{Start-ZylPackageTest $line}
 $deadline=[datetime]::UtcNow.AddSeconds(25)
 $sent=0
 $messages=@()
 try {
  while(!$job.WaitForExit(120)){
   if([datetime]::UtcNow -gt $deadline){throw "Timeout $Verb $messages"}
   $job.Refresh()
   if($Verb -eq 'create' -and (Get-Process consent -ErrorAction SilentlyContinue)){
    throw 'Unexpected UAC for file-only destination'
   }
   if(!$job.MainWindowHandle.ToInt64()){continue}
   try{
    $view=[Windows.Automation.AutomationElement]::FromHandle($job.MainWindowHandle)
    $items=$view.FindAll(4,[Windows.Automation.Condition]::TrueCondition)
    $controls=@{}
    $inputBox=$null
    foreach($el in $items){
     if($el.Current.IsPassword){$inputBox=$el}
     if($el.Current.AutomationId){$controls[$el.Current.AutomationId]=$el}
    }
    if($inputBox -and $controls.TaskPrimary){
     if($sent -ge $Answers.Count){throw "Unexpected password prompt"}
     $answer=$Answers[$sent]
     $sent++
     if($answer -eq 'cancel'){$btn=$controls.TaskCancel}
     else {
      $inputBox.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($answer)
      $btn=$controls.TaskPrimary
     }
     $btn.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
     Start-Sleep -Milliseconds 450
    }elseif($controls.TaskCancel -and $controls.TaskCancel.Current.Name -in 'Закрыть','Close'){
     $messages+=@($items|Where-Object {$_.Current.ControlType.ProgrammaticName -eq 'ControlType.Text'}|ForEach-Object {$_.Current.Name})
     Write-Host "Result $messages"
     $controls.TaskCancel.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    }
   }catch [Windows.Automation.ElementNotAvailableException] {continue}
  }
  if($sent -ne $Answers.Count -or $job.ExitCode -ne 0){throw "Exit $($job.ExitCode) prompts $sent"}
  return ($messages -join ' ')
 }finally{
  if(!$job.HasExited){[void]$job.CloseMainWindow();[void]$job.WaitForExit(4000)}
 }
}

# Проверяет результат распаковки независимо от настройки корневой папки.
function Assert-Extracted([string]$Directory){
 $files=@(Get-ChildItem -LiteralPath $Directory -Recurse -File)
 if($files.Count -ne 1 -or $files[0].Name -ne 'Report.bin' -or (Get-FileHash -LiteralPath $files[0].FullName).Hash -ne $hash){throw 'SHA-256 mismatch or unexpected output'}
}

function Invoke-ArchiveCheck([string]$Name,[scriptblock]$Check){
 $clock=[Diagnostics.Stopwatch]::StartNew()
 try{& $Check; Write-Host "PASS $Name $($clock.ElapsedMilliseconds) ms"}
 catch{$script:failed+=$Name;Write-Host "FAIL $Name $_ $($_.ScriptStackTrace)"}
}

try{
 $inputFile="$root/Report.bin"
 $bytes=[byte[]]::new(2300000)
 [Random]::new(180).NextBytes($bytes)
 [IO.File]::WriteAllBytes($inputFile,$bytes)
 $hash=(Get-FileHash -LiteralPath $inputFile).Hash
 Write-Host "SHA256 $hash"
 foreach($fmt in 'zip','7z'){
  if($Case -in 'secret','all'){
   Invoke-ArchiveCheck "encrypted $fmt" {
    $archive="$root/private.$fmt"
    $header=@()
    if($FirstTry -and $fmt -eq '7z'){$header+='-mhe=on'}
    & $tool a "-t$fmt" "-p$pass" @header $archive $inputFile |Out-Null
    if($LASTEXITCODE){throw 'fixture'}
    $out=New-Item -ItemType Directory -Path "$root/secret-$fmt"
    $attempts=@('wrong',$pass)
    if($FirstTry){$attempts=@($pass)}
    $null=Invoke-ArchiveWindow extract $archive "$out/restored" $attempts
    Assert-Extracted $out
    $cancel=New-Item -ItemType Directory -Path "$root/cancel-$fmt"
    $null=Invoke-ArchiveWindow extract $archive "$cancel/restored" @('cancel')
    if(Get-ChildItem -LiteralPath $cancel -Force){throw 'Output after cancellation'}
   }
  }
  if($Case -in 'split','all'){
   Invoke-ArchiveCheck "encrypted split $fmt" {
    $multi="$root/combined.$fmt"
    $headers=@()
    if($fmt -eq '7z'){$headers+='-mhe=on'}
    & $tool a "-t$fmt" "-p$pass" @headers -v1m $multi $inputFile |Out-Null
    if($LASTEXITCODE -or !(Test-Path -LiteralPath "$multi.003")){throw 'combined fixture'}
    $out=New-Item -ItemType Directory -Path "$root/combined-$fmt"
    $null=Invoke-ArchiveWindow extract "$multi.002" "$out/restored" @($pass)
    Assert-Extracted $out
   }
   $archive="$root/split.$fmt"
   & $tool a "-t$fmt" -v1m $archive $inputFile |Out-Null
   if($LASTEXITCODE -or !(Test-Path -LiteralPath "$archive.003")){throw 'split fixture'}
   foreach($part in '001','002'){
    Invoke-ArchiveCheck "$fmt.$part" {
     $out=New-Item -ItemType Directory -Path "$root/$fmt-$part"
     $null=Invoke-ArchiveWindow extract "$archive.$part" "$out/restored"
     Assert-Extracted $out
    }
   }
   Invoke-ArchiveCheck "$fmt missing middle volume" {
    $out=New-Item -ItemType Directory -Path "$root/missing-$fmt"
    Rename-Item -LiteralPath "$archive.002" -NewName "$fmt.missing"
    $msg=Invoke-ArchiveWindow extract "$archive.001" "$out/restored"
    if(!$msg -or (Get-ChildItem -LiteralPath $out -Force)){throw 'Missing part not detected'}
   }
  }
 }
 if($Case -in 'repair','all'){
  Invoke-ArchiveCheck 'damaged ZIP' {
   $broken="$root/Broken.zip"
   Compress-Archive -LiteralPath $inputFile -DestinationPath $broken
   $stream=[IO.File]::OpenWrite($broken)
   try{$stream.SetLength($stream.Length-22)}finally{$stream.Dispose()}
   $before=(Get-FileHash -LiteralPath $broken).Hash
   $null=Invoke-ArchiveWindow repair $broken "$root/Fixed.zip"
   $result=@(Get-ChildItem -LiteralPath $root -File -Filter '*.zip'|Where-Object BaseName -notin 'Broken','private','split')
   if($result.Count -ne 1 -or (Get-FileHash -LiteralPath $broken).Hash -ne $before){throw 'ZIP output or original'}
   Expand-Archive -LiteralPath $result[0].FullName -DestinationPath "$root/verify"
   Assert-Extracted "$root/verify"
  }
 }
 if($Case -in 'denied','all'){
  Invoke-ArchiveCheck 'read denied' {
   $private="$root/locked.zip"
   Compress-Archive -LiteralPath $inputFile -DestinationPath $private
   $acl=Get-Acl -LiteralPath $private
   $blocked=Get-Acl -LiteralPath $private
   $blocked.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new([Security.Principal.WindowsIdentity]::GetCurrent().User,'ReadData','Deny'))
   $out=New-Item -ItemType Directory -Path "$root/denied"
   try{
    Set-Acl -LiteralPath $private -AclObject $blocked
    try{[IO.File]::OpenRead($private).Dispose();throw "Expected denied"}catch [UnauthorizedAccessException]{Write-Host 'Read denied by NTFS'}
    $msg=Invoke-ArchiveWindow extract $private "$out/restored"
    if(!$msg -or (Get-ChildItem -LiteralPath $out -Force)){throw 'Access failure was not handled'}
   }finally{Set-Acl -LiteralPath $private -AclObject $acl}
   $null=Invoke-ArchiveWindow extract $private "$out/restored"
   Assert-Extracted $out
  }
  Invoke-ArchiveCheck 'destination allows files but not directories' {
   $folder=New-Item -ItemType Directory -Path "$root/file-only"
   $acl=Get-Acl -LiteralPath $folder.FullName
   $limited=Get-Acl -LiteralPath $folder.FullName
   $limited.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
      [Security.Principal.WindowsIdentity]::GetCurrent().User,'CreateDirectories','Deny'))
   try{
    Set-Acl -LiteralPath $folder.FullName -AclObject $limited
    try{[void][IO.Directory]::CreateDirectory("$folder/probe");throw 'Expected mkdir denial'}
    catch [UnauthorizedAccessException]{Write-Host 'CreateDirectories denied by NTFS'}
    $null=Invoke-ArchiveWindow create $inputFile "$folder/Allowed.zip"
    if(!(Test-Path -LiteralPath "$folder/Allowed.zip")){throw 'Fallback failed'}
   }finally{Set-Acl -LiteralPath $folder.FullName -AclObject $acl}
   Expand-Archive -LiteralPath "$folder/Allowed.zip" -DestinationPath "$root/check-publish"
   Assert-Extracted "$root/check-publish"
  }
 }
 if($failed){throw "Failed $failed"}
}finally{
 $resolved=(Resolve-Path -LiteralPath $root.FullName).Path
 if([IO.Path]::GetDirectoryName($resolved) -ne $build -or $root.Name -notmatch '^msix-archives-[0-9a-f]{32}$' -or (Get-Item -LiteralPath $resolved).LinkType -or (Get-ChildItem -LiteralPath $resolved -Recurse -Force -Attributes ReparsePoint)){throw 'Unexpected workspace'}
 Remove-Item -LiteralPath $resolved -Recurse -Force
}
