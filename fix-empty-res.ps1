# Run from the project root:  .\fix-empty-res.ps1
# Finds EMPTY resource files (the cause of "Premature end of file" build errors), rewrites the ones it knows with valid
# content in the desktop look, and lists any other empty file it cannot repair. Files that already have content are never touched.
$root = if ($PSScriptRoot) { $PSScriptRoot } else { (Get-Location).Path }
$res = Join-Path $root 'app\src\main\res'
$NS = 'xmlns:android="http://schemas.android.com/apk/res/android"'
$H = '<?xml version="1.0" encoding="utf-8"?>'
$known = @{}
$known['layout\item_dropdown.xml'] = @"
$H
<TextView $NS
    android:layout_width="match_parent" android:layout_height="wrap_content"
    android:minHeight="@dimen/touch_min" android:gravity="center_vertical"
    android:paddingStart="12dp" android:paddingEnd="12dp"
    android:paddingTop="@dimen/space_8" android:paddingBottom="@dimen/space_8"
    android:textAppearance="?attr/textAppearanceBodyLarge" android:textColor="?attr/colorOnSurface" />
"@
$known['drawable\uc_dropdown_bg.xml'] = @"
$H
<shape $NS android:shape="rectangle">
    <solid android:color="?attr/colorSurfaceContainerHigh" />
    <corners android:radius="14dp" />
    <stroke android:width="1dp" android:color="?attr/colorOutlineVariant" />
</shape>
"@
$known['drawable\uc_scroll_thumb.xml'] = @"
$H
<shape $NS android:shape="rectangle">
    <solid android:color="?attr/colorOutline" />
    <corners android:radius="3dp" />
    <size android:width="6dp" />
</shape>
"@
$known['drawable\uc_switch_track.xml'] = @"
$H
<selector $NS>
    <item android:state_checked="true">
        <shape android:shape="rectangle"><solid android:color="?attr/colorPrimary" /><corners android:radius="9dp" /><size android:width="52dp" android:height="30dp" /></shape>
    </item>
    <item>
        <shape android:shape="rectangle"><solid android:color="?attr/colorSurfaceContainerHigh" /><stroke android:width="2dp" android:color="?attr/colorOutline" /><corners android:radius="9dp" /><size android:width="52dp" android:height="30dp" /></shape>
    </item>
</selector>
"@
$known['drawable\uc_switch_thumb.xml'] = @"
$H
<selector $NS>
    <item android:state_checked="true">
        <inset android:inset="3.5dp"><shape android:shape="rectangle"><solid android:color="?attr/colorOnPrimary" /><corners android:radius="6dp" /><size android:width="21dp" android:height="21dp" /></shape></inset>
    </item>
    <item>
        <inset android:inset="5dp"><shape android:shape="rectangle"><solid android:color="?attr/colorOutline" /><corners android:radius="6dp" /><size android:width="18dp" android:height="18dp" /></shape></inset>
    </item>
</selector>
"@
$known['drawable\uc_tile.xml'] = @"
$H
<shape $NS android:shape="rectangle">
    <solid android:color="?attr/colorSurfaceContainerHigh" />
    <corners android:radius="13dp" />
</shape>
"@
$known['color\uc_dd_stroke.xml'] = @"
$H
<selector $NS>
    <item android:color="?attr/colorPrimary" android:state_focused="true" />
    <item android:color="?attr/colorPrimary" android:state_activated="true" />
    <item android:color="?attr/colorOutlineVariant" />
</selector>
"@
$known['values-night\dimens.xml'] = "$H`n<resources />`n"

$enc = New-Object System.Text.UTF8Encoding($false)
$empty = Get-ChildItem -Recurse -File -Path (Join-Path $root 'app'), (Join-Path $root 'pc'), (Join-Path $root 'pc-vcam') -ErrorAction SilentlyContinue |
    Where-Object { $_.Length -eq 0 -and $_.FullName -notmatch '\\(build|\.gradle)\\' }
$fixed = 0; $left = @()
foreach ($f in $empty) {
    $rel = if ($f.FullName.StartsWith($res)) { $f.FullName.Substring($res.Length + 1) } else { '' }
    if ($rel -and $known.ContainsKey($rel)) { [IO.File]::WriteAllText($f.FullName, $known[$rel], $enc); Write-Host "fixed: $rel" -ForegroundColor Green; $fixed++ }
    else { $left += $f.FullName }
}
Write-Host "$fixed empty file(s) rewritten."
if ($left.Count) { Write-Host "Empty files I cannot rebuild (send this list to Claude):" -ForegroundColor Yellow; $left | ForEach-Object { Write-Host "  $_" } }
elseif ($fixed -eq 0) { Write-Host "No empty files found." }
