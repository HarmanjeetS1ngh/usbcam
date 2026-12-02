<#
 UsbCam one-click setup (Windows). Safe to re-run.
 Run in PowerShell:
     powershell -ExecutionPolicy Bypass -File .\setup.ps1
 Optional: -Zip "C:\path\usbcam-m1.zip"   -Root "D:\Projects"
 What it does: installs git, GitHub CLI, adb, ffmpeg -> unpacks project -> GitHub login
 -> creates private repo + pushes -> waits for the cloud build -> downloads APK
 -> installs it on your phone -> grants camera permission -> launches it.
#>
param(
    [string]$Zip  = "$env:USERPROFILE\Downloads\usbcam-m1.zip",
    [string]$Root = "$env:USERPROFILE\Projects"
)

function Step($m)  { Write-Host "`n==> $m" -ForegroundColor Cyan }
function Check($m) { if ($LASTEXITCODE -ne 0) { throw "Failed: $m" } }
function Refresh-Path {
    $env:Path = [Environment]::GetEnvironmentVariable('Path','Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path','User')
}
function Need($cmd, $id) {
    if (Get-Command $cmd -ErrorAction SilentlyContinue) { Write-Host "ok: $cmd"; return }
    Write-Host "installing $id ..."
    winget install -e --id $id --silent --accept-source-agreements --accept-package-agreements
    Refresh-Path
    if (-not (Get-Command $cmd -ErrorAction SilentlyContinue)) {
        throw "'$cmd' not found after installing $id. Open a NEW PowerShell window and run this script again."
    }
}

Step "Checking winget"
if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    throw "winget is missing. Install 'App Installer' from the Microsoft Store, then re-run."
}

Step "Installing tools (skips what you already have)"
Need git    Git.Git
Need gh     GitHub.cli
Need adb    Google.PlatformTools
Need ffplay Gyan.FFmpeg

Step "Unpacking project"
$proj = Join-Path $Root 'usbcam'
if (-not (Test-Path (Join-Path $proj 'HANDOFF.md'))) {
    if (-not (Test-Path $Zip)) { throw "Zip not found: $Zip  (use -Zip <path>)" }
    New-Item -ItemType Directory -Force $Root | Out-Null
    Expand-Archive -Path $Zip -DestinationPath $Root -Force
}
Set-Location $proj
Write-Host "project: $proj"

Step "GitHub login (a browser tab will open once)"
$global:LASTEXITCODE = 0
$st = (gh auth status 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0) {
    gh auth login --web --git-protocol https --scopes workflow
    Check "gh auth login"
} elseif ($st -notmatch 'workflow') {
    gh auth refresh -h github.com -s workflow
    Check "gh auth refresh"
}
gh auth setup-git
$login = (gh api user -q .login).Trim()
Check "gh api user"
if (-not (git config --global user.name))  { git config --global user.name $login }
if (-not (git config --global user.email)) { git config --global user.email "$login@users.noreply.github.com" }

Step "Creating private repo '$login/usbcam' and pushing"
if (-not (Test-Path .git)) { git init -q -b main }
git add -A
git commit -q -m "UsbCam M1" 2>$null
gh repo view "$login/usbcam" *> $null
if ($LASTEXITCODE -ne 0) {
    gh repo create usbcam --private --source . --remote origin --push
    Check "repo create/push"
} else {
    if (-not (git remote)) { git remote add origin "https://github.com/$login/usbcam.git" }
    git push -u origin main
    Check "git push"
}

Step "Building the APK on GitHub Actions (about 3-6 minutes)"
$id = ""
$sha = (git rev-parse HEAD).Trim()
for ($i = 0; $i -lt 10 -and -not $id; $i++) {
    Start-Sleep 5
    $id = (gh run list --workflow build.yml --commit $sha --limit 1 --json databaseId -q '.[0].databaseId' 2>$null | Out-String).Trim()
}
if (-not $id) { throw "No build run found. Open https://github.com/$login/usbcam/actions" }
gh run watch $id --exit-status
if ($LASTEXITCODE -ne 0) {
    Write-Host "Build failed. Copy the log below and send it to Claude:" -ForegroundColor Yellow
    gh run view $id --log-failed
    throw "Build failed"
}
Remove-Item apk -Recurse -Force -ErrorAction SilentlyContinue
gh run download $id -n usbcam-debug-apk -D apk
Check "download APK"
$apk = Get-ChildItem apk -Recurse -Filter *.apk | Select-Object -First 1
if (-not $apk) { throw "APK not found in download" }

Step "Phone"
Write-Host "1) Settings > About phone > tap 'Build number' 7 times (enables Developer options)"
Write-Host "2) Settings > Developer options > turn on USB debugging"
Write-Host "3) Plug in the USB cable and tap 'Allow' on the phone"
Write-Host "(connect only ONE phone at a time)"
adb start-server | Out-Null
while ($true) {
    $devs = @(adb devices | Select-String "`tdevice$")
    if ($devs.Count -eq 1) { break }
    if ($devs.Count -gt 1) { Write-Host "More than one device connected - unplug the extras." -ForegroundColor Yellow }
    else { Write-Host "waiting for an authorised phone... (Ctrl+C to stop)" }
    Start-Sleep 3
}
adb install -r $apk.FullName
if ($LASTEXITCODE -ne 0) {
    Write-Host "Signature differs from the installed copy - reinstalling (the app stores no data)." -ForegroundColor Yellow
    adb uninstall com.harman.usbcam | Out-Null
    adb install $apk.FullName
    Check "adb install (on Samsung/Realme also enable 'Install via USB' in Developer options if asked)"
}
adb shell pm grant com.harman.usbcam android.permission.CAMERA 2>$null
adb shell am start -n com.harman.usbcam/.MainActivity | Out-Null

Write-Host "`nDone. The app is open on your phone and shows its encoder list." -ForegroundColor Green
Write-Host "Test the stream:  cd `"$proj\pc`"  then  .\run.bat 1920 1080 30 12000000"
