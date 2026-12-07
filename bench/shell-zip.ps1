# Упаковка файлов штатным обработчиком ZIP оболочки Windows с ожиданием центрального каталога.
param(
    [Parameter(Mandatory)][string]$SourceDirectory,
    [Parameter(Mandatory)][string]$Archive
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$files = @(Get-ChildItem -LiteralPath $SourceDirectory -File)
if ($files.Count -eq 0) { throw 'Ожидается плоский непустой набор файлов' }
$emptyZip = [System.IO.Compression.ZipFile]::Open($Archive, 'Create')
$emptyZip.Dispose()
$shell = New-Object -ComObject Shell.Application
$folder = $shell.NameSpace($SourceDirectory)
$zipFolder = $shell.NameSpace($Archive)
if ($null -eq $zipFolder -or $null -eq $folder) { throw 'Обработчик ZIP недоступен' }
$zipFolder.CopyHere($folder.Items(), 1556)
# CopyHere завершается до окончания копирования. Готовность проверяется открытием ZIP в режиме совместного чтения.
$deadline = [DateTime]::UtcNow.AddSeconds(60)
do {
    Start-Sleep -Milliseconds 50
    $stream = $null
    $reader = $null
    try {
        $stream = [IO.File]::Open($Archive, 'Open', 'Read', 'ReadWrite')
        $reader = [IO.Compression.ZipArchive]::new($stream)
        if ($reader.Entries.Count -eq $files.Count) { return }
    } catch [IO.IOException] {
        Write-Verbose $_
    } catch [IO.InvalidDataException] {
        Write-Verbose $_
    } finally {
        if ($reader) { $reader.Dispose() }
        if ($stream) { $stream.Dispose() }
    }
} while ([DateTime]::UtcNow -lt $deadline)
throw 'Истекло время ожидания ZIP'
