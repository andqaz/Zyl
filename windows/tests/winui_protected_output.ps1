# Проверяет публикацию на NTFS в собственной тестовой папке.
# Запускается из обычного сеанса. Для Decline отклоните запрос Windows.
param(
    [Parameter(Mandatory,ParameterSetName='Desktop')][string]$Executable,
    [Parameter(Mandatory,ParameterSetName='MSIX')][switch]$Installed,
    [Parameter(ParameterSetName='Desktop')][switch]$StorePicker,
    [ValidateSet('Create','Extract','Decline','FileOnly')][string]$Scenario = 'Create'
)
$ErrorActionPreference = 'Stop'
if ($StorePicker) {
    if ([IO.Path]::GetFileName($Executable) -ne 'StoreOutputProbe.exe'){throw 'StoreOutputProbe required'}
    . "$PSScriptRoot/store_picker.ps1"
}
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
if ([Security.Principal.WindowsPrincipal]::new($identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run without elevation'
}
if ($Installed) { . "$PSScriptRoot/msix_activation.ps1" }
$build = (Resolve-Path "$PSScriptRoot/../../build").Path
if ((Get-Item -LiteralPath $build).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw 'Unexpected build link'}
$base = (New-Item -ItemType Directory -Path "$build/uac-$([guid]::NewGuid())").FullName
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
    if ($Scenario -ne 'FileOnly') {
        try {
            [IO.File]::WriteAllText("$folder/probe.txt", "probe")
            throw 'File is writable'
        } catch [UnauthorizedAccessException] { Write-Output 'Normal file creation denied' }
    }
    $task = if ($Installed) { Start-ZylPackageTest $arguments }
            else { Start-Process -FilePath $Executable -ArgumentList $arguments -PassThru }
    if ($StorePicker) {
        $alternative=(New-Item -ItemType Directory -Path "$base/alternative").FullName
        try {
            Select-ZylTestFolder $task $alternative ($Scenario -eq 'Decline')
        } catch {
            if (!$task.HasExited) {
                [void]$task.CloseMainWindow()
                [void]$task.WaitForExit(3000)
            }
            throw
        }
    }
    $deadline = [datetime]::UtcNow.AddSeconds(120)
    $consent = $false
    while (!$task.WaitForExit(120)) {
        if (!$consent -and (Get-Process -Name consent -ErrorAction SilentlyContinue)) {
            $consent = $true
            Write-Output 'Windows consent process observed'
        }
        if ([datetime]::UtcNow -gt $deadline) { throw "Timeout PID $($task.Id)" }
    }
    Write-Output "Exit code $($task.ExitCode), consent=$consent"
    if ($StorePicker) {
        if ($consent -or (Get-ChildItem -LiteralPath $folder -Force)) {throw 'Protected location changed or UAC started'}
        $output="$alternative/result.zip"
    }
    if ($Scenario -eq 'Decline') {
        if ($StorePicker -and (Get-ChildItem -LiteralPath $alternative -Force)){throw 'Unexpected redirected output'}
        if (Get-ChildItem -LiteralPath $folder -Force) { throw 'Unexpected files after refusal' }
    } else {
        $restored = if ($StorePicker) {"$alternative/source.txt"} else {"$folder/source.txt"}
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
    if ([IO.Path]::GetDirectoryName($base) -ne $build -or
        [IO.Path]::GetFileName($base) -notmatch '^uac-[0-9a-f-]{36}$' -or
        ((Get-Item -LiteralPath $base).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        (Get-ChildItem -LiteralPath $base -Recurse -Force -Attributes ReparsePoint)) {
        throw 'Unexpected UAC workspace'
    }
    # Наследование применяется к новым файлам автоматически. Повторный /reset
    # для каждого файла потребовал бы WRITE_DAC после снятия тестового правила.
    & icacls.exe $folder /reset | Out-Null
    if ($LASTEXITCODE) { throw "Cannot restore inherited permissions" }
    if (!$task -or $task.HasExited) { Remove-Item -LiteralPath $base -Force -Recurse }
}
