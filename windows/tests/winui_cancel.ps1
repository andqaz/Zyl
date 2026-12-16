# Проверяет паузу, продолжение и отмену в настоящей карточке плавающей панели.
# Работает только с AsyncProbe и его дочерним окном в личном журнале прогона.
param([Parameter(Mandatory)][string]$Probe)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$exe = (Resolve-Path -LiteralPath $Probe).Path
if ([IO.Path]::GetFileName($exe) -ne 'AsyncProbe.exe') { throw 'Requires AsyncProbe' }
$build = (Resolve-Path -LiteralPath "$PSScriptRoot/../../build").Path
if ((Get-Item -LiteralPath $build).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw 'Unexpected build link'}
$root = New-Item -ItemType Directory -Path (Join-Path $build ("winui-cancel-" + [guid]::NewGuid().ToString("N")))
$previous = $env:ZYL_ASYNC_TEST
try {
    $env:ZYL_ASYNC_TEST = $root.FullName
    $inputPath = Join-Path $root 'Source.bin'
    $output = New-Item -ItemType Directory -Path "$root/Result"
    $buffer = [byte[]]::new(1MB)
    $stream = [IO.File]::Create($inputPath)
    try {
        foreach ($i in 1..192) {
            [Security.Cryptography.RandomNumberGenerator]::Fill($buffer)
            $stream.Write($buffer,0,$buffer.Length)
        }
    } finally { $stream.Dispose() }
    $before = (Get-FileHash -LiteralPath $inputPath).Hash
    $job = Start-Process -FilePath $exe -ArgumentList "create `"$inputPath`" `"$output/CancelProbe.7z`"" -WindowStyle Hidden -PassThru
    $panel = $null
    $cancel = $null
    $deadline = [datetime]::UtcNow.AddSeconds(12)
    $condition = [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::AutomationIdProperty, 'Cancel')
    do {
        Start-Sleep -Milliseconds 90
        if (!$panel) {
            $child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($job.Id) AND Name='AsyncProbe.exe'" |
                Where-Object { $_.ExecutablePath -eq $exe -and $_.CommandLine -like '*--zyl-transfer-stack*' } | Select-Object -First 1
            if ($child) { $panel = Get-Process -Id $child.ProcessId }
        }
        if (!$panel) {continue}
        $panel.Refresh()
        if (!$panel.MainWindowHandle.ToInt64()) {continue}
        $window = [Windows.Automation.AutomationElement]::FromHandle($panel.MainWindowHandle)
        $cancel = $window.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
        $pause = $window.FindFirst(4, [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::AutomationIdProperty, 'Pause'))
    } until (($cancel -and $cancel.Current.IsEnabled -and $pause -and $pause.Current.IsEnabled) -or $job.HasExited -or [datetime]::UtcNow -gt $deadline)
    if (!$cancel -or $job.HasExited) {throw "No Cancel button, panel $($panel.Id), job $($job.Id), exit $($job.ExitCode)"}
    $pauseName = $pause.Current.Name
    foreach ($resume in @($false, $true)) {
        $pause.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
        $deadline = [datetime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 80
            $state = $pause.Current
            if ([datetime]::UtcNow -gt $deadline) {throw "Pause or resume timeout"}
        } until ($state.IsEnabled -and (($state.Name -eq $pauseName) -eq $resume))
    }
    Write-Output "PASS pause and resume via WinUI buttons"
    $cancel.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    if (!$job.WaitForExit(15000) -or $job.ExitCode -ne 0) {throw 'Archive job did not exit cleanly'}
    if (Get-ChildItem -LiteralPath $output.FullName -Force) {throw 'Cancellation left output files'}
    if ((Get-FileHash -LiteralPath $inputPath).Hash -ne $before) {throw 'Source changed'}
    if (!$panel.WaitForExit(12000)) {throw 'Operations panel still active'}
    Write-Output "PASS cancel button, no output, source SHA-256 $before, both processes exited"
} finally {
    $env:ZYL_ASYNC_TEST = $previous
    if ($job -and !$job.HasExited) { [void]$job.WaitForExit(60000) }
    if ($panel -and !$panel.HasExited) { [void]$panel.WaitForExit(12000) }
    $resolved = (Resolve-Path -LiteralPath $root.FullName).Path
    if ([IO.Path]::GetDirectoryName($resolved) -ne $build -or $root.Name -notmatch '^winui-cancel-[a-f0-9]{32}$' -or
        ($root.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        (Get-ChildItem -LiteralPath $resolved -Force -Recurse -Attributes ReparsePoint)) {throw 'Unexpected test directory'}
    if ((!$job -or $job.HasExited) -and (!$panel -or $panel.HasExited)) {Remove-Item -LiteralPath $resolved -Recurse -Force}
}
