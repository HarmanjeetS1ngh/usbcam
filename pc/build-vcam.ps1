# Pushes the project, waits for the Windows build of the virtual camera on GitHub, downloads it to <project>\vcam,
# then installs the camera component (one admin "Yes" click). Use -NoInstall to only download.
param([switch]$NoInstall)
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
git add -A
git commit -q -m "virtual camera update" 2>$null
git push
if ($LASTEXITCODE -ne 0) { throw "git push failed" }
$sha = (git rev-parse HEAD).Trim()
$id = ""
for ($i = 0; $i -lt 12 -and -not $id; $i++) {
    Start-Sleep 5
    $id = (gh run list --workflow build-vcam.yml --commit $sha --limit 1 --json databaseId -q '.[0].databaseId' 2>$null | Out-String).Trim()
}
if (-not $id) { throw "No virtual camera build found. Open the repo's Actions tab on GitHub." }
Write-Host "Building on GitHub (about 3-6 minutes)..."
gh run watch $id --exit-status
if ($LASTEXITCODE -ne 0) {
    gh run view $id --log-failed
    throw "Virtual camera build failed - send the log above to Claude"
}
# close everything that can lock the old files (the app, the feeder, the tray)
foreach ($n in 'UsbCam','Timbra','usbcam_vcam','usbcam_view') { Get-Process $n -ErrorAction SilentlyContinue | Stop-Process -Force }
Get-CimInstance Win32_Process -Filter "Name='powershell.exe' OR Name='pwsh.exe'" -ErrorAction SilentlyContinue | Where-Object { $_.CommandLine -like '*tray.ps1*' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep 1
# download into a fresh temp folder (gh refuses to overwrite existing files), then copy over the old folder
$tmp = "$root\vcam_new"
Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
gh run download $id -n usbcam-vcam -D $tmp
if ($LASTEXITCODE -ne 0 -or -not (Test-Path "$tmp\usbcam_vcam_src.dll")) { throw "Download failed (see above)" }
New-Item -ItemType Directory -Force "$root\vcam" | Out-Null
$locked = @()
Get-ChildItem $tmp -File -Recurse | ForEach-Object {
    $dest = Join-Path "$root\vcam" $_.FullName.Substring($tmp.Length + 1)
    New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
    try { Copy-Item $_.FullName $dest -Force -ErrorAction Stop } catch { $locked += $_.Name }
}
Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
if ($locked.Count) { Write-Host ("Could not replace (in use): " + ($locked -join ', ') + " - close the Windows Camera app / Teams / Chrome / OBS, or restart the PC, then run this script again.") -ForegroundColor Red; throw "files locked" }
Write-Host "Downloaded to $root\vcam" -ForegroundColor Green
# desktop shortcut to the UsbCam app
try {
    $exe = Join-Path $root 'vcam\Timbra.exe'
    if (Test-Path $exe) {
        $sh = New-Object -ComObject WScript.Shell
        $lnk = $sh.CreateShortcut((Join-Path ([Environment]::GetFolderPath('Desktop')) 'Timbra.lnk'))
        $lnk.TargetPath = $exe; $lnk.WorkingDirectory = Split-Path $exe; $lnk.Save()
        Write-Host "Desktop shortcut created: Timbra" -ForegroundColor Green
    }
} catch { }
if (-not $NoInstall) { & "$PSScriptRoot\vcam-install.ps1" -Source "$root\vcam" }
