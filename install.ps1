<#
 Timbra PC installer (Windows). Safe to re-run: running it again updates everything.

 One line, in PowerShell (no admin needed to start):
     irm https://raw.githubusercontent.com/HarmanjeetS1ngh/usbcam/main/install.ps1 | iex

 With options, or from a downloaded copy:
     powershell -ExecutionPolicy Bypass -File .\install.ps1 -SkipPhone
     & ([scriptblock]::Create((irm https://raw.githubusercontent.com/HarmanjeetS1ngh/usbcam/main/install.ps1))) -SkipPhone

 What it does:
   1. downloads the newest Timbra desktop build from the GitHub Releases of this repo and unpacks it to
      %LOCALAPPDATA%\Programs\Timbra  (no admin needed, so the in-app updater keeps working)
   2. installs Android adb (Google platform-tools) if you do not have it, and adds it to your PATH
   3. Windows 11: registers the "Timbra Camera" virtual camera (ONE admin "Yes" click; skipped if already current)
      and checks for the free VB-Cable (needed for automatic lip sync; the script tells you how to get it)
   4. installs the Timbra Android app on your phone over USB (skipped with -SkipPhone, or if no phone is found)
   5. creates Start menu + desktop shortcuts and an "Apps > Installed apps" entry, then starts Timbra
#>
param(
    [string]$Repo       = 'HarmanjeetS1ngh/usbcam',
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\Timbra'),
    [switch]$SkipPhone,        # do not install the Android app
    [switch]$SkipCamera,       # do not register the virtual camera (no admin prompt)
    [switch]$NoLaunch,         # do not start Timbra at the end
    [string]$Zip = '',         # use a local desktop zip instead of downloading it
    [string]$Apk = ''          # use a local apk instead of downloading it
)

$ErrorActionPreference = 'Stop'
$ProgressPreference    = 'SilentlyContinue'     # Windows PowerShell 5.1 downloads are very slow with the progress bar
try { [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12 } catch { }

$ClsidKey = 'HKLM:\SOFTWARE\Classes\CLSID\{6B1F5D3A-2C47-4E58-9A0B-3D7E41C8A5F2}\InprocServer32'
$PhonePkg = 'com.harman.usbcam'
$Work     = Join-Path $env:TEMP 'Timbra-install'
$script:adb = $null
$script:adbExit = 0

function Step($m) { Write-Host ""; Write-Host "==> $m" -ForegroundColor Cyan }
function Ok($m)   { Write-Host "    $m" -ForegroundColor Green }
function Info($m) { Write-Host "    $m" }
function Warn($m) { Write-Host "    $m" -ForegroundColor Yellow }

# runs adb and returns its output as one string (adb writes normal messages to stderr, which would abort the script otherwise)
function Invoke-Adb([string[]]$a) {
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $o = & $script:adb @a 2>&1 | ForEach-Object { "$_" }
        $script:adbExit = $LASTEXITCODE
        return (($o) -join "`n")
    } finally { $ErrorActionPreference = $old }
}

function Get-Releases {
    $h = @{ 'User-Agent' = 'Timbra-installer'; 'Accept' = 'application/vnd.github+json' }
    try {
        return Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/releases?per_page=30" -Headers $h
    } catch {
        $msg = $_.Exception.Message
        if ($msg -match '403|429') { throw "GitHub is limiting requests from this network right now. Wait a few minutes and run the installer again." }
        throw "Could not reach GitHub ($msg). Check your internet connection."
    }
}

# newest release tagged <prefix>-<number> that has an asset ending in <ext>
function Pick-Release($rels, [string]$prefix, [string]$ext) {
    $best = $null
    $bestN = -1
    foreach ($r in $rels) {
        if ($r.draft -or $r.prerelease) { continue }
        if ($r.tag_name -match "^$prefix-(\d+)$") { $n = [int]$Matches[1] } else { continue }
        $asset = @($r.assets | Where-Object { $_.name -like "*$ext" }) | Select-Object -First 1
        if (-not $asset) { continue }
        if ($n -gt $bestN) {
            $bestN = $n
            $best = [pscustomobject]@{ N = $n; Tag = $r.tag_name; Asset = $asset }
        }
    }
    return $best
}

function Download($url, $dest, $digest) {
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $dest -Headers @{ 'User-Agent' = 'Timbra-installer' }
    if (-not (Test-Path $dest) -or (Get-Item $dest).Length -lt 1024) { throw "Download failed: $url" }
    if ($digest -and $digest -match '^sha256:(.+)$') {
        $want = $Matches[1].ToLower()
        $got = (Get-FileHash $dest -Algorithm SHA256).Hash.ToLower()
        if ($got -ne $want) { Remove-Item $dest -Force; throw "Checksum mismatch for $(Split-Path $dest -Leaf) - the download is corrupt. Run the installer again." }
    }
}

function Add-ToUserPath([string]$dir) {
    $up = [Environment]::GetEnvironmentVariable('Path', 'User')
    if (-not $up) { $up = '' }
    $has = @($up -split ';' | Where-Object { $_ -and ($_.TrimEnd('\') -ieq $dir.TrimEnd('\')) }).Count -gt 0
    if (-not $has) { [Environment]::SetEnvironmentVariable('Path', (($up.TrimEnd(';') + ';' + $dir).TrimStart(';')), 'User') }
    if (-not (($env:Path -split ';') -contains $dir)) { $env:Path = $env:Path + ';' + $dir }
}

function New-Shortcut($path, $target, $workdir) {
    $sh = New-Object -ComObject WScript.Shell
    $l = $sh.CreateShortcut($path)
    $l.TargetPath = $target
    $l.WorkingDirectory = $workdir
    $l.IconLocation = "$target,0"
    $l.Save()
}

function Wait-Phone([int]$seconds) {
    Invoke-Adb @('start-server') | Out-Null
    $end = (Get-Date).AddSeconds($seconds)
    $warnedAuth = $false
    $warnedMany = $false
    while ((Get-Date) -lt $end) {
        $lines = @((Invoke-Adb @('devices')) -split "`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '\t' })
        $ready = @($lines | Where-Object { $_ -match '\tdevice$' })
        $auth  = @($lines | Where-Object { $_ -match '\tunauthorized$' })
        if ($ready.Count -eq 1) { return $true }
        if ($ready.Count -gt 1) {
            if (-not $warnedMany) { Warn 'More than one phone is connected. Unplug the extra ones (one at a time works best).'; $warnedMany = $true }
        } elseif ($auth.Count -gt 0) {
            if (-not $warnedAuth) { Warn "Look at the phone: tap 'Allow' on the USB debugging prompt (tick 'Always allow from this computer')."; $warnedAuth = $true }
        }
        Start-Sleep 3
    }
    return $false
}

# ------------------------------------------------------------------------------------------------------------------
Write-Host ""
Write-Host "Timbra installer" -ForegroundColor White
if ($PSVersionTable.PSVersion.Major -lt 5) { throw 'Windows PowerShell 5.1 or newer is required.' }
if (-not [Environment]::Is64BitOperatingSystem) { throw 'Timbra needs 64-bit Windows.' }
New-Item -ItemType Directory -Force $Work | Out-Null

# ---- 1. desktop app ----
Step 'Getting the newest Timbra desktop build'
$rels = $null
$desktop = $null
$zipPath = $Zip
if ($Zip) {
    if (-not (Test-Path $Zip)) { throw "Zip not found: $Zip" }
    Info "using $Zip"
} else {
    $rels = Get-Releases
    $desktop = Pick-Release $rels 'desktop' '.zip'
    if (-not $desktop) { throw "No desktop release found at https://github.com/$Repo/releases . Push the code and let the GitHub build finish first." }
    $zipPath = Join-Path $Work 'Timbra-desktop.zip'
    Info "downloading $($desktop.Tag) ($([math]::Round($desktop.Asset.size / 1MB, 1)) MB) ..."
    Download $desktop.Asset.browser_download_url $zipPath $desktop.Asset.digest
}

$stage = Join-Path $Work 'stage'
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
Expand-Archive -Path $zipPath -DestinationPath $stage -Force
$exe = Get-ChildItem $stage -Recurse -Filter 'Timbra.exe' | Select-Object -First 1
if (-not $exe) { throw 'Timbra.exe is not inside the downloaded package.' }
$srcDir = $exe.DirectoryName

Step "Installing to $InstallDir"
foreach ($n in 'Timbra', 'usbcam_vcam') { Get-Process $n -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue }
Start-Sleep -Milliseconds 700
New-Item -ItemType Directory -Force $InstallDir | Out-Null
try {
    Copy-Item (Join-Path $srcDir '*') $InstallDir -Recurse -Force -ErrorAction Stop
} catch {
    throw "Could not copy files into $InstallDir ($($_.Exception.Message)). Close Timbra, OBS and any app using the camera, then run the installer again."
}
$installedExe = Join-Path $InstallDir 'Timbra.exe'
if (-not (Test-Path $installedExe)) { throw 'Install failed: Timbra.exe is missing after copying.' }
Ok 'Timbra is installed.'

# ---- 2. adb ----
Step 'Checking adb (Android Debug Bridge)'
$found = Get-Command adb -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($found) {
    $script:adb = $found.Source
    Ok "adb found: $($script:adb)"
} else {
    $ptDir = Join-Path $InstallDir 'platform-tools'
    $ptExe = Join-Path $ptDir 'adb.exe'
    if (-not (Test-Path $ptExe)) {
        Info 'adb not found - downloading Google platform-tools ...'
        $ptZip = Join-Path $Work 'platform-tools.zip'
        Download 'https://dl.google.com/android/repository/platform-tools-latest-windows.zip' $ptZip $null
        Expand-Archive -Path $ptZip -DestinationPath $InstallDir -Force
    }
    if (-not (Test-Path $ptExe)) { throw 'adb download failed (platform-tools\adb.exe missing).' }
    Add-ToUserPath $ptDir
    $script:adb = $ptExe
    Ok "adb installed: $ptExe"
}

# ---- 3. virtual camera (Windows 11) ----
$cameraState = 'skipped'
if (-not $SkipCamera) {
    Step 'Registering the "Timbra Camera" virtual camera'
    $dll = Join-Path $InstallDir 'usbcam_vcam_src.dll'
    $build = [Environment]::OSVersion.Version.Build
    if ($build -lt 22000) {
        Warn "The virtual camera needs Windows 11 (you have build $build). The Timbra window and preview still work."
        $cameraState = 'needs Windows 11'
    } elseif (-not (Test-Path $dll)) {
        Warn 'usbcam_vcam_src.dll is not in the package - virtual camera not installed.'
        $cameraState = 'missing in package'
    } else {
        $target = Join-Path $env:ProgramFiles 'UsbCam\vcam\usbcam_vcam_src.dll'
        $current = $false
        if ((Test-Path $target) -and (Test-Path $ClsidKey)) {
            $current = ((Get-FileHash $target -Algorithm SHA256).Hash -eq (Get-FileHash $dll -Algorithm SHA256).Hash)
        }
        if ($current) {
            Ok 'Virtual camera is already installed and up to date (no admin needed).'
            $cameraState = 'installed'
        } else {
            Info 'Windows will ask for permission once (click Yes) ...'
            $res = Join-Path $Work 'vcam-result.txt'
            Remove-Item $res -Force -ErrorAction SilentlyContinue
            $elev = Join-Path $Work 'vcam-elevated.ps1'
            @'
param([string]$Dll, [string]$Result, [string]$Key)
$ErrorActionPreference = 'Stop'
try {
    $dest = Join-Path $env:ProgramFiles 'UsbCam\vcam'
    New-Item -ItemType Directory -Force $dest | Out-Null
    # an older copy may be loaded by Windows' camera service: stop it so the file can be replaced (it restarts by itself)
    Stop-Service -Name FrameServer -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 600
    Copy-Item $Dll $dest -Force
    $t = Join-Path $dest 'usbcam_vcam_src.dll'
    $p = Start-Process -FilePath "$env:SystemRoot\System32\regsvr32.exe" -ArgumentList "/s `"$t`"" -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "regsvr32 failed with code $($p.ExitCode)" }
    if (-not (Test-Path $Key)) { throw 'registration did not show up in the registry' }
    Set-Content -Path $Result -Value 'OK'
} catch {
    Set-Content -Path $Result -Value ('FAIL: ' + $_.Exception.Message)
}
'@ | Set-Content -Path $elev -Encoding ASCII
            try {
                Start-Process -FilePath 'powershell.exe' -Verb RunAs -Wait -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$elev`"", '-Dll', "`"$dll`"", '-Result', "`"$res`"", '-Key', "`"$ClsidKey`"")
            } catch {
                Warn 'The permission prompt was cancelled, so the virtual camera was not installed.'
            }
            $r = if (Test-Path $res) { (Get-Content $res -Raw).Trim() } else { '' }
            if ($r -eq 'OK') {
                Ok 'Virtual camera installed.'
                $cameraState = 'installed'
            } else {
                $cameraState = 'not installed'
                if ($r) { Warn $r }
                Warn 'You can still use the Timbra window. To retry later, run this installer again.'
            }
        }
    }
}

# ---- 3b. virtual microphone cable (for lip sync) ----
$cableState = 'not installed (optional)'
Step 'Checking the virtual microphone cable (needed for automatic lip sync)'
$cable = $null
try { $cable = Get-CimInstance Win32_SoundDevice -ErrorAction Stop | Where-Object { $_.Name -match 'CABLE|VB-Audio' } | Select-Object -First 1 } catch { }
if ($cable) {
    Ok "VB-Cable found: $($cable.Name)"
    $cableState = 'found'
} else {
    Warn 'VB-Cable is not installed. Without it your normal microphone is heard BEFORE the delayed picture (voice ahead of the lips).'
    Info 'It is free for personal use. To get lip sync:'
    Info '  1. open https://vb-audio.com/Cable/  and download the driver pack'
    Info '  2. unzip it, right-click VBCABLE_Setup_x64.exe > Run as administrator > Install Driver'
    Info '  3. restart the PC'
    Info '  4. in Zoom / Meet / Teams / Discord / OBS choose the microphone "CABLE Output"'
}

# ---- 4. phone app ----
$phoneState = 'skipped'
if (-not $SkipPhone) {
    Step 'Installing the Timbra app on your phone'
    $apkPath = $Apk
    if ($apkPath) {
        if (-not (Test-Path $apkPath)) { throw "APK not found: $apkPath" }
    } else {
        if (-not $rels) { $rels = Get-Releases }
        $phone = Pick-Release $rels 'build' '.apk'
        if (-not $phone) {
            Warn "No phone build found at https://github.com/$Repo/releases - skipping the phone."
            $phoneState = 'no apk release'
        } else {
            $apkPath = Join-Path $Work 'timbra.apk'
            Info "downloading $($phone.Tag) ..."
            Download $phone.Asset.browser_download_url $apkPath $phone.Asset.digest
        }
    }
    if ($apkPath) {
        Info 'On the phone: Settings > About phone > tap "Build number" 7 times, then'
        Info 'Settings > Developer options > turn on "USB debugging". Plug the phone in with a USB cable.'
        Info 'Waiting up to 2 minutes for the phone (the installer carries on without it if none shows up) ...'
        if (Wait-Phone 120) {
            $o = Invoke-Adb @('install', '-r', $apkPath)
            if ($o -notmatch 'Success' -and $o -match 'INSTALL_FAILED_UPDATE_INCOMPATIBLE|signatures do not match') {
                Info 'An older copy with a different signature is installed - replacing it (the app stores no data).'
                Invoke-Adb @('uninstall', $PhonePkg) | Out-Null
                $o = Invoke-Adb @('install', $apkPath)
            }
            if ($o -match 'Success') {
                Invoke-Adb @('shell', 'pm', 'grant', $PhonePkg, 'android.permission.CAMERA') | Out-Null
                Invoke-Adb @('shell', 'pm', 'grant', $PhonePkg, 'android.permission.POST_NOTIFICATIONS') | Out-Null
                Invoke-Adb @('shell', 'am', 'start', '-n', "$PhonePkg/.MainActivity") | Out-Null
                Ok 'Phone app installed and opened.'
                $phoneState = 'installed'
            } else {
                Warn "The phone install did not work: $o"
                Warn "On Xiaomi / Realme / Oppo phones also switch on 'Install via USB' in Developer options, then run the installer again."
                $phoneState = 'failed'
            }
        } else {
            Warn 'No phone found. Run this installer again later with the phone plugged in, or install the APK from the Releases page by hand.'
            $phoneState = 'no phone found'
        }
    }
}

# ---- 5. shortcuts + Installed apps entry ----
Step 'Creating shortcuts'
try {
    $startDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
    New-Shortcut (Join-Path $startDir 'Timbra.lnk') $installedExe $InstallDir
    New-Shortcut (Join-Path ([Environment]::GetFolderPath('Desktop')) 'Timbra.lnk') $installedExe $InstallDir
    Ok 'Start menu and desktop shortcuts created.'
} catch { Warn "Shortcuts could not be created: $($_.Exception.Message)" }

try {
    $unPs1 = Join-Path $InstallDir 'uninstall.ps1'
    try { Invoke-WebRequest -UseBasicParsing -Uri "https://raw.githubusercontent.com/$Repo/main/uninstall.ps1" -OutFile $unPs1 -Headers @{ 'User-Agent' = 'Timbra-installer' } } catch { }
    if (Test-Path $unPs1) {
        $k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Timbra'
        New-Item -Path $k -Force | Out-Null
        Set-ItemProperty $k DisplayName 'Timbra'
        if ($desktop) { Set-ItemProperty $k DisplayVersion ("build " + $desktop.N) }
        Set-ItemProperty $k Publisher 'Harmanjeet Singh'
        Set-ItemProperty $k InstallLocation $InstallDir
        Set-ItemProperty $k DisplayIcon $installedExe
        Set-ItemProperty $k UninstallString ('powershell.exe -NoProfile -ExecutionPolicy Bypass -File "' + $unPs1 + '"')
        Set-ItemProperty $k NoModify 1 -Type DWord
        Set-ItemProperty $k NoRepair 1 -Type DWord
    }
} catch { }

Remove-Item $Work -Recurse -Force -ErrorAction SilentlyContinue

# ---- done ----
Write-Host ""
Write-Host "Done." -ForegroundColor Green
Write-Host "  Desktop app    : $installedExe"
Write-Host "  Virtual camera : $cameraState"
Write-Host "  Mic cable      : $cableState"
Write-Host "  Phone app      : $phoneState"
Write-Host ""
Write-Host "Next: plug the phone in, open Timbra, then pick 'Timbra Camera' in Zoom / Meet / Teams / Discord / OBS."
if (-not $NoLaunch) {
    try { Start-Process -FilePath $installedExe -WorkingDirectory $InstallDir } catch { Warn "Could not start Timbra: $($_.Exception.Message)" }
}
