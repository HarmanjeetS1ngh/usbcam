<#
 Removes Timbra from this PC. Run from Settings > Apps > Installed apps > Timbra > Uninstall,
 or:  powershell -ExecutionPolicy Bypass -File "%LOCALAPPDATA%\Programs\Timbra\uninstall.ps1"
 Options: -KeepSettings (keep %APPDATA%\UsbCam), -RemovePhoneApp (also uninstall the Android app over USB)
#>
param(
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\Timbra'),
    [switch]$KeepSettings,
    [switch]$RemovePhoneApp
)
$ErrorActionPreference = 'Continue'
$ClsidKey = 'HKLM:\SOFTWARE\Classes\CLSID\{6B1F5D3A-2C47-4E58-9A0B-3D7E41C8A5F2}\InprocServer32'
function Step($m) { Write-Host ""; Write-Host "==> $m" -ForegroundColor Cyan }

Step 'Closing Timbra'
foreach ($n in 'Timbra', 'usbcam_vcam') { Get-Process $n -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue }
Start-Sleep -Milliseconds 700

if ($RemovePhoneApp) {
    Step 'Removing the phone app'
    $adb = (Get-Command adb -ErrorAction SilentlyContinue).Source
    if (-not $adb) { $adb = Join-Path $InstallDir 'platform-tools\adb.exe' }
    if (Test-Path $adb) { & $adb uninstall com.harman.usbcam 2>&1 | ForEach-Object { "    $_" } }
    else { Write-Host '    adb not found - remove the app on the phone by hand.' }
}

if (Test-Path $ClsidKey) {
    Step 'Removing the virtual camera (Windows will ask once - click Yes)'
    $res = Join-Path $env:TEMP 'timbra-unreg.txt'
    Remove-Item $res -Force -ErrorAction SilentlyContinue
    $elev = Join-Path $env:TEMP 'timbra-unreg.ps1'
    @'
param([string]$Result)
try {
    Stop-Service -Name FrameServer -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 600
    $dll = Join-Path $env:ProgramFiles 'UsbCam\vcam\usbcam_vcam_src.dll'
    if (Test-Path $dll) { Start-Process -FilePath "$env:SystemRoot\System32\regsvr32.exe" -ArgumentList "/u /s `"$dll`"" -Wait | Out-Null }
    Remove-Item (Join-Path $env:ProgramFiles 'UsbCam') -Recurse -Force -ErrorAction SilentlyContinue
    Set-Content -Path $Result -Value 'OK'
} catch { Set-Content -Path $Result -Value ('FAIL: ' + $_.Exception.Message) }
'@ | Set-Content -Path $elev -Encoding ASCII
    try {
        Start-Process -FilePath 'powershell.exe' -Verb RunAs -Wait -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$elev`"", '-Result', "`"$res`"")
    } catch { Write-Host '    Permission prompt cancelled - the virtual camera registration is still there.' -ForegroundColor Yellow }
    if ((Test-Path $res) -and ((Get-Content $res -Raw).Trim() -eq 'OK')) { Write-Host '    Virtual camera removed.' -ForegroundColor Green }
    Remove-Item $elev, $res -Force -ErrorAction SilentlyContinue
}

Step 'Removing shortcuts and registry entry'
Remove-Item (Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\Timbra.lnk') -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path ([Environment]::GetFolderPath('Desktop')) 'Timbra.lnk') -Force -ErrorAction SilentlyContinue
Remove-Item 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Timbra' -Recurse -Force -ErrorAction SilentlyContinue

# take the platform-tools entry we added out of the user PATH
$pt = (Join-Path $InstallDir 'platform-tools').TrimEnd('\')
$up = [Environment]::GetEnvironmentVariable('Path', 'User')
if ($up) {
    $keep = @($up -split ';' | Where-Object { $_ -and ($_.TrimEnd('\') -ine $pt) })
    [Environment]::SetEnvironmentVariable('Path', ($keep -join ';'), 'User')
}

if (-not $KeepSettings) { Remove-Item (Join-Path $env:APPDATA 'UsbCam') -Recurse -Force -ErrorAction SilentlyContinue }

Step 'Deleting the program folder'
# this script lives inside that folder, so the delete runs just after it exits
$cmd = 'ping -n 4 127.0.0.1 >nul & rmdir /s /q "' + $InstallDir + '"'
Start-Process -FilePath 'cmd.exe' -ArgumentList '/d', '/c', $cmd -WindowStyle Hidden
Write-Host ""
Write-Host 'Timbra was removed.' -ForegroundColor Green
if (-not $RemovePhoneApp) { Write-Host 'The Android app is still on the phone: uninstall it like any app (or run this again with -RemovePhoneApp).' }
Start-Sleep -Seconds 4
