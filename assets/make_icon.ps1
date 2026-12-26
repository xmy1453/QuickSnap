param(
    [string]$OutputPath = "$PSScriptRoot\app.ico"
)

Add-Type -AssemblyName System.Drawing

function New-IconPngBytes {
    param([int]$Size)
    $bmp = New-Object System.Drawing.Bitmap($Size, $Size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $s = [float]$Size
    $pad = $s * 0.06
    $r = $s * 0.22
    $rectX = $pad
    $rectY = $pad
    $rectW = $s - $pad * 2
    $rectH = $s - $pad * 2

    # Rounded dark badge background
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2
    $path.AddArc($rectX, $rectY, $d, $d, 180, 90)
    $path.AddArc($rectX + $rectW - $d, $rectY, $d, $d, 270, 90)
    $path.AddArc($rectX + $rectW - $d, $rectY + $rectH - $d, $d, $d, 0, 90)
    $path.AddArc($rectX, $rectY + $rectH - $d, $d, $d, 90, 90)
    $path.CloseFigure()

    $p1 = New-Object System.Drawing.PointF(0, 0)
    $p2 = New-Object System.Drawing.PointF($s, $s)
    $bgBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        $p1, $p2,
        [System.Drawing.Color]::FromArgb(255, 18, 28, 45),
        [System.Drawing.Color]::FromArgb(255, 10, 16, 28)
    )
    $g.FillPath($bgBrush, $path)

    # Subtle outer border
    $borderPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(140, 56, 189, 248), [Math]::Max(1.0, $s * 0.03))
    $g.DrawPath($borderPen, $path)

    # Cyan viewfinder corners
    $cPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 56, 189, 248), [Math]::Max(1.5, $s * 0.09))
    $cPen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $cPen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $cPen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round

    $m = $s * 0.25
    $len = $s * 0.16
    # Top-left
    $g.DrawLines($cPen, [System.Drawing.PointF[]]@(
        (New-Object System.Drawing.PointF($m, ($m + $len))),
        (New-Object System.Drawing.PointF($m, $m)),
        (New-Object System.Drawing.PointF(($m + $len), $m))
    ))
    # Top-right
    $g.DrawLines($cPen, [System.Drawing.PointF[]]@(
        (New-Object System.Drawing.PointF(($s - $m - $len), $m)),
        (New-Object System.Drawing.PointF(($s - $m), $m)),
        (New-Object System.Drawing.PointF(($s - $m), ($m + $len)))
    ))
    # Bottom-left
    $g.DrawLines($cPen, [System.Drawing.PointF[]]@(
        (New-Object System.Drawing.PointF($m, ($s - $m - $len))),
        (New-Object System.Drawing.PointF($m, ($s - $m))),
        (New-Object System.Drawing.PointF(($m + $len), ($s - $m)))
    ))
    # Bottom-right
    $g.DrawLines($cPen, [System.Drawing.PointF[]]@(
        (New-Object System.Drawing.PointF(($s - $m - $len), ($s - $m))),
        (New-Object System.Drawing.PointF(($s - $m), ($s - $m))),
        (New-Object System.Drawing.PointF(($s - $m), ($s - $m - $len)))
    ))

    # Aperture / record accent dot
    $dotSize = $s * 0.22
    $dotX = ($s - $dotSize) * 0.5
    $dotY = ($s - $dotSize) * 0.5
    $dotBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 244, 63, 94))
    $g.FillEllipse($dotBrush, $dotX, $dotY, $dotSize, $dotSize)

    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $bytes = $ms.ToArray()

    $dotBrush.Dispose()
    $cPen.Dispose()
    $borderPen.Dispose()
    $bgBrush.Dispose()
    $path.Dispose()
    $ms.Dispose()
    $g.Dispose()
    $bmp.Dispose()
    return ,$bytes
}

$sizes = @(16, 32, 48, 256)
$pngs = @()
foreach ($sz in $sizes) {
    $pngs += ,(New-IconPngBytes -Size $sz)
}

$fs = [System.IO.File]::Create($OutputPath)
$bw = New-Object System.IO.BinaryWriter($fs)

# ICONDIR header
$bw.Write([UInt16]0)             # reserved
$bw.Write([UInt16]1)             # type = 1 (icon)
$bw.Write([UInt16]$sizes.Count)  # count

$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $sz = $sizes[$i]
    $data = $pngs[$i]
    $bw.Write([byte]($(if ($sz -ge 256) { 0 } else { $sz })))
    $bw.Write([byte]($(if ($sz -ge 256) { 0 } else { $sz })))
    $bw.Write([byte]0)                  # color count
    $bw.Write([byte]0)                  # reserved
    $bw.Write([UInt16]1)                # planes
    $bw.Write([UInt16]32)               # bpp
    $bw.Write([UInt32]$data.Length)     # bytes in res
    $bw.Write([UInt32]$offset)          # offset
    $offset += $data.Length
}

for ($i = 0; $i -lt $sizes.Count; $i++) {
    $bw.Write($pngs[$i])
}

$bw.Flush()
$bw.Dispose()
$fs.Dispose()
Write-Output "Generated icon: $OutputPath"
