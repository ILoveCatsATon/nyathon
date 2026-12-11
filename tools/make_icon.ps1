# Generates assets/nyathon.ico (a simple cat face, 16/32/48/256 px, PNG-compressed entries).
Add-Type -AssemblyName System.Drawing
$out = Join-Path (Split-Path $PSScriptRoot -Parent) "assets\nyathon.ico"
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null

function New-CatPng([int]$s) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = "AntiAlias"
    $g.Clear([System.Drawing.Color]::Transparent)
    $u = $s / 100.0
    function P($x, $y) { New-Object System.Drawing.PointF ([single]($x * $u)), ([single]($y * $u)) }
    $fur = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 245, 160, 70))
    $ink = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 40, 30, 30))
    $pink = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 255, 150, 170))
    $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 40, 30, 30)), ([single][Math]::Max(1, 3 * $u))
    $g.FillPolygon($fur, [System.Drawing.PointF[]]@((P 12 50), (P 14 8), (P 44 24)))     # left ear
    $g.FillPolygon($fur, [System.Drawing.PointF[]]@((P 88 50), (P 86 8), (P 56 24)))     # right ear
    $g.FillPolygon($pink, [System.Drawing.PointF[]]@((P 20 36), (P 21 18), (P 35 27)))
    $g.FillPolygon($pink, [System.Drawing.PointF[]]@((P 80 36), (P 79 18), (P 65 27)))
    $g.FillEllipse($fur, [single](8 * $u), [single](22 * $u), [single](84 * $u), [single](70 * $u))
    $g.FillEllipse($ink, [single](28 * $u), [single](46 * $u), [single](13 * $u), [single](17 * $u))
    $g.FillEllipse($ink, [single](59 * $u), [single](46 * $u), [single](13 * $u), [single](17 * $u))
    $g.FillPolygon($pink, [System.Drawing.PointF[]]@((P 45 66), (P 55 66), (P 50 72)))
    $g.DrawLine($pen, (P 50 72), (P 50 78))
    $g.DrawArc($pen, [single](38 * $u), [single](72 * $u), [single](12 * $u), [single](10 * $u), 0, 180)
    $g.DrawArc($pen, [single](50 * $u), [single](72 * $u), [single](12 * $u), [single](10 * $u), 0, 180)
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    ,$ms.ToArray()
}

$sizes = 16, 32, 48, 256
$pngs = foreach ($s in $sizes) { ,(New-CatPng $s) }
$fs = [System.IO.File]::Create($out)
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $s = $sizes[$i]
    $dim = if ($s -ge 256) { 0 } else { $s }
    $w.Write([byte]$dim); $w.Write([byte]$dim); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([uint16]1); $w.Write([uint16]32)
    $w.Write([uint32]$pngs[$i].Length); $w.Write([uint32]$offset)
    $offset += $pngs[$i].Length
}
foreach ($p in $pngs) { $w.Write([byte[]]$p) }
$w.Close()
Write-Host "wrote $out"
