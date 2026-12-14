# При удалении установки отключает новые проверки, завершает её агент и
# отменяет принадлежащие ей задания BITS, включая ранее приостановленные.
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$state=Join-Path $root 'update-state'
[IO.File]::WriteAllText((Join-Path $state 'stopping'),'1')
$deadline=[DateTime]::UtcNow.AddSeconds(90)
while($true){
 try{$gate=[IO.File]::Open((Join-Path $state 'agent.lock'),'OpenOrCreate','ReadWrite','None');break}
 catch [IO.IOException]{if([DateTime]::UtcNow -gt $deadline){throw};Start-Sleep -Milliseconds 250}
}
try{
 Import-Module BitsTransfer
 Get-BitsTransfer | Where-Object { $_.DisplayName.StartsWith("Zyl $root ") } | Remove-BitsTransfer
}finally{$gate.Dispose()}
