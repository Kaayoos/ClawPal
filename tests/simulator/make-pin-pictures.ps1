# Draws the fictional pictures the simulator's Pins scenes pin, as the PC app would send them:
# baseline JPEGs. Run once after changing them; the JPEGs are committed beside this script.
Add-Type -AssemblyName System.Drawing
$out = Join-Path $PSScriptRoot 'pins'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$codec = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object MimeType -eq 'image/jpeg'
$quality = New-Object System.Drawing.Imaging.EncoderParameters 1
$quality.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter ([System.Drawing.Imaging.Encoder]::Quality), 82L

function New-Picture([int]$w, [int]$h, [scriptblock]$draw, [string]$name) {
    $bitmap = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bitmap)
    $g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'ClearTypeGridFit'
    & $draw $g $w $h
    $g.Dispose()
    $bitmap.Save((Join-Path $out $name), $codec, $quality)
    $bitmap.Dispose()
}
function Brush([string]$hex) { New-Object System.Drawing.SolidBrush ([System.Drawing.ColorTranslator]::FromHtml($hex)) }
function Pen([string]$hex, [float]$width) { New-Object System.Drawing.Pen ([System.Drawing.ColorTranslator]::FromHtml($hex)), $width }

# A build dashboard, wider than the screen so 1:1 can pan it.
New-Picture 960 540 {
    param($g, $w, $h)
    $g.Clear([System.Drawing.ColorTranslator]::FromHtml('#14171C'))
    $g.FillRectangle((Brush '#1D2229'), 0, 0, $w, 56)
    $title = New-Object System.Drawing.Font 'Segoe UI Semibold', 20
    $small = New-Object System.Drawing.Font 'Segoe UI', 13
    $big = New-Object System.Drawing.Font 'Segoe UI Semibold', 40
    $g.DrawString('Harbor CI  -  main', $title, (Brush '#E8EDF2'), 24, 12)
    $g.DrawString('Build 482', $small, (Brush '#8A96A3'), 760, 20)
    $cards = @(@('Passing', '#3FB950', 'Tests 1,284'), @('12m 40s', '#58A6FF', 'Duration'), @('3', '#F0B429', 'Warnings'))
    for ($i = 0; $i -lt 3; $i++) {
        $x = 24 + $i * 312
        $g.FillRectangle((Brush '#1D2229'), $x, 80, 288, 130)
        $g.DrawString($cards[$i][0], $big, (Brush $cards[$i][1]), $x + 18, 100)
        $g.DrawString($cards[$i][2], $small, (Brush '#8A96A3'), $x + 22, 168)
    }
    $g.FillRectangle((Brush '#1D2229'), 24, 232, 912, 284)
    $g.DrawString('Build time, last 30 runs', $small, (Brush '#8A96A3'), 44, 248)
    $points = New-Object 'System.Collections.Generic.List[System.Drawing.PointF]'
    for ($i = 0; $i -lt 30; $i++) { $points.Add((New-Object System.Drawing.PointF (60 + $i * 29.5), (430 - 70 * [Math]::Sin($i / 3.2) - $i * 2.2))) }
    $g.DrawLines((Pen '#58A6FF' 4), $points.ToArray())
    for ($i = 0; $i -lt 30; $i++) { $g.FillRectangle((Brush '#2B3440'), 58 + $i * 29.5, 470, 18, 30) }
} 'dashboard.jpg'
# A tall chat column, narrower than the screen.
New-Picture 420 600 {
    param($g, $w, $h)
    $g.Clear([System.Drawing.ColorTranslator]::FromHtml('#F4F1EC'))
    $g.FillRectangle((Brush '#2F5D50'), 0, 0, $w, 64)
    $font = New-Object System.Drawing.Font 'Segoe UI', 14
    $head = New-Object System.Drawing.Font 'Segoe UI Semibold', 17
    $g.DrawString('#launch-room', $head, (Brush '#FFFFFF'), 20, 18)
    $lines = @(@(0, 'Staging is green again.'), @(1, 'Nice. Shipping at 3?'), @(0, 'Yes, after the smoke test.'), @(1, 'I will post the notes.'), @(0, 'Thanks!'))
    $y = 90
    foreach ($line in $lines) {
        $mine = $line[0] -eq 1
        $x = if ($mine) { 120 } else { 20 }
        $g.FillRectangle((Brush $(if ($mine) { '#2F5D50' } else { '#FFFFFF' })), $x, $y, 280, 72)
        $g.DrawString($line[1], $font, (Brush $(if ($mine) { '#FFFFFF' } else { '#26302C' })), $x + 16, $y + 22)
        $y += 96
    }
} 'chat.jpg'

# A small selection: a countdown, which the display grows to fill the well.
New-Picture 240 110 {
    param($g, $w, $h)
    $g.Clear([System.Drawing.ColorTranslator]::FromHtml('#101820'))
    $font = New-Object System.Drawing.Font 'Segoe UI Semibold', 44
    $g.DrawString('12:48', $font, (Brush '#FFB000'), 34, 16)
} 'timer.jpg'

# The PC app sends the smallest screen at most twice its size, so it gets smaller copies.
function Save-Smaller([string]$name, [int]$w, [int]$h) {
    $full = [System.Drawing.Image]::FromFile((Join-Path $out "$name.jpg"))
    $small = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($small)
    $g.InterpolationMode = 'HighQualityBicubic'
    $g.DrawImage($full, 0, 0, $w, $h)
    $g.Dispose(); $full.Dispose()
    $small.Save((Join-Path $out "$name-small.jpg"), $codec, $quality)
    $small.Dispose()
}
Save-Smaller 'dashboard' 640 360
Save-Smaller 'chat' 280 400
