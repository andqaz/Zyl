# Готовит значки приложения для оболочки Windows и индексирует их для MSIX.
# Малые размеры строятся из исходного PNG, чтобы меню не уменьшало готовую плитку.
param([Parameter(Mandatory)][string]$Stage, [Parameter(Mandatory)][string]$MakePri)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$assets = Join-Path $Stage 'Assets'
$image = [Drawing.Image]::FromFile("$assets/Zyl.png")
try {
    foreach ($size in 16,20,24,32,40,44,48,50,64,96,150,256) {
        $names = @()
        if ($size -in 44,50,150) { $names += "Store$size.png" }
        if ($size -ne 50 -and $size -ne 150) {
            $names += "AppIcon.targetsize-$size.png", "AppIcon.targetsize-${size}_altform-unplated.png"
        }
        if ($size -eq 44) { $names += 'AppIcon.png' }
        $bitmap = [Drawing.Bitmap]::new($size,$size)
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        try {
            $graphics.CompositingMode = [Drawing.Drawing2D.CompositingMode]::SourceCopy
            $graphics.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::Half
            $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $graphics.DrawImage($image,0,0,$size,$size)
            foreach ($name in $names) { $bitmap.Save("$assets/$name",[Drawing.Imaging.ImageFormat]::Png) }
        } finally { $graphics.Dispose(); $bitmap.Dispose() }
    }
} finally { $image.Dispose() }
# Только полные пакеты регистрируют типы файлов. Малый пакет идентичности
# классического установщика содержит один логотип и не требует кадров документов.
foreach ($icon in Get-ChildItem -LiteralPath $assets -Filter '*.ico' -File) {
    $name = $icon.BaseName
    if ($name -in 'Zyl','Sfx') { continue }
    $ico = [IO.File]::ReadAllBytes("$assets/$name.ico")
    $count = [BitConverter]::ToUInt16($ico, 4)
    # Берём готовый PNG из ICONDIR без декодирования и повторной интерполяции.
    for ($i = 0; $i -lt $count; $i++) {
        $entry = 6 + 16 * $i
        $size = [int]$ico[$entry]
        if (!$size) { $size = 256 }
        $length = [BitConverter]::ToUInt32($ico, $entry + 8)
        $offset = [BitConverter]::ToUInt32($ico, $entry + 12)
        if ($offset + $length -gt $ico.Length -or [BitConverter]::ToUInt32($ico, $offset) -ne 0x474E5089) {
            throw "Invalid PNG frame in $name.ico ($size)"
        }
        $frame = [byte[]]::new($length)
        [Array]::Copy($ico, $offset, $frame, 0, $length)
        [IO.File]::WriteAllBytes("$assets/$name.targetsize-$size.png", $frame)
    }
}
$config = Join-Path ([IO.Path]::GetTempPath()) ("zyl-pri-{0}.xml" -f [guid]::NewGuid())
try {
    & $MakePri createconfig /cf $config /dq en-US /o
    if ($LASTEXITCODE) { throw 'Не удалось подготовить конфигурацию индекса значков' }
    & $MakePri new /pr $Stage /cf $config /mn "$Stage/AppxManifest.xml" /of "$Stage/resources.pri" /o
    if ($LASTEXITCODE) { throw 'Не удалось создать индекс ресурсов MSIX' }
} finally { if (Test-Path -LiteralPath $config) { Remove-Item -LiteralPath $config } }
