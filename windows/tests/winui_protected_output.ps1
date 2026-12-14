# Проверяет публикацию на NTFS в собственной тестовой папке.
# Запускается из обычного сеанса. Для Decline отклоните запрос Windows.
param(
    [Parameter(Mandatory)][string]$Executable,
    [ValidateSet('Create','Extract','Decline','FileOnly')][string]$Scenario = 'Create'
)
$ErrorActionPreference = 'Stop'
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
if ([Security.Principal.WindowsPrincipal]::new($identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run without elevation'
}
$base = (New-Item -ItemType Directory -Path "$PSScriptRoot/../../build/uac-$([guid]::NewGuid())").FullName
$folder = (New-Item -ItemType Directory -Path "$base/protected").FullName
$acl = Get-Acl -LiteralPath $folder
$acl.SetAccessRuleProtection($true,$false)
foreach ($sid in 'S-1-5-32-544','S-1-5-18') {
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        [Security.Principal.SecurityIdentifier]::new($sid),'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
}
$acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
    $identity.User,'ReadAndExecute,ChangePermissions','ContainerInherit,ObjectInherit','None','Allow'))
if ($Scenario -eq 'FileOnly') {
    # Запрещаем рабочую папку, но разрешаем перенос готового файла без UAC.
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $identity.User,'CreateFiles','None','None','Allow'))
}
try {
    Set-Acl -LiteralPath $folder -AclObject $acl
    try {
        [IO.Directory]::CreateDirectory("$folder\probe") | Out-Null
        throw 'Directory is writable'
    } catch [UnauthorizedAccessException] { Write-Output 'Normal write denied' }
    $file = "$base\source.txt"
    Set-Content -LiteralPath $file -Value 'Zyl protected output'
    $output = "$folder\result.zip"
    if ($Scenario -in 'Extract','FileOnly') {
        Compress-Archive -LiteralPath $file -DestinationPath "$base\input.zip"
        $arguments = "extract ""$base\input.zip"" ""$output"""
    } else {
        $arguments = "create ""$file"" ""$output"""
    }
    $task = Start-Process -FilePath $Executable -ArgumentList $arguments -PassThru
    if (!$task.WaitForExit(90000)) { throw "Timeout PID $($task.Id)" }
    if ($Scenario -eq 'Decline') {
        if (Get-ChildItem -LiteralPath $folder -Force) { throw 'Unexpected files after refusal' }
    } else {
        $restored = "$folder\source.txt"
        if ($Scenario -eq 'Create') {
            Expand-Archive -LiteralPath $output -DestinationPath "$base\verify"
            $restored = "$base\verify\source.txt"
        }
        if ((Get-FileHash -LiteralPath $file).Hash -ne (Get-FileHash -LiteralPath $restored).Hash) {
            throw 'SHA-256 mismatch'
        }
    }
    Write-Output "$Scenario OK"
} finally {
    & icacls.exe $folder /reset | Out-Null
    if ($LASTEXITCODE) { throw "Cannot restore inherited permissions" }
}
