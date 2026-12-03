# Run from the project root:  .\fix-strings.ps1
# 1) repairs the broken symbols in strings.xml (my earlier one-line command re-saved the file in the wrong encoding)
# 2) shortens "Protect the phone" description and the reset button text
# 3) limits the protect description to 2 lines in pane_settings.xml
# All reading/writing is UTF-8 without BOM, so no characters are damaged.
$root = if ($PSScriptRoot) { $PSScriptRoot } else { (Get-Location).Path }
$utf8 = New-Object System.Text.UTF8Encoding($false)
$ansi = [Text.Encoding]::GetEncoding(1252)

$f = Join-Path $root 'app\src\main\res\values\strings.xml'
$t = [IO.File]::ReadAllText($f, $utf8)
# undo the damage: for each affected character, replace what it turned into with the real character
$fixed = 0
foreach ($cp in 0x2026, 0xB7, 0xB0, 0xD7, 0x2019, 0x201C, 0x201D, 0x221E, 0x2013, 0x2014, 0x2018, 0x2022, 0x2192, 0x2212, 0x20AC) {
    $ch = [string][char]$cp
    $bad = $ansi.GetString($utf8.GetBytes($ch))
    if ($t.Contains($bad)) { $t = $t.Replace($bad, $ch); $fixed++ }
}
Write-Host "symbol types repaired: $fixed"
$t = [regex]::Replace($t, '(<string name="protect_support">)[^<]*(</string>)', '${1}Lowers quality if the phone gets hot.${2}')
$t = [regex]::Replace($t, '(<string name="reset_defaults">)[^<]*(</string>)', '${1}Reset to recommended${2}')
[IO.File]::WriteAllText($f, $t, $utf8)

$p = Join-Path $root 'app\src\main\res\layout\pane_settings.xml'
$x = [IO.File]::ReadAllText($p, $utf8)
$m = [regex]::Match($x, '<TextView[^>]*android:id="@\+id/guard_support"[^>]*>')
if ($m.Success -and $m.Value -notmatch 'maxLines') {
    $x = $x.Replace($m.Value, $m.Value.Replace('android:id="@+id/guard_support"', 'android:id="@+id/guard_support" android:maxLines="2" android:ellipsize="end"'))
    [IO.File]::WriteAllText($p, $x, $utf8)
    Write-Host "guard_support limited to 2 lines"
} else { Write-Host "guard_support: no change needed" }

Select-String -Path $f -Pattern 'protect_support|reset_defaults|update_checking|mode_item' | ForEach-Object { $_.Line.Trim() }
