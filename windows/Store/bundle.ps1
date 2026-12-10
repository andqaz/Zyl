# Объединяет два Store-пакета одной версии и идентичности в архитектурный MSIXBundle.
# Принимает файлы из изолированных сборок x64 и ARM64, результат сохраняет рядом с x64.
param([Parameter(Mandatory)][string]$X64,[Parameter(Mandatory)][string]$Arm64)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$inputs=@{x64=(Resolve-Path $X64).Path;arm64=(Resolve-Path $Arm64).Path}
$sdk=Get-ChildItem "${env:ProgramFiles(x86)}/Windows Kits/10/bin/*/x64/makeappx.exe" |
    Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
if(!$sdk){throw 'Requires MakeAppx'}
$stage=New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid()))
try{
    foreach($arch in 'x64','arm64'){
        $zip=[IO.Compression.ZipFile]::OpenRead($inputs[$arch])
        try{
            $xml=[xml]::new()
            $stream=$zip.GetEntry('AppxManifest.xml').Open()
            try{$xml.Load($stream)}finally{$stream.Dispose()}
            $identity=$xml.Package.Identity
            if($identity.ProcessorArchitecture -ne $arch){throw "Expected $arch package"}
            if($arch -eq 'x64'){$expected=$identity}
            foreach($key in 'Name','Version','Publisher'){
                if($identity.$key -cne $expected.$key){throw "Package identity mismatch: $key"}
            }
        }finally{$zip.Dispose()}
        Copy-Item -LiteralPath $inputs[$arch] -Destination $stage
    }
    $output=Join-Path (Split-Path $inputs.x64) "Zyl-$($expected.Version)-Store-x64-arm64.msixbundle"
    & $sdk.FullName bundle /d $stage.FullName /p $output /bv $expected.Version /o
    if($LASTEXITCODE){throw 'Store bundle failed'}
    Get-Item -LiteralPath $output
}finally{
    Get-ChildItem -LiteralPath $stage.FullName -File | Remove-Item
    Remove-Item -LiteralPath $stage.FullName
}
