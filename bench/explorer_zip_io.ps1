# Измеряет обработчик ZIP Проводника через Shell.Application. CopyHere может
# вернуть управление до записи данных; ожидаем полный каталог ZIP или дерево файлов.
param(
    [Parameter(Mandatory)][ValidateSet('pack','extract')][string]$Mode,
    [Parameter(Mandatory)][string]$Source,
    [Parameter(Mandatory)][string]$Destination,
    [Parameter(Mandatory)][int]$FileCount,
    [Parameter(Mandatory)][long]$InputBytes
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$shell = New-Object -ComObject Shell.Application
$watch = [Diagnostics.Stopwatch]::StartNew()
if ($Mode -eq 'pack') {
    [IO.Compression.ZipFile]::Open($Destination, 'Create').Dispose()
} else {
    [IO.Directory]::CreateDirectory($Destination) | Out-Null
}
$from = $shell.NameSpace($Source)
$to = $shell.NameSpace($Destination)
if (!$from -or !$to) { throw 'ZIP namespace unavailable' }
$to.CopyHere($from.Items(), 1556)
while ($watch.Elapsed.TotalMinutes -lt 10) {
    if ($Mode -eq 'pack') {
        try {
            $reader = [IO.Compression.ZipFile]::OpenRead($Destination)
            try {
                $count = 0
                $bytes = 0L
                foreach ($entry in $reader.Entries) {
                    if ($entry.Name) { ++$count; $bytes += $entry.Length }
                }
                $ready = $count -eq $FileCount -and $bytes -eq $InputBytes
            } finally { $reader.Dispose() }
        } catch [IO.InvalidDataException] { $ready = $false }
          catch [IO.IOException] { $ready = $false }
    } else {
        $files = [IO.DirectoryInfo]::new($Destination).GetFiles('*','AllDirectories')
        $ready = $files.Length -eq $FileCount
        if ($ready) {
            $bytes = 0L
            foreach ($file in $files) { $bytes += $file.Length }
            $ready = $bytes -eq $InputBytes
        }
    }
    if ($ready) {
        $watch.Stop()
        $watch.Elapsed.TotalSeconds.ToString('R',[CultureInfo]::InvariantCulture)
        return
    }
    Start-Sleep -Milliseconds 25
}
throw 'ZIP operation timed out'
