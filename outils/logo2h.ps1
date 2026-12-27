param([string]$Src, [string]$OutH, [string]$OutPng, [int]$MaxW = 300, [int]$MaxH = 226, [switch]$NomBleu, [string]$C0 = "1d3a9e", [string]$C1 = "6f9bff")
# Convertit le logo (encre marine + bleu sur fond blanc) en tableau pour le CYD :
# 1 octet par pixel = encre (bit 7 : 0 marine, 1 bleu) + opacitÃ© 0..127 (bits 0-6).
# Produit aussi un aperÃ§u PNG de la page 320 x 240 avec le mÃªme calcul que la carte.
Add-Type -AssemblyName System.Drawing
$img = [Drawing.Bitmap]::new($Src)

# 1) Cadre utile : pixels nettement non blancs
$x0 = $img.Width; $y0 = $img.Height; $x1 = 0; $y1 = 0
for ($y = 0; $y -lt $img.Height; $y += 2) { for ($x = 0; $x -lt $img.Width; $x += 2) {
  $p = $img.GetPixel($x, $y)
  if (($p.R + $p.G + $p.B) -lt 600) { if ($x -lt $x0) {$x0=$x}; if ($x -gt $x1) {$x1=$x}; if ($y -lt $y0) {$y0=$y}; if ($y -gt $y1) {$y1=$y} }
} }
$m = 6; $x0 = [Math]::Max(0,$x0-$m); $y0 = [Math]::Max(0,$y0-$m); $x1 = [Math]::Min($img.Width-1,$x1+$m); $y1 = [Math]::Min($img.Height-1,$y1+$m)
$cw = $x1 - $x0 + 1; $ch = $y1 - $y0 + 1
$s = [Math]::Min($MaxW / $cw, $MaxH / $ch)
$W = [int][Math]::Round($cw * $s); $H = [int][Math]::Round($ch * $s)

# 2) RÃ©duction de qualitÃ©
$small = [Drawing.Bitmap]::new($W, $H)
$g = [Drawing.Graphics]::FromImage($small)
$g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
$g.DrawImage($img, [Drawing.Rectangle]::new(0,0,$W,$H), [Drawing.Rectangle]::new($x0,$y0,$cw,$ch), 'Pixel')
$g.Dispose()

# 3) Encre et opacitÃ© : pixel = blanc*(1-a) + encre*a
$navy = @(13, 37, 71); $bleu = @(30, 64, 176)
$data = New-Object byte[] ($W * $H)
for ($y = 0; $y -lt $H; $y++) { for ($x = 0; $x -lt $W; $x++) {
  $p = $small.GetPixel($x, $y)
  $lum = ($p.R + $p.G + $p.B) / 3.0
  # Encre : rapport Â« bleutÃ© / foncÃ© Â», le mÃªme pour une encre pure ou mÃªlÃ©e de blanc
  # (bleu â‰ˆ 0,78 ; marine â‰ˆ 0,21). Seuil Ã  0,5.
  $fonce = 255 - $lum
  $ratio = if ($fonce -gt 4) { ($p.B - ($p.R + $p.G) / 2.0) / $fonce } else { 0 }
  $estBleu = $ratio -gt 0.5
  $ink = if ($estBleu) { $bleu } else { $navy }
  $inkLum = ($ink[0] + $ink[1] + $ink[2]) / 3.0
  $a = [Math]::Max(0, [Math]::Min(1, $fonce / (255 - $inkLum)))
  $v = [int][Math]::Round($a * 127)
  if ($v -lt 6) { $v = 0 }
  $data[$y * $W + $x] = [byte](($(if ($estBleu) {128} else {0})) -bor $v)
} }

# 3 bis) Nom en bleu : les lignes situÃ©es sous la derniÃ¨re bande vide (entre logo et nom)
if ($NomBleu) {
  $vide = { param($yy) for ($xx = 0; $xx -lt $W; $xx++) { if ($data[$yy * $W + $xx] -band 127) { return $false } }; return $true }
  $y = $H - 1
  while ($y -ge 0 -and (& $vide $y)) { $y-- }          # bas du nom
  while ($y -ge 0 -and -not (& $vide $y)) { $y-- }     # haut du nom
  $debutNom = $y + 1
  for ($yy = $debutNom; $yy -lt $H; $yy++) { for ($xx = 0; $xx -lt $W; $xx++) { $data[$yy * $W + $xx] = $data[$yy * $W + $xx] -bor 128 } }
  "nom en bleu a partir de la ligne $debutNom / $H"
}

# 4) En-tÃªte C
$sb = [Text.StringBuilder]::new()
[void]$sb.AppendLine("// Logo Â« JN Â» + nom, gÃ©nÃ©rÃ© depuis l'image fournie (ne pas modifier Ã  la main).")
[void]$sb.AppendLine("// 1 octet par pixel : bit 7 = encre (0 marine, 1 bleu), bits 0-6 = opacitÃ© 0..127.")
[void]$sb.AppendLine("#pragma once")
[void]$sb.AppendLine("const int LOGO_W = $W, LOGO_H = $H;")
[void]$sb.AppendLine("const uint8_t LOGO_JN[] PROGMEM = {")
for ($i = 0; $i -lt $data.Length; $i += 24) {
  $n = [Math]::Min(24, $data.Length - $i)
  [void]$sb.AppendLine("  " + ((0..($n-1) | % { '0x{0:X2}' -f $data[$i + $_] }) -join ',') + ',')
}
[void]$sb.AppendLine("};")
[IO.File]::WriteAllText($OutH, $sb.ToString(), (New-Object Text.UTF8Encoding $false))

# 5) AperÃ§u de la page (mÃªme mÃ©lange que la carte), agrandi x3
$fond = @(0x15,0x12,0x2e); $grille = @(0x23,0x24,0x4a)
$hx = { param($h) @([Convert]::ToInt32($h.Substring(0,2),16), [Convert]::ToInt32($h.Substring(2,2),16), [Convert]::ToInt32($h.Substring(4,2),16)) }; $encres = @((& $hx $C0), (& $hx $C1))
$LX = [int]((320 - $W) / 2); $LY = [int]((240 - $H) / 2)
$page = [Drawing.Bitmap]::new(320, 240)
for ($y = 0; $y -lt 240; $y++) { for ($x = 0; $x -lt 320; $x++) {
  $b = if (($x % 16 -eq 0) -or ($y % 16 -eq 0)) { $grille } else { $fond }
  $c = $b
  $px_ = $x - $LX; $py_ = $y - $LY
  if ($px_ -ge 0 -and $py_ -ge 0 -and $px_ -lt $W -and $py_ -lt $H) {
    $d = $data[$py_ * $W + $px_]; $a = ($d -band 127) / 127.0
    if ($a -gt 0) { $e = $encres[($d -shr 7)]; $c = @(0..2 | % { $b[$_] + ($e[$_] - $b[$_]) * $a }) }
  }
  $page.SetPixel($x, $y, [Drawing.Color]::FromArgb([int]$c[0], [int]$c[1], [int]$c[2]))
} }
$big = [Drawing.Bitmap]::new(960, 720)
$g = [Drawing.Graphics]::FromImage($big); $g.InterpolationMode = 'NearestNeighbor'; $g.PixelOffsetMode = 'Half'
$g.DrawImage($page, 0, 0, 960, 720); $g.Dispose()
$big.Save($OutPng, [Drawing.Imaging.ImageFormat]::Png)
"logo ${W}x${H} ($($data.Length) octets), place en ($LX, $LY)"



