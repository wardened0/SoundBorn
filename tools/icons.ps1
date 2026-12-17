param([Parameter(Mandatory=$true)][string]$Logo)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$source=[Drawing.Image]::FromFile((Resolve-Path -LiteralPath $Logo).Path)
$assets=(Resolve-Path (Join-Path $PSScriptRoot '..\assets')).Path
function Convert-BrandResource([int]$Size) {
    $bmp=[Drawing.Bitmap]::new($Size,$Size,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g=[Drawing.Graphics]::FromImage($bmp)
    $g.Clear([Drawing.Color]::Transparent)
    $g.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.DrawImage($source,0,0,$Size,$Size)
    $data=[IO.MemoryStream]::new()
    $bmp.Save($data,[Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose()
    $bmp.Dispose()
    return ,$data.ToArray()
}
$output=New-Item -ItemType Directory -Force -Path (Join-Path $PSScriptRoot '..\release')
[IO.File]::WriteAllBytes((Join-Path $output.FullName 'soundborn.png'),(Convert-BrandResource 1024))
[IO.File]::WriteAllBytes((Join-Path $assets 'app_icon.png'),(Convert-BrandResource 512))
Copy-Item -LiteralPath (Join-Path $assets 'app_icon.png') -Destination (Join-Path $assets 'brand.png')
$source.Dispose()
$source=[Drawing.Image]::FromFile((Join-Path $assets 'app_icon.png'))
$sizes=16,24,32,48,64,128,256
$writer=[IO.BinaryWriter]::new([IO.File]::Create((Join-Path $assets 'app.ico')))
try {
    $writer.Write([int16]0)
    $writer.Write([int16]1)
    $writer.Write([int16]$sizes.Count)
    $offset=6+16*$sizes.Count
    $frames=@()
    foreach($size in $sizes) {
        $frame=Convert-BrandResource $size
        $frames+=,$frame
        $writer.Write([byte]($size%256))
        $writer.Write([byte]($size%256))
        $writer.Write([int16]0)
        $writer.Write([int16]1)
        $writer.Write([int16]32)
        $writer.Write([int]$frame.Length)
        $writer.Write([int]$offset)
        $offset+=$frame.Length
    }
    foreach($frame in $frames) { $writer.Write([byte[]]$frame) }
} finally { $writer.Dispose(); $source.Dispose() }
