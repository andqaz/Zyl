# Проверяет уведомления Zyl в Windows PowerShell 5.1 для локального MSIX или Portable.
# Читает только результаты запущенных тестовых операций из истории приложения.
param([string]$Portable)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$test = New-Item -ItemType Directory "$root/build/qa-toast-$([guid]::NewGuid())"
if ($Portable) {
    $app = (Resolve-Path "$Portable/Zyl.Desktop.exe").Path
    $id = 'Zyl.Desktop.Portable'
} else {
    $pkg = Get-AppxPackage Zyl.WinUI.Local
    $app = Join-Path $pkg.InstallLocation 'Zyl.Desktop.exe'
    $id = "$($pkg.PackageFamilyName)!Zyl"
}
$history = [Windows.UI.Notifications.ToastNotificationManager,Windows.UI.Notifications,ContentType=WindowsRuntime]::History
# Сопоставляет итоговый баннер с процессом и проверяет его фактическое содержимое.
function Test-ZylOperation([string]$Verb, [string]$Source, [string]$Target, [string]$Archive, [string]$Icon) {
    $process = Start-Process -FilePath $app -ArgumentList "$Verb ""$Source"" ""$Target""" -PassThru
    if (!$process.WaitForExit(20000) -or $process.ExitCode -ne 0) { throw "Operation failed: $Verb" }
    $deadline = (Get-Date).AddSeconds(4)
    do {
        Start-Sleep -Milliseconds 100
        $item = $history.GetHistory($id) | Where-Object { $_.Tag -eq "$($process.Id)" -and $_.Group -eq 'transfer' } | Select-Object -First 1
    } until (($item -and $item.Content.GetXml() -notmatch '<progress') -or (Get-Date) -gt $deadline)
    if (!$item) { throw "No notification for $Verb" }
    [xml]$xml = $item.Content.GetXml()
    $binding = $xml.toast.visual.binding
    $rows = $binding.SelectNodes('text')
    if ($rows.Count -ne 2 -or !$rows[0].InnerText.Contains($Archive) -or !$binding.image.src.EndsWith("/$Icon.png") -or !$rows[1].InnerText -or ($rows.InnerText -join '').Contains('\') -or $rows[0].InnerText.Contains('/')) {
        throw $xml.OuterXml
    }
    "$Verb | $($binding.image.src) | $($rows.InnerText -join ' | ')"
}
$source = Join-Path $test.FullName 'Sample.txt'
[IO.File]::WriteAllText($source,('Zyl' * 4096))
$folder = New-Item -ItemType Directory "$test/Output"
$zip = Join-Path $test.FullName 'Photos & Notes.zip'
Test-ZylOperation create $source $zip 'Photos & Notes.zip' Zip
Test-ZylOperation extract $zip "$folder/result.zip" 'Photos & Notes.zip' Zip
$copy = Get-ChildItem -LiteralPath $folder.FullName -Recurse -File -Filter 'Sample.txt'
if ((Get-FileHash $source).Hash -ne (Get-FileHash -LiteralPath $copy.FullName).Hash) { throw 'SHA-256 mismatch' }
'SHA-256 OK'
