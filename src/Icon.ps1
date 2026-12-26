Add-Type -AssemblyName System.Drawing
$bmp=[System.Drawing.Bitmap]::new(64,64)
$g=[System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode="AntiAlias"
function Draw-RoundedTile([int]$x,[int]$y,[int]$size,[int]$r,[string]$color) {
    $brush=[System.Drawing.SolidBrush]::new([System.Drawing.ColorTranslator]::FromHtml($color))
    $shape=[System.Drawing.Drawing2D.GraphicsPath]::new()
    $shape.AddArc($x,$y,$r,$r,180,90)
    $shape.AddArc($x+$size-$r,$y,$r,$r,270,90)
    $shape.AddArc($x+$size-$r,$y+$size-$r,$r,$r,0,90)
    $shape.AddArc($x,$y+$size-$r,$r,$r,90,90)
    $shape.CloseFigure()
    $g.FillPath($brush,$shape)
    $shape.Dispose()
    $brush.Dispose()
}
Draw-RoundedTile 2 2 49 17 "#438AED"
Draw-RoundedTile 11 11 52 20 "#142436"
Draw-RoundedTile 15 15 45 14 "#80D7FF"
$pen=[System.Drawing.Pen]::new([System.Drawing.ColorTranslator]::FromHtml("#112636"),5)
$pen.StartCap="Round";$pen.EndCap="Round";$pen.LineJoin="Round"
$g.DrawLines($pen,[System.Drawing.Point[]]@([System.Drawing.Point]::new(25,38),[System.Drawing.Point]::new(34,46),[System.Drawing.Point]::new(50,29)))
$icon=[System.Drawing.Icon]::FromHandle($bmp.GetHicon())
$stream=[System.IO.File]::Create((Join-Path $PSScriptRoot 'Panel.ico'))
$icon.Save($stream);$stream.Close()
$icon.Dispose();$g.Dispose();$bmp.Dispose()
