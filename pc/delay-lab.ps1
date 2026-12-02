# Delay lab: starts the phone stream with different camera/encoder settings, one after another, and prints how the
# camera-to-encoder delay (camToEnc) behaves in each. Close the desktop app first (this script does it). ~8 minutes.
# Usage:  .\pc\delay-lab.ps1      (phone plugged in and unlocked, pointed at something well lit)
Get-Process Timbra,UsbCam,usbcam_vcam,usbcam_view -ErrorAction SilentlyContinue | Stop-Process -Force
$k4 = '--ei w 3840 --ei h 2160 --ei fps 30 --ei br 60000000'
$k1 = '--ei w 1920 --ei h 1080 --ei fps 30 --ei br 20000000'
$v = @(
  @('4K base (current build)',                    $k4),
  @('4K isp=0 (high-quality noise reduction)',    "$k4 --es x isp=0"),
  @('4K nr=0 (noise reduction off)',              "$k4 --es x nr=0"),
  @('4K zsl=0',                                   "$k4 --es x zsl=0"),
  @('4K preview template',                        "$k4 --ei tpl 1"),
  @('4K VBR bitrate mode',                        "$k4 --es x brmode=vbr"),
  @('4K operating rate 120',                      "$k4 --es x op=120"),
  @('4K HEVC encoder',                            "$k4 --es x enc=hevc"),
  @('4K GL path',                                 "$k4 --ez gl true"),
  @('1080p base',                                 $k1),
  @('1080p preview template',                     "$k1 --ei tpl 1"),
  @('1080p zsl=0',                                "$k1 --es x zsl=0"),
  @('1080p nr=0',                                 "$k1 --es x nr=0")
)
function Sample {
  $l = (adb logcat -d -s UsbCam | Select-String 'camToEnc' | Select-Object -Last 1)
  $lat = -1; $fps = -1
  if ($l) { $s = $l.ToString(); if ($s -match 'camToEnc=([\d.]+)ms') { $lat = [double]$Matches[1] }; if ($s -match 'enc fps=([\d.]+)') { $fps = [double]$Matches[1] } }
  return @($lat, $fps)
}
$rows = @()
foreach ($e in $v) {
  Write-Host ("testing: " + $e[0]) -ForegroundColor Cyan
  adb shell am force-stop com.harman.usbcam | Out-Null
  Start-Sleep 1
  adb logcat -c
  adb shell "am start -n com.harman.usbcam/.MainActivity $($e[1])" | Out-Null
  Start-Sleep 10;  $early = Sample
  Start-Sleep 25;  $late  = Sample
  $err = @(adb logcat -d -s UsbCam | Select-String 'applyX|Start failed|configure|Exception' ).Count
  $trend = if ($late[0] -lt 0) { 'NO STREAM' } elseif ($late[0] - $early[0] -gt 80) { 'CLIMBING' } else { 'flat' }
  $rows += ('{0,-42} early {1,5:N0} ms   after 35 s {2,5:N0} ms   enc {3,4:N1} fps   {4}{5}' -f $e[0], $early[0], $late[0], $late[1], $trend, $(if ($err) { "   ($err error lines)" } else { '' }))
}
adb shell am force-stop com.harman.usbcam | Out-Null
$rows | Tee-Object "$env:TEMP\usbcam-delaylab.txt" | Set-Clipboard
Write-Host ""; $rows; Write-Host "`nCopied to clipboard. Start the desktop app again when done." -ForegroundColor Green
