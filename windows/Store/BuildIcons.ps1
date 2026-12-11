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
$config = Join-Path ([IO.Path]::GetTempPath()) ("zyl-pri-{0}.xml" -f [guid]::NewGuid())
try {
    & $MakePri createconfig /cf $config /dq en-US /o
    if ($LASTEXITCODE) { throw 'Не удалось подготовить конфигурацию индекса значков' }
    & $MakePri new /pr $Stage /cf $config /mn "$Stage/AppxManifest.xml" /of "$Stage/resources.pri" /o
    if ($LASTEXITCODE) { throw 'Не удалось создать индекс ресурсов MSIX' }
} finally { if (Test-Path -LiteralPath $config) { Remove-Item -LiteralPath $config } }
