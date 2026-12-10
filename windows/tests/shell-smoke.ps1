# Вызывает зарегистрированные команды Zyl на изолированных архивах и проверяет дерево Win32 через UI Automation.
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,UIAutomationClientsideProviders
$null=[System.Windows.Automation.AutomationElement]::RootElement.FindAll(2,[System.Windows.Automation.Condition]::TrueCondition)
$work = New-Item -Type Directory (Join-Path ([IO.Path]::GetTempPath()) ("ZylShellCheck-" + [guid]::NewGuid()))
$classes = "HKCU:\Software\Classes"
$started = @()

function Start-Verb([string]$key, [string]$item) {
    $command = (Get-Item -LiteralPath "$classes\$key\command").GetValue("")
    if ($command -notmatch '^"([^"]+)" (browse|create|extract) "%1"$') { throw $command }
    Start-Process $Matches[1] -ArgumentList ($Matches[2] + ' "' + $item + '"') -PassThru
}

function Wait-Text($process, [string]$label) {
    foreach ($i in 1..60) {
        Start-Sleep -Milliseconds 150
        $process.Refresh()
        if ($process.HasExited) { throw "Окно закрылось." }
        if ($process.MainWindowHandle -eq [IntPtr]::Zero) { continue }
        $window = [System.Windows.Automation.AutomationElement]::FromHandle($process.MainWindowHandle)
        $children = $window.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)
        if ($children | Where-Object { $_.Current.Name -eq $label }) { return }
    }
    throw "Интерфейс не показал $label"
}
try {
    $exe = Join-Path $env:LOCALAPPDATA "Programs/Zyl/zyl.exe"
    $src = New-Item -Type Directory "$work/source"
    $root = New-Item -Type Directory "$src/Жоба"
    "тест" | Set-Content "$root/Қазақ.txt"
    foreach ($ext in "zip","7z") {
        $archive = "$work/sample.$ext"
        & $exe pack $src.FullName $archive | Out-Null
        if ($LASTEXITCODE) { throw "pack $ext" }
        $browser = Start-Verb "SystemFileAssociations\.$ext\shell\Zyl.Browse" $archive
        $started += $browser
        Wait-Text $browser "Жоба"
        [void]$browser.CloseMainWindow()
        foreach ($round in 1..2) {
            $p = Start-Verb "Zyl.Archive.$ext\shell\open" $archive
            $started += $p
            for($attempt=0; $attempt -lt 60 -and !$p.WaitForExit(150); $attempt++){
                $scope=[System.Windows.Automation.AutomationElement]::RootElement
                $controls=$scope.FindAll(2,[System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ProcessIdProperty,$p.Id))
                foreach($control in $controls){
                    $skip=$control.FindFirst(4,[System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::AutomationIdProperty,'123'))
                    if($skip){$skip.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke();break}
                }
            }
            if (!$p.HasExited -or $p.ExitCode) { throw "extract $ext" }
            $folder = "Жоба"
            if ((Get-FileHash "$work/$folder/Қазақ.txt").Hash -ne (Get-FileHash "$root/Қазақ.txt").Hash) { throw $folder }
        }
        $single = "$work/flat-$ext.$ext"
        & $exe pack "$root/Қазақ.txt" $single | Out-Null
        $p = Start-Verb "Zyl.Archive.$ext\shell\open" $single
        $started += $p
        if (!$p.WaitForExit(15000) -or !(Test-Path "$work/flat-$ext/Қазақ.txt")) { throw $single }
        Write-Output "OK browse, extract, root, collision, flat ($ext)"
    }
    foreach ($kind in "*","Directory") {
        $item = if ($kind -eq "*") { "$root/Қазақ.txt" } else { $root.FullName }
        $shell = New-Object -ComObject Shell.Application
        $folder = $shell.Namespace([IO.Path]::GetDirectoryName($item))
        $folder.ParseName([IO.Path]::GetFileName($item)).InvokeVerb('Zyl.Create')
        for ($attempt=0; $attempt -lt 100; $attempt++) {
            if ((Test-Path ([IO.Path]::ChangeExtension($item,".zip"))) -or (Test-Path ([IO.Path]::ChangeExtension($item,".7z")))) { break }
            Start-Sleep -Milliseconds 100
        }
        if(!(Test-Path ([IO.Path]::ChangeExtension($item,".zip"))) -and !(Test-Path ([IO.Path]::ChangeExtension($item,".7z")))){throw "Архив отсутствует"}
        Write-Output "OK create archive ($kind)"
    }
} finally {
    foreach ($p in $started) { if (!$p.HasExited) { $p.Kill(); $p.WaitForExit() } }
    $actual = [IO.Path]::GetFullPath($work.FullName)
    if ([IO.Path]::GetDirectoryName($actual) -eq [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()) -and $work.Name -like "ZylShellCheck-*") {
        Remove-Item -LiteralPath $actual -Recurse -Force
    }
}
