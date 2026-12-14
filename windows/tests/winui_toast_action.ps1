# Проверяет доставку действия баннера тестовому процессу установленного MSIX.
# Использует только свой PID и полученный от него URI, не трогает пользовательские операции.
param(
    [Parameter(Mandatory)][string]$TestZip,
    [ValidateSet('details','cancel')][string]$Action = 'details'
)
$ErrorActionPreference = 'Stop'
$pkg = Get-AppxPackage Zyl.WinUI.Local
$exe = Join-Path $pkg.InstallLocation 'Zyl.Desktop.exe'
$id = "$($pkg.PackageFamilyName)!Zyl"
$history = [Windows.UI.Notifications.ToastNotificationManager,Windows.UI.Notifications,ContentType=WindowsRuntime]::History
$source = (Resolve-Path -LiteralPath $TestZip).Path
$dest = New-Item -ItemType Directory (Join-Path (Split-Path $source) "action-$([guid]::NewGuid())")
$verb = if (Test-Path -LiteralPath $source -PathType Container) { 'create' } else { 'extract' }
$task = Start-Process -FilePath $exe -ArgumentList "$verb ""$source"" ""$dest\output.zip""" -PassThru
$limit = (Get-Date).AddSeconds(8)
do {
    Start-Sleep -Milliseconds 100
    $notice = $history.GetHistory($id) | Where-Object { $_.Tag -eq "$($task.Id)" -and $_.Group -eq 'transfer' } | Select-Object -First 1
} until ($notice -or $task.HasExited -or (Get-Date) -gt $limit)
if (!$notice) { throw 'No progress notification' }
[xml]$xml = $notice.Content.GetXml()
$button = @($xml.toast.actions.action | Where-Object { $_.arguments -match "^zyl-local-transfer://$Action/[0-9a-f-]{36}$" })
if ($button.Count -ne 1 -or $button[0].activationType -ne 'protocol') { throw 'Invalid action' }
Start-Process -FilePath $button[0].arguments
"Action $Action, PID $($task.Id), path $dest"
if ($Action -eq 'details') {
    if ($xml.toast.launch -ne $button[0].arguments) { throw 'Body and details button target different tasks' }
    $limit = (Get-Date).AddSeconds(8)
    do {
        Start-Sleep -Milliseconds 100
        $center = Get-Process -Name Zyl.Desktop -ErrorAction Ignore | Where-Object {
            $_.Path -eq $exe -and $_.Id -ne $task.Id -and $_.MainWindowHandle.ToInt64() -and $_.Responding
        }
    } until ($center -or (Get-Date) -gt $limit)
    if (!$center) { throw 'No operation center window' }
    'Separate center window is responsive'
    if (!$task.WaitForExit(90000) -or $task.ExitCode -ne 0 -or !(Get-ChildItem -LiteralPath $dest -Force)) { throw 'Task did not finish' }
    'Operation finished'
} else {
    if (!$task.WaitForExit(15000) -or $task.ExitCode -ne 0 -or (Get-ChildItem -LiteralPath $dest -Force)) { throw 'Cancel failed' }
    'Cancelled, no output or staging files'
}
