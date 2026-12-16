# Объединяет два Store-пакета одной версии и идентичности в архитектурный MSIXBundle.
# Принимает файлы из изолированных сборок x64 и ARM64, результат сохраняет рядом с x64.
param([Parameter(Mandatory)][string]$X64,[Parameter(Mandatory)][string]$Arm64)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$inputs=@{x64=(Resolve-Path $X64).Path;arm64=(Resolve-Path $Arm64).Path}
$sdk=Get-ChildItem "${env:ProgramFiles(x86)}/Windows Kits/10/bin/*/x64/makeappx.exe" |
    Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
if(!$sdk){throw 'Requires MakeAppx'}
$build = (Resolve-Path "$PSScriptRoot/../../build").Path
if ((Get-Item -LiteralPath $build).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw 'Unexpected build link'}
$stage=New-Item -ItemType Directory -Path (Join-Path $build ("bundle-" + [guid]::NewGuid()))
try{
    foreach($arch in 'x64','arm64'){
        $zip=[IO.Compression.ZipFile]::OpenRead($inputs[$arch])
        try{
            $xml=[xml]::new()
            $stream=$zip.GetEntry('AppxManifest.xml').Open()
            try{$xml.Load($stream)}finally{$stream.Dispose()}
            $identity=$xml.Package.Identity
            if($identity.ProcessorArchitecture -ne $arch){throw "Expected $arch package"}
            $capabilities=@($xml.Package.Capabilities.ChildNodes | Where-Object NodeType -eq Element | ForEach-Object {$_.GetAttribute('Name')})
            $elevation='allowElevation' -in $capabilities
            if ($elevation -ne ($null -ne $zip.GetEntry('Zyl.Publish.exe'))) {throw 'Elevation manifest and helper mismatch'}
            if($arch -eq 'x64'){$expected=$identity; $expectedElevation=$elevation}
            if ($expectedElevation -ne $elevation){throw 'Mixed Store elevation policies'}
            foreach($key in 'Name','Version','Publisher'){
                if($identity.$key -cne $expected.$key){throw "Package identity mismatch: $key"}
            }
        }finally{$zip.Dispose()}
        Copy-Item -LiteralPath $inputs[$arch] -Destination $stage
    }
    $variant=if($expectedElevation){'-Elevation'}else{''}
    $output=Join-Path (Split-Path $inputs.x64) "Zyl-$($expected.Version)-Store-x64-arm64$variant.msixbundle"
    & $sdk.FullName bundle /d $stage.FullName /p $output /bv $expected.Version /o
    if($LASTEXITCODE){throw 'Store bundle failed'}
    Get-Item -LiteralPath $output
}finally{
    if ($stage.Parent.FullName -ne $build -or $stage.Name -notmatch '^bundle-[0-9a-f-]{36}$' -or
        (Get-Item -LiteralPath $stage.FullName).Attributes -band [IO.FileAttributes]::ReparsePoint -or
        (Get-ChildItem -LiteralPath $stage.FullName -Force -Attributes ReparsePoint)) {throw 'Unexpected bundle directory'}
    Get-ChildItem -LiteralPath $stage.FullName -File | Remove-Item
    Remove-Item -LiteralPath $stage.FullName
}
