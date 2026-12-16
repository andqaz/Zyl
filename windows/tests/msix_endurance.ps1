# Проверяет установленный MSIX через активацию Windows. В каждой паре
# операций измеряет процесс команды и сверяет извлечённые файлы с эталоном.
param([ValidateRange(1,50)][int]$Rounds=20)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/msix_activation.ps1"
$build=(Resolve-Path "$PSScriptRoot/../../build").Path
if((Get-Item -LiteralPath $build).LinkType){throw 'Unexpected build link'}
$root=New-Item -ItemType Directory -Path "$build/msix-stress-$([guid]::NewGuid().ToString('N'))"

# Запускает только обработчик указанного пакета и ждёт его завершения.
function Invoke-ZylTransfer([string]$Action,[string]$Source,[string]$Target){
    $watch=[Diagnostics.Stopwatch]::StartNew()
    $process=Start-ZylPackageTest "$Action `"$Source`" `"$Target`""
    $peak=0L
    try{
        while(!$process.WaitForExit(25)){
            if($watch.Elapsed.TotalSeconds -gt 45){throw "Timeout $Action $Source"}
            $process.Refresh()
            $peak=[Math]::Max($peak,$process.PeakWorkingSet64)
        }
        if($process.ExitCode -ne 0){throw "Exit $($process.ExitCode) $Action"}
        Write-Host "$Action $($watch.ElapsedMilliseconds) ms peakWS $peak"
    } finally {
        if(!$process.HasExited){$process.Kill(); $process.WaitForExit()}
        $process.Dispose()
    }
}

try{
    $source=New-Item -ItemType Directory -Path "$root/Original"
    $null=New-Item -ItemType Directory -Path "$source/Folder/Empty" -Force
    $expected=@{}
    foreach($name in 'Документ.txt','Folder/Құжат.bin','Folder/写真.csv'){
        $data=New-Object byte[] 65536
        [Security.Cryptography.RandomNumberGenerator]::Fill($data)
        [IO.File]::WriteAllBytes("$source/$name",$data)
        $expected[$name]=(Get-FileHash -LiteralPath "$source/$name").Hash
    }
    Write-Host ($expected|ConvertTo-Json -Compress)
    for($i=0;$i -lt $Rounds;$i++){
        foreach($ext in 'zip','7z','tar','tar.gz','tar.zst'){
            $archive="$root/set-$i.$ext"
            $out=New-Item -ItemType Directory -Path "$root/out-$i-$ext"
            Invoke-ZylTransfer create $source $archive
            $hash=(Get-FileHash -LiteralPath $archive).Hash
            Invoke-ZylTransfer extract $archive "$out/restored"
            $files=@(Get-ChildItem -LiteralPath $out -Recurse -File)
            $top=@($files|Where-Object Name -eq 'Документ.txt')
            if($files.Count -ne 3 -or $top.Count -ne 1){throw "Unexpected output $archive"}
            $base=$top[0].DirectoryName
            if(!(Test-Path -LiteralPath "$base/Folder/Empty" -PathType Container)){throw "Missing folder $archive"}
            foreach($name in $expected.Keys){
                if((Get-FileHash -LiteralPath "$base/$name").Hash -ne $expected[$name]){throw "SHA-256 $name"}
            }
            if((Get-FileHash -LiteralPath $archive).Hash -ne $hash){throw "Modified $archive"}
            Write-Host "PASS $i $ext $((Get-Item $archive).Length) $hash"
        }
    }
} finally {
    $path=(Resolve-Path -LiteralPath $root.FullName).Path
    if([IO.Path]::GetDirectoryName($path) -ne $build -or $root.Name -notmatch '^msix-stress-[0-9a-f]{32}$' -or
        (Get-Item -LiteralPath $path).LinkType -or (Get-ChildItem -LiteralPath $path -Recurse -Force -Attributes ReparsePoint)){
        throw 'Unexpected stress directory'
    }
    Remove-Item -LiteralPath $path -Recurse
}
