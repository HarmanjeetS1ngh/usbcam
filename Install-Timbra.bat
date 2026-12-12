@echo off
rem Double-click to install Timbra on this PC (downloads the newest release from GitHub).
rem Options are passed through, e.g.:  Install-Timbra.bat -SkipPhone
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
echo.
pause
