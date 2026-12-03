# Run from the project root:  .\move-bitrate.ps1
# Moves the Bitrate dropdown and the "Reset to recommended" button from Advanced into the Picture settings section
# (right after Frame rate). Only these two blocks move; nothing else in the layout is touched.
$root = if ($PSScriptRoot) { $PSScriptRoot } else { (Get-Location).Path }
$p = Join-Path $root 'app\src\main\res\layout\pane_settings.xml'
$utf8 = New-Object System.Text.UTF8Encoding($false)
$x = [IO.File]::ReadAllText($p, $utf8)
$o = [Text.RegularExpressions.RegexOptions]::Singleline
$til = '[ \t]*<com\.google\.android\.material\.textfield\.TextInputLayout\s+android:id="@\+id/{0}".*?</com\.google\.android\.material\.textfield\.TextInputLayout>[ \t]*\r?\n'
$br  = [regex]::Matches($x, ($til -f 'til_br'), $o)
$fps = [regex]::Matches($x, ($til -f 'til_fps'), $o)
$rst = [regex]::Matches($x, '[ \t]*<com\.google\.android\.material\.button\.MaterialButton\s+android:id="@\+id/btn_reset".*?/>[ \t]*\r?\n', $o)
if ($br.Count -ne 1 -or $fps.Count -ne 1 -or $rst.Count -ne 1) { throw "Could not find the bitrate / frame rate / reset blocks exactly once - nothing changed." }
if ($br[0].Index -lt $fps[0].Index) { Write-Host "Already moved - nothing to do."; return }
$moved = $br[0].Value + $rst[0].Value
$x = $x.Replace($br[0].Value, '').Replace($rst[0].Value, '')
$fps = [regex]::Matches($x, ($til -f 'til_fps'), $o)   # positions changed after removing the two blocks
$at = $fps[0].Index + $fps[0].Length
$x = $x.Substring(0, $at) + $moved + $x.Substring($at)
[IO.File]::WriteAllText($p, $x, $utf8)
Write-Host "Moved: bitrate + reset now sit under Frame rate in Picture settings." -ForegroundColor Green
